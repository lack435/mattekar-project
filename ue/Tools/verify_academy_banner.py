"""Verify accepted saved banner data and its native World Art route."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_academy_banner import ASSET,ROOT,MESH,MATERIAL
from manifest_io import write_json_atomic


def verify():
    assert not unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/AcademyBanner'
    mesh,material = unreal.load_asset(MESH),unreal.load_asset(MATERIAL)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods()==4 and mesh.get_material(0)==material
    first = json.loads((source/(ASSET+'.provenance.json')).read_bytes())
    assert abs(unreal.AcHoltburgPreviewLibrary.get_mesh_texture_density(mesh)-max(first['geometry']['bounds']['size_m'])*100)<.01
    assert not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision')==3
    assert editor.get_simple_collision_count(mesh)==editor.get_convex_collision_count(mesh)==0
    body = mesh.get_editor_property('body_setup')
    assert not body.get_editor_property('never_needs_cooked_collision_data')
    assert body.get_editor_property('collision_trace_flag')==unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
    recipe = json.loads((source/(ASSET+'.recipe.json')).read_bytes())
    for key in ('positive_bounds_extension','negative_bounds_extension'):
        value = mesh.get_editor_property(key)
        assert [value.x,value.y,value.z]==[recipe['maximum_wind_offset_cm']]*3
    reports = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        data = json.loads((source/(name+'.mesh.json')).read_bytes())
        assert mesh.get_num_triangles(level)==record['geometry']['triangles']
        assert mesh.get_num_sections(level)==editor.get_num_uv_channels(mesh,level)==1
        settings = editor.get_lod_build_settings(mesh,level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs
        lookup = {}
        for point,color in zip(data['vertices'],data['colors']):
            position = (point[0]*100,-point[1]*100,point[2]*100)
            key = tuple(round(value,1) for value in position)
            lookup.setdefault(key,[]).append((position,color))
        dynamic = unreal.DynamicMesh()
        _,outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        assert outcome==unreal.GeometryScriptOutcomePins.SUCCESS
        maximum_error,roles = 0,set()
        for index in range(dynamic.get_triangle_count()):
            valid,*positions = dynamic.get_triangle_positions(index)
            _,*colors,valid_colors = dynamic.get_triangle_vertex_colors(index)
            assert valid and valid_colors
            for position,color in zip(positions,colors):
                actual = (position.x,position.y,position.z)
                rgba = (color.r,color.g,color.b,color.a)
                key = tuple(round(value,1) for value in actual)
                candidates = lookup.get(key,[])
                if not candidates:
                    candidates = [item for dx in (-.1,0,.1) for dy in (-.1,0,.1) for dz in (-.1,0,.1)
                        for item in lookup.get(tuple(round(a+b,1) for a,b in zip(key,(dx,dy,dz))),[])]
                distance,expected = min((sum((a-b)**2 for a,b in zip(actual,point)),expected)
                    for point,expected in candidates)
                assert distance < .00001
                error = max(abs(a-b) for a,b in zip(rgba,expected))
                assert error <= 1/255+.0001,(level,index,rgba,expected)
                maximum_error = max(maximum_error,error)
                roles.add(round(color.a*10))
        assert roles=={1,2,3,5}
        reports.append(dict(level=level,triangles=dynamic.get_triangle_count(),maximum_rgba_error=maximum_error))
    assert all(abs(a-b)<1e-6 for a,b in zip(editor.get_lod_screen_sizes(mesh),recipe['lod']['screen_sizes']))
    assert material.get_editor_property('two_sided') and material.get_editor_property('dithered_lod_transition')
    assert material.get_editor_property('blend_mode')==unreal.BlendMode.BLEND_OPAQUE
    assert unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_EMISSIVE_COLOR) is None
    assert unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    assert not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    for kind in ('Albedo','Normal','Roughness','Mark'):
        texture = unreal.load_asset(ROOT+'/T_AcademyBanner'+kind)
        assert texture and texture.get_editor_property('srgb')==(kind=='Albedo')
        assert not texture.get_editor_property('global_force_mip_levels_to_be_resident')
        if kind=='Albedo':
            assert texture.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_hard_package_references=True,include_soft_package_references=True)
    pending,visited = [MESH,MATERIAL],set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        assert not any(marker in package for marker in ('_LocalArtAuditions','/Transient','/__TemperateLODImport'))
        pending.extend(str(value) for value in registry.get_dependencies(package,options) if str(value).startswith('/Game/'))
    report = dict(result='PASS',mesh=MESH,lods=reports,dependencies=sorted(visited))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'academy-banner-verification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('ACADEMY_BANNER_SAVED_PASS',json.dumps(report))


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    assert world
    rows = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        assert 'MattekarArtPreviewSession' not in [str(tag) for tag in actor.tags]
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if 'AcSource_0x02000186' not in [str(tag) for tag in component.component_tags]:
                continue
            assert (component.static_mesh.get_path_name()==MESH+'.'+ASSET) != classic
            assert component.is_visible() and not component.get_editor_property('hidden_in_game')
            assert component.get_collision_enabled()==unreal.CollisionEnabled.QUERY_ONLY
            assert component.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
            if not classic:
                assert component.get_editor_property('evaluate_world_position_offset')
                material = component.get_material(0)
                while isinstance(material,unreal.MaterialInstance):
                    material = material.get_editor_property('parent')
                assert material.get_path_name()==MATERIAL+'.M_AcademyBanner'
            transform = component.get_world_transform()
            rows.append(dict(mesh=component.static_mesh.get_path_name(),collision=str(component.get_collision_enabled()),
                position=[transform.translation.x,transform.translation.y,transform.translation.z],
                scale=[transform.scale3d.x,transform.scale3d.y,transform.scale3d.z]))
    assert rows
    print('ACADEMY_BANNER_LIVE_PASS',json.dumps(dict(classic=classic,placements=rows)))


if __name__=='__main__':
    live('--classic' in sys.argv) if '--live' in sys.argv else verify()
