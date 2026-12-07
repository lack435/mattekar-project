"""Verify saved brush LODs, root frames, family surfaces and dependency closure."""
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import authored_surface_tiers
from manifest_io import write_json_atomic

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSET = 'temperate-shrub-stones'


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before checking brush mesh settings')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    mesh = unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods()==4 and not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision')==3
    assert editor.get_simple_collision_count(mesh)==editor.get_convex_collision_count(mesh)==0
    for name in ('positive_bounds_extension','negative_bounds_extension'):
        value = mesh.get_editor_property(name)
        assert min(value.x,value.y,value.z)>=140
    reports = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert mesh.get_num_triangles(level)==record['geometry']['triangles']
        assert mesh.get_num_sections(level)==2
        assert {editor.get_lod_material_slot(mesh,level,s) for s in range(2)}=={0,1}
        settings = editor.get_lod_build_settings(mesh,level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs and editor.get_num_uv_channels(mesh,level)==3
        description = mesh.get_static_mesh_description(level)
        frames,origins = set(),set()
        for index in range(description.get_vertex_instance_count()):
            identity = unreal.VertexInstanceID(index)
            xy = description.get_vertex_instance_uv(identity,1)
            za = description.get_vertex_instance_uv(identity,2)
            frame = tuple(round(v,5) for v in (xy.x,xy.y,za.x,za.y))
            assert all(math.isfinite(v) for v in frame)
            frames.add(frame);origins.add(frame[:3])
        assert len(frames)==20 and origins=={(0,0,0),(-1.5,-2.5,-.05),(-3.5,2.15,-.05)}
        dynamic = unreal.DynamicMesh()
        _,outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        assert outcome==unreal.GeometryScriptOutcomePins.SUCCESS
        minimum,maximum,intermediate = 1,0,0
        for triangle in range(dynamic.get_triangle_count()):
            _,a,b,c,valid = dynamic.get_triangle_vertex_colors(triangle)
            assert valid
            for color in (a,b,c):
                assert math.isfinite(color.a) and -.00001<=color.a<=1.00001
                minimum,maximum = min(minimum,color.a),max(maximum,color.a)
                intermediate += .001<color.a<.999
        assert minimum<.00001 and maximum>.99999 and intermediate
        reports.append(dict(level=level,triangles=mesh.get_num_triangles(level),
            render_vertices=mesh.get_num_vertices(level),wind_frames=len(frames),
            minimum_wind_alpha=minimum,maximum_wind_alpha=maximum))
    screens = list(editor.get_lod_screen_sizes(mesh))
    assert len(screens)==4 and all(abs(a-b)<1e-6 for a,b in zip(screens,record['lod']['screen_sizes']))
    masters = [ROOT+'/M_temperate_world_fern',ROOT+'/M_ShrubStone']
    assert [mesh.get_material(i).get_path_name().split('.')[0] for i in range(2)]==masters
    materials,statistics = [],{}
    for master in masters:
        parent = unreal.load_asset(master)
        assert parent.get_editor_property('blend_mode')==unreal.BlendMode.BLEND_OPAQUE
        materials.append(parent)
        materials.extend(unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(master,tier))
            for tier in authored_surface_tiers.contract.TIERS)
    authored_surface_tiers.verify_shader_maps(materials)
    for material in materials:
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        statistics[material.get_path_name()] = dict(pixel=stats.num_pixel_shader_instructions,
            vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers,
            pixel_texture_samples=stats.num_pixel_texture_samples)
    stone = unreal.load_asset(masters[1])
    shader_nodes = [node for node in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
                   if node.get_outer() == stone and
                   node.get_editor_property('description').startswith('Original layered fieldstone')]
    assert len(shader_nodes)==1
    assert shader_nodes[0].get_editor_property('code')==(source/'shrub-stone.hlsl').read_text()
    assert mesh.get_editor_property('lod_for_collision')==unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending = [mesh.get_path_name().split('.')[0],*[m.get_path_name().split('.')[0] for m in materials]]
    visited = set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path = str(dependency)
            assert not any(marker in path for marker in ('_LocalArtAuditions','/Transient','/__TemperateLODImport')),path
            if path.startswith('/Game/'):
                pending.append(path)
    report = dict(lods=reports,screens=screens,statistics=statistics,saved_dependencies=len(visited))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'shrub-stones-brush-verification.json',
        report,indent=2,encoding='ascii',trailing_newline=True)
    print('SHRUB_STONES_BRUSH_VERIFIED',json.dumps(report))


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    assert world,'Start PIE before checking the saved native route'
    expected_mesh = f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
    expected_material = ROOT+'/M_ShrubStone.M_ShrubStone'
    resolved = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        assert 'MattekarArtPreviewSession' not in [str(tag) for tag in actor.tags]
        for component in actor.get_components_by_class(unreal.InstancedStaticMeshComponent):
            if 'AcSource_0x0200035F' not in [str(tag) for tag in component.component_tags]:
                continue
            assert component.static_mesh.get_path_name()==expected_mesh
            assert component.get_editor_property('forced_lod_model')==0
            assert not component.get_editor_property('hidden_in_game')
            material = component.get_material(1)
            while isinstance(material,unreal.MaterialInstance):
                material = material.get_editor_property('parent')
            assert material and material.get_path_name()==expected_material
            resolved.append(dict(component=component.get_path_name(),instances=component.get_instance_count()))
    assert resolved,'No loaded native shrub-and-stones placements'
    print('SHRUB_STONES_SAVED_LIVE_PASS',json.dumps(resolved))


if __name__=='__main__':
    live() if '--live' in sys.argv else verify()
