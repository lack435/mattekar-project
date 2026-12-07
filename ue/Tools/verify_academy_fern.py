"""Verify the saved academy fern's LODs, wind, surface tiers and dependency closure."""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_surface_tiers
from manifest_io import write_json_atomic

ASSET = 'academy-low-open-fern'
ROOT = '/Game/Mattekar/Rendition/WorldArt/AcademyFern'


def verify():
    assert not unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/AcademyFern'
    mesh = unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods() == 4 and not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision') == 3
    assert editor.get_simple_collision_count(mesh) == editor.get_convex_collision_count(mesh) == 0
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        value = mesh.get_editor_property(name)
        assert min(value.x, value.y, value.z) >= 140
    reports = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert mesh.get_num_triangles(level) == record['geometry']['triangles']
        assert editor.get_num_uv_channels(mesh, level) == 3
        assert mesh.get_num_sections(level) == 1 and editor.get_lod_material_slot(mesh, level, 0) == 0
        settings = editor.get_lod_build_settings(mesh, level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs
        description = mesh.get_static_mesh_description(level)
        frames = set()
        for index in range(description.get_vertex_instance_count()):
            vertex = unreal.VertexInstanceID(index)
            pivot = description.get_vertex_instance_uv(vertex, 1)
            angle = description.get_vertex_instance_uv(vertex, 2)
            assert abs(pivot.x) < 1e-6 and abs(pivot.y) < 1e-6 and abs(angle.x) < 1e-6
            frames.add(round(angle.y, 5))
        assert len(frames) == 5
        dynamic = unreal.DynamicMesh()
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh, dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
        assert outcome == unreal.GeometryScriptOutcomePins.SUCCESS
        minimum, maximum = 1, 0
        for triangle in range(dynamic.get_triangle_count()):
            _, first, second, third, valid = dynamic.get_triangle_vertex_colors(triangle)
            assert valid
            for color in (first, second, third):
                assert math.isfinite(color.a) and 0 <= color.a <= 1
                minimum, maximum = min(minimum, color.a), max(maximum, color.a)
        assert minimum < .0001 and maximum > .6
        reports.append(dict(level=level, triangles=mesh.get_num_triangles(level), wind_frames=len(frames)))
    assert all(abs(a-b) < 1e-6 for a, b in zip(editor.get_lod_screen_sizes(mesh), record['lod']['screen_sizes']))
    material = mesh.get_material(0)
    assert material.get_path_name().split('.')[0] == ROOT+'/M_AcademyFern'
    assert material.get_editor_property('blend_mode') == unreal.BlendMode.BLEND_OPAQUE
    assert material.get_editor_property('two_sided') and material.get_editor_property('dithered_lod_transition')
    assert material.get_editor_property('shading_model') == unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE
    assert unreal.MaterialEditingLibrary.get_material_property_input_node(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    materials = [material]+[unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(ROOT+'/M_AcademyFern', tier))
        for tier in authored_surface_tiers.contract.TIERS]
    authored_surface_tiers.verify_shader_maps(materials)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [mesh.get_path_name().split('.')[0], *[value.get_path_name().split('.')[0] for value in materials]]
    visited = set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        for dependency in registry.get_dependencies(package, options):
            path = str(dependency)
            assert not any(marker in path for marker in ('_LocalArtAuditions', '/Transient', '/__TemperateLODImport')), path
            if path.startswith('/Game/'):
                pending.append(path)
    report = dict(result='PASS', lods=reports, saved_dependencies=len(visited),
        materials=[value.get_path_name() for value in materials])
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'academy-fern-verification.json',
        report, indent=2, encoding='ascii', trailing_newline=True)
    print('ACADEMY_FERN_VERIFIED', json.dumps(report))


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    assert world, 'Start PIE before checking permanent routing'
    expected = f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
    resolved = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        assert 'MattekarArtPreviewSession' not in [str(tag) for tag in actor.tags]
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if 'AcSource_0x02000254' not in [str(tag) for tag in component.component_tags]:
                continue
            assert (component.static_mesh.get_path_name() == expected) != classic
            assert component.get_editor_property('forced_lod_model') == 0
            assert not component.get_editor_property('hidden_in_game')
            material = component.get_material(0)
            while isinstance(material, unreal.MaterialInstance):
                material = material.get_editor_property('parent')
            if not classic:
                assert material.get_path_name() == ROOT+'/M_AcademyFern.M_AcademyFern'
            resolved.append(dict(component=component.get_path_name(), mesh=component.static_mesh.get_path_name(),
                collision=str(component.get_collision_enabled()), material=material.get_path_name()))
    assert resolved, 'No loaded academy fern placements'
    print('ACADEMY_FERN_PERMANENT_LIVE_PASS', json.dumps(dict(classic=classic, placements=resolved)))


if __name__ == '__main__':
    live('--classic' in sys.argv) if '--live' in sys.argv else verify()
