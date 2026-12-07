"""Check the saved world fern and fern-stones (#4298): authored LODs, sections, wind frames, closure.

Run in the editor after import_world_fern.py, outside PIE:
    py "<repo>/ue/Tools/verify_world_fern.py"
"""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_surface_tiers
from import_world_fern import ASSETS, BRUSH_MASTER, ROOT, source_folder
from manifest_io import write_json_atomic


def expected_frames(source, name):
    """The rooted wind frames (UV1) the payload carries, as UE reads them (glTF flips V)."""
    channel = json.loads((source/(name+'.mesh.json')).read_bytes())['uv_channels'][1]
    return {(round(u, 3), round(1-v, 3)) for u, v in channel}


def verify_mesh(asset, sections, source, editor):
    mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
    assert mesh.get_num_lods() == 4 and not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision') == 3
    assert editor.get_simple_collision_count(mesh) == editor.get_convex_collision_count(mesh) == 0
    for property_name in ('positive_bounds_extension', 'negative_bounds_extension'):
        value = mesh.get_editor_property(property_name)
        assert min(value.x, value.y, value.z) >= 140
    bound = [material.get_editor_property('material_interface').get_path_name().split('.')[0]
             for material in mesh.get_editor_property('static_materials')]
    assert bound == [path for _slot, path in sections], bound
    reports = []
    for level in range(4):
        name = asset+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert mesh.get_num_triangles(level) == record['geometry']['triangles']
        assert {editor.get_lod_material_slot(mesh, level, section)
                for section in range(mesh.get_num_sections(level))} == set(range(len(sections)))
        assert editor.get_num_uv_channels(mesh, level) == 3
        settings = editor.get_lod_build_settings(mesh, level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs
        description = mesh.get_static_mesh_description(level)
        frames = set()
        for index in range(description.get_vertex_instance_count()):
            frame = description.get_vertex_instance_uv(unreal.VertexInstanceID(index), 1)
            frames.add((round(frame.x, 3), round(frame.y, 3)))
        assert frames == expected_frames(source, name), (name, sorted(frames))
        dynamic = unreal.DynamicMesh()
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh, dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
        assert outcome == unreal.GeometryScriptOutcomePins.SUCCESS
        minimum, maximum = 1, 0
        for triangle in range(dynamic.get_triangle_count()):
            _, a, b, c, valid = dynamic.get_triangle_vertex_colors(triangle)
            assert valid
            for color in (a, b, c):
                assert math.isfinite(color.a) and -.00001 <= color.a <= 1.00001
                minimum, maximum = min(minimum, color.a), max(maximum, color.a)
        # Rooted at the crown, swaying toward the tips.
        assert minimum < .05 and maximum > .9, (name, minimum, maximum)
        reports.append(dict(level=level, triangles=mesh.get_num_triangles(level),
            render_vertices=mesh.get_num_vertices(level), wind_frames=len(frames)))
    screens = list(editor.get_lod_screen_sizes(mesh))
    assert all(abs(a-b) < 1e-6 for a, b in zip(screens, record['lod']['screen_sizes']))
    return mesh, dict(lods=reports, screens=screens, materials=bound)


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before inspecting fern mesh settings')
    source = source_folder()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report, packages = {}, []
    for asset, sections in ASSETS.items():
        mesh, report[asset] = verify_mesh(asset, sections, source, editor)
        packages.append(mesh.get_path_name().split('.')[0])
    # Every surface the ferns and the brush wear compiles at every tier.
    masters = sorted({path for sections in ASSETS.values() for _slot, path in sections} | {BRUSH_MASTER})
    for master in masters:
        materials = [unreal.load_asset(master)]
        if unreal.EditorAssetLibrary.does_asset_exist(
                authored_surface_tiers.contract.authored_variant_path(master, authored_surface_tiers.contract.TIERS[0])):
            materials += [unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(master, tier))
                          for tier in authored_surface_tiers.contract.TIERS]
        authored_surface_tiers.verify_shader_maps(materials)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
        include_hard_package_references=True)
    pending, visited = list(packages), set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        for dependency in registry.get_dependencies(package, options):
            path = str(dependency)
            assert not any(marker in path for marker in ('_LocalArtAuditions', '/Transient',
                '/__TemperateLODImport', '/Materials/TemperateFernLeaf', '/Materials/CornerStone')), path
            if path.startswith('/Game/'):
                pending.append(path)
    report['saved_dependencies'] = len(visited)
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'world-fern-verification.json',
        report, indent=2, encoding='ascii', trailing_newline=True)
    print('WORLD_FERN_VERIFIED', json.dumps(report))


if __name__ == '__main__':
    verify()
