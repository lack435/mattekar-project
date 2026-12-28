"""Verify the saved family's geometry, mineral channels, shaders and permanent dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.cobalt_crystal_catalog import (ORIGIN_VARIANTS,validate_source,mesh_path,
    variant_mesh_path,unreal_offset_cm)
from import_cobalt_crystals import MATERIAL,TEMPORARY,TEXTURE
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
import authored_surface_tiers


def verify():
    require_no_play_session('Saved crystal verification')
    record=validate_source();editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    material=unreal.load_asset(MATERIAL);texture=unreal.load_asset(TEXTURE)
    assert isinstance(material,unreal.Material) and material.get_editor_property('dithered_lod_transition')
    assert material.get_editor_property('blend_mode')==unreal.BlendMode.BLEND_OPAQUE
    assert not material.get_editor_property('tangent_space_normal')
    assert not unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    for name,wanted in dict(CrystalGlowStrength=1500,CrystalTipRefinement=.35,CrystalFractureAccent=.65).items():
        assert abs(unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(material,name)-wanted)<.0001
    assert isinstance(texture,unreal.Texture2D) and not texture.get_editor_property('srgb')
    assert texture.get_editor_property('compression_settings')==unreal.TextureCompressionSettings.TC_MASKS
    assert texture.get_editor_property('power_of_two_mode')==unreal.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION
    assert texture.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS
    assert texture.get_editor_property('never_stream')
    assert texture.get_editor_property('max_texture_size')==0
    assert texture.get_editor_property('resize_during_build_x')==1256
    assert texture.get_editor_property('resize_during_build_y')==1256
    materials=[material]+[unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(MATERIAL,tier))
        for tier in authored_surface_tiers.contract.TIERS]
    authored_surface_tiers.verify_shader_maps(materials)
    meshes=[];reports={}
    def box(mesh):
        bounds=mesh.get_bounding_box();return [bounds.min.x,bounds.min.y,bounds.min.z],[bounds.max.x,bounds.max.y,bounds.max.z]
    for name,asset in record['assets'].items():
        # The authored bounds are AC setup space; the saved mesh must be that box in UE axes.
        low,high=(unreal_offset_cm(corner) for corner in asset['bounds_m'])
        wanted=[min(a,b) for a,b in zip(low,high)],[max(a,b) for a,b in zip(low,high)]
        assert all(abs(a-b)<.05 for got,want in zip(box(unreal.load_asset(mesh_path(name))),wanted) for a,b in zip(got,want)),name
    for identity,(name,offset) in ORIGIN_VARIANTS.items():
        core=box(unreal.load_asset(mesh_path(name)));moved=box(unreal.load_asset(variant_mesh_path(identity)))
        shift=unreal_offset_cm(offset)
        assert all(abs(m-c-s)<.05 for got,base in zip(moved,core) for m,c,s in zip(got,base,shift)),identity
    forms=[(mesh_path(name),name) for name in record['assets']]
    forms+=[(variant_mesh_path(identity),name) for identity,(name,_) in ORIGIN_VARIANTS.items()]
    for path,name in forms:
        asset=record['assets'][name]
        mesh=unreal.load_asset(path);meshes.append(mesh)
        assert mesh.get_num_lods()==3 and not mesh.get_editor_property('nanite_settings').enabled
        assert mesh.get_editor_property('lod_for_collision')==2 and not mesh.get_editor_property('has_navigation_data')
        assert editor.get_simple_collision_count(mesh)==0 and editor.get_convex_collision_count(mesh)==0
        assert all(abs(a-b)<1e-6 for a,b in zip(editor.get_lod_screen_sizes(mesh),record['screen_sizes']))
        levels=[]
        for level,lod in enumerate(asset['lods']):
            assert mesh.get_num_triangles(level)==lod['triangles'] and editor.get_num_uv_channels(mesh,level)==1
            build=editor.get_lod_build_settings(mesh,level)
            assert build.use_full_precision_u_vs and not build.use_high_precision_tangent_basis and not build.generate_lightmap_u_vs
            assert not build.recompute_normals
            assert mesh.get_num_sections(level)==1 and editor.get_lod_material_slot(mesh,level,0)==0
            assert mesh.get_material(0)==material
            dynamic=unreal.DynamicMesh()
            _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
                unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                    lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
            assert outcome==unreal.GeometryScriptOutcomePins.SUCCESS
            low=1;high=0;facets=set();phases=set()
            for triangle in range(dynamic.get_triangle_count()):
                _,a,b,c,valid=dynamic.get_triangle_vertex_colors(triangle);assert valid
                for color in (a,b,c):
                    assert min(color.r,color.g,color.b)>=-.001 and max(color.r,color.g,color.b)<=1.001
                    assert abs(color.a-1)<.001
                    low=min(low,color.r);high=max(high,color.r)
                    facets.add(round(color.g,4));phases.add(round(color.b,4))
            assert low<.02 and high>.98 and len(facets)>=8 and len(phases)>=asset['main_growths']
            levels.append(dict(triangles=lod['triangles'],vertices=mesh.get_num_vertices(level),growth=[low,high]))
        reports[path]=levels
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[asset.get_path_name().split('.')[0] for asset in meshes+materials];visited=set()
    while pending:
        package=pending.pop()
        if package in visited:continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path=str(dependency)
            assert not any(marker in path for marker in ('_LocalArtAuditions','/Transient',TEMPORARY)),path
            if path.startswith('/Game/'):pending.append(path)
    report=dict(meshes=reports,screen_sizes=record['screen_sizes'],saved_dependencies=len(visited),
        statistics=str(unreal.MaterialEditingLibrary.get_statistics(material)))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'CobaltCrystalVerification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('COBALT_CRYSTAL_FAMILY_VERIFIED',json.dumps(report))


if __name__=='__main__':verify()
