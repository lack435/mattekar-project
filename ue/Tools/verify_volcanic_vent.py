"""Inspect saved vent LODs, signed surface signals, materials and dependencies."""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_vent_catalog import SOURCE,ROOT,MESH_PATH,validate_source
import authored_surface_tiers
from material_graph_edit import surface_tail
from manifest_io import write_json_atomic


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before inspecting saved vent mesh descriptions')
    record=validate_source();mesh=unreal.load_asset(MESH_PATH)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods()==4 and not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision')==3
    assert all(abs(a-b)<1e-6 for a,b in zip(editor.get_lod_screen_sizes(mesh),record['screen_sizes']))
    reports=[]
    for level,lod in enumerate(record['lods']):
        assert mesh.get_num_triangles(level)==lod['triangles']
        settings=editor.get_lod_build_settings(mesh,level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs and editor.get_num_uv_channels(mesh,level)==2
        slots=[editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))]
        assert slots==[0,1],slots
        description=mesh.get_static_mesh_description(level);roles=set();cooling=[]
        for index in range(description.get_vertex_instance_count()):
            identity=unreal.VertexInstanceID(index)
            heat=description.get_vertex_instance_uv(identity,1)
            # glTF reflects V on import: authored -1/0/1 becomes UE 2/1/0.
            role=1-heat.y
            assert min(abs(role-value) for value in (-1,0,1))<1e-5,role
            roles.add(round(role))
            cooling.append(description.get_vertex_instance_uv(identity,0).x)
        assert roles=={-1,0,1},roles
        assert min(cooling)<=0 and max(cooling)>=1
        reports.append(dict(level=level,triangles=mesh.get_num_triangles(level),
            render_vertices=mesh.get_num_vertices(level),slots=slots,signed_roles=sorted(roles)))
    masters=[ROOT+'/Materials/M_Vent'+role for role in ('Rock','Lava')]
    assert [str(slot.material_interface.get_path_name()).split('.')[0] for slot in mesh.get_editor_property('static_materials')]==masters
    materials=[];statistics={}
    for path,filename in zip(masters,('rock.hlsl','lava.hlsl')):
        material=unreal.load_asset(path);materials.append(material)
        expected=(SOURCE/filename).read_text(encoding='ascii')+'\n'+surface_tail(
            [('BaseColor',3),('Roughness',1),('Height',1),('Emissive',3)])
        assert any(isinstance(node,unreal.MaterialExpressionCustom) and
                   node.get_editor_property('code')==expected
                   for node in unreal.MaterialEditingLibrary.get_material_expressions(material)),path
        statistics[path]=str(unreal.MaterialEditingLibrary.get_statistics(material))
        materials.extend(unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(path,tier))
                         for tier in authored_surface_tiers.contract.TIERS)
    authored_surface_tiers.verify_shader_maps(materials)
    texture=unreal.load_asset(ROOT+'/Textures/T_VentCrustSurface')
    assert texture.blueprint_get_size_x()==1024 and texture.blueprint_get_size_y()==1024
    assert not texture.get_editor_property('srgb') and not texture.get_editor_property('never_stream')
    assert texture.get_editor_property('address_x')==unreal.TextureAddress.TA_WRAP
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[mesh.get_path_name().split('.')[0],*[m.get_path_name().split('.')[0] for m in materials]];visited=set()
    while pending:
        package=pending.pop()
        if package in visited:continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path=str(dependency)
            if any(marker in path for marker in ('_LocalArtAuditions','/Transient','/__VolcanicVentLODImport')):
                raise RuntimeError('Saved vent depends on an audition: '+path)
            if path.startswith('/Game/'):pending.append(path)
    report=dict(lods=reports,screens=list(editor.get_lod_screen_sizes(mesh)),statistics=statistics,
        saved_dependencies=len(visited),material_paths=[m.get_path_name() for m in materials],
        bounds=str(mesh.get_bounds()))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'VolcanicVentVerification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('VOLCANIC_VENT_VERIFIED',json.dumps(report))


if __name__=='__main__':verify()
