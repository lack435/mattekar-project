"""Verify saved canonical arch fit, material channels, LODs and dependency closure."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_dungeon_arches import ROOT, SOURCE, KIT


def verify():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Arch payload mismatch: ' + name)
    rows = json.loads((SOURCE / 'arches.json').read_text(encoding='ascii'))
    report = {}
    for name, row in rows.items():
        mesh = unreal.load_asset(ROOT + 'SM_' + name)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved mesh/four LODs: ' + name)
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        if counts[0] != row['triangles'] or not all(0 < b < a for a,b in zip(counts, counts[1:])):
            raise RuntimeError('Wrong source/LOD triangle counts: ' + name + ' ' + str(counts))
        slots = [str(slot.material_slot_name) for slot in mesh.static_materials]
        if slots != row['materials']:
            raise RuntimeError('Wrong semantic arch slots: ' + name)
        for i, role in enumerate(slots):
            expected = ROOT if role == 'ArchStone' else KIT
            if mesh.get_material(i) != unreal.load_asset(expected + 'M_' + role):
                raise RuntimeError('Wrong saved binding: ' + name + ' ' + role)
        for actual, expected in zip(dungeon_lod.level_extents(mesh), row['bounds_cm']):
            if any(abs(a-b) > .05 for a,b in zip(actual,expected)):
                raise RuntimeError('Wrong canonical arch fit: ' + name)
        description = mesh.get_static_mesh_description(0)
        alpha = set()
        dynamic = unreal.DynamicMesh()
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
            unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=0))
        if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Cannot inspect saved arch selectors: ' + name)
        # The first quarry block is the foot; the next is ordinary stone.
        for triangle in (0, 496):
            _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
            if not valid:
                raise RuntimeError('Missing arch selector sample: ' + name)
            alpha.update(round(color.a * 255) for color in (first,second,third))
        uv_range = [float('inf'), -float('inf')]
        for i in range(description.get_vertex_instance_count()):
            instance = unreal.VertexInstanceID(i)
            uv = description.get_vertex_instance_uv(instance, 0)
            uv_range = [min(uv_range[0], uv.x), max(uv_range[1], uv.x)]
        if not {26,230}.issubset(alpha) or uv_range[1]-uv_range[0] < 10:
            raise RuntimeError('Arch material selectors/metric UVs were lost: ' + name + str(alpha))
        report[name] = counts
    for name in ('M_ArchStone','M_ArchHidden'):
        material = unreal.load_asset(ROOT + name)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing/failed arch material: ' + name)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [str(asset.package_name) for asset in registry.get_assets_by_path(ROOT.rstrip('/'), recursive=True)]
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Non-public or missing arch dependency: ' + path)
        visited.add(path)
        pending.extend(str(p) for p in registry.get_dependencies(path, options) or ()
                       if not str(p).startswith(('/Script/','/Engine/')))
    print('DUNGEON_ARCHES_VERIFIED', report, len(visited), 'public dependency packages')
    return report


if __name__ == '__main__':
    verify()
