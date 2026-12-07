"""Verify accepted saved wide_map data and its native World Art route."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_academy_wide_map import ASSET,ROOT,MESH,MATERIAL
from manifest_io import write_json_atomic


def verify():
    assert not unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/AcademyWideMap'
    mesh,material = unreal.load_asset(MESH),unreal.load_asset(MATERIAL)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods()==4 and mesh.get_material(0)==material
    assert not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision')==3
    assert editor.get_simple_collision_count(mesh)==editor.get_convex_collision_count(mesh)==0
    body = mesh.get_editor_property('body_setup')
    assert not body.get_editor_property('never_needs_cooked_collision_data')
    assert body.get_editor_property('collision_trace_flag')==unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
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
        for point,color,uv in zip(data['vertices'],data['colors'],data['uvs']):
            position = (point[0]*100,-point[1]*100,point[2]*100)
            key = tuple(round(value,1) for value in position)
            lookup.setdefault(key,[]).append((position,color,(uv[0],1-uv[1])))
        dynamic = unreal.DynamicMesh()
        _,outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        assert outcome==unreal.GeometryScriptOutcomePins.SUCCESS
        maximum_error,maximum_uv_error,roles = 0,0,set()
        for index in range(dynamic.get_triangle_count()):
            valid,*positions = dynamic.get_triangle_positions(index)
            _,*colors,valid_colors = dynamic.get_triangle_vertex_colors(index)
            *coordinates,valid_uvs = dynamic.get_triangle_u_vs(0,index)
            assert valid and valid_colors and valid_uvs
            for position,color,uv in zip(positions,colors,coordinates):
                actual = (position.x,position.y,position.z)
                rgba = (color.r,color.g,color.b,color.a)
                key = tuple(round(value,1) for value in actual)
                candidates = [item for dx in (-.1,0,.1) for dy in (-.1,0,.1) for dz in (-.1,0,.1)
                    for item in lookup.get(tuple(round(a+b,1) for a,b in zip(key,(dx,dy,dz))),[])]
                distance,expected,expected_uv = min((sum((a-b)**2 for a,b in zip(actual,point)),expected,expected_uv)
                    for point,expected,expected_uv in candidates)
                assert distance < .00001,(level,index,actual,distance,candidates[:2])
                error = max(abs(a-b) for a,b in zip(rgba,expected))
                assert error <= 1/255+.0001,(level,index,rgba,expected)
                maximum_error = max(maximum_error,error)
                uv_error = max(abs(a-b) for a,b in zip((uv.x,uv.y),expected_uv))
                assert uv_error < .0001,(level,index,uv,expected_uv)
                maximum_uv_error = max(maximum_uv_error,uv_error)
                roles.add(round(color.r*10))
        assert roles=={0,10}
        reports.append(dict(level=level,triangles=dynamic.get_triangle_count(),
            maximum_rgba_error=maximum_error,maximum_uv_error=maximum_uv_error))
    import dungeon_lod
    lods = dungeon_lod.check(mesh)
    assert material.get_editor_property('two_sided') and material.get_editor_property('dithered_lod_transition')
    assert material.get_editor_property('blend_mode')==unreal.BlendMode.BLEND_OPAQUE
    assert unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_EMISSIVE_COLOR) is None
    assert unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET) is None
    assert not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    artwork = unreal.load_asset(ROOT+'/T_AcademyWideMapArtwork')
    assert artwork and artwork.get_editor_property('srgb')
    assert not artwork.get_editor_property('global_force_mip_levels_to_be_resident')
    assert not artwork.get_editor_property('never_stream')
    assert artwork.get_editor_property('power_of_two_mode')==unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO
    assert artwork.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP
    assert (artwork.blueprint_get_size_x(),artwork.blueprint_get_size_y())==(2048,1024)
    assert unreal.MaterialEditingLibrary.get_material_default_texture_parameter_value(material,'MapArtwork')==artwork
    assert unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(material,'MapVFlip')==0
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
    report = dict(result='PASS',mesh=MESH,lods=reports,swaps=lods,dependencies=sorted(visited))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'academy-wide-map-verification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('ACADEMY_WIDE_MAP_SAVED_PASS',json.dumps(report))


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    assert world
    rows = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        assert 'MattekarArtPreviewSession' not in [str(tag) for tag in actor.tags]
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if 'AcSource_0x01003269' not in [str(tag) for tag in component.component_tags]:
                continue
            assert (component.static_mesh.get_path_name()==MESH+'.'+ASSET) != classic
            assert component.is_visible() and not component.get_editor_property('hidden_in_game')
            assert component.get_collision_enabled()==unreal.CollisionEnabled.QUERY_ONLY
            assert component.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
            if not classic:
                material = component.get_material(0)
                while isinstance(material,unreal.MaterialInstance):
                    material = material.get_editor_property('parent')
                assert material.get_path_name()==MATERIAL+'.M_AcademyWideMap'
            transform = component.get_world_transform()
            rows.append(dict(mesh=component.static_mesh.get_path_name(),
                position=[transform.translation.x,transform.translation.y,transform.translation.z],
                scale=[transform.scale3d.x,transform.scale3d.y,transform.scale3d.z]))
    assert rows
    print('ACADEMY_WIDE_MAP_LIVE_PASS',json.dumps(dict(classic=classic,placements=rows)))


if __name__=='__main__':
    live('--classic' in sys.argv) if '--live' in sys.argv else verify()
