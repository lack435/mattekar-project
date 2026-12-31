"""Check saved forked-tree (V0 + V1) topology, semantic UV frames, wind alpha, and shader dependencies."""
import json
import math
from pathlib import Path
import struct
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_surface_tiers

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSETS = (
    'temperate-forked-weeping-tree',
    'temperate-forked-weeping-tree-v1',
)


def source_frames(path):
    data = path.read_bytes()
    size = struct.unpack_from('<I', data, 12)[0]
    document = json.loads(data[20:20 + size])
    binary = 20 + size + 8
    attributes = document['meshes'][0]['primitives'][0]['attributes']
    coordinates = []
    for name in ('TEXCOORD_1', 'TEXCOORD_2'):
        accessor = document['accessors'][attributes[name]]
        if accessor['componentType'] != 5126 or accessor['type'] != 'VEC2':
            raise RuntimeError('Expected floating point semantic pivot UVs')
        view = document['bufferViews'][accessor['bufferView']]
        offset = binary + view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
        stride = view.get('byteStride', 8)
        coordinates.append([struct.unpack_from('<ff', data, offset + i * stride)
                            for i in range(accessor['count'])])
    return {xy + za for xy, za in zip(*coordinates)}


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before verifying source mesh settings')
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)

    meshes = []
    all_counts = {}
    for asset in ASSETS:
        mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Missing saved forked tree mesh: ' + asset)
        meshes.append(mesh)
        levels = len(json.loads((source / f'{asset}.provenance.json').read_text())['lod']['screen_sizes'])
        if mesh.get_num_lods() != levels or mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError(f'{asset}: Expected {levels} authored non-Nanite LODs')
        counts = []
        for level in range(levels):
            name = asset + (f'-lod{level}' if level else '')
            record = json.loads((source / f'{name}.provenance.json').read_text())
            count = mesh.get_num_triangles(level)
            if count != record['geometry']['triangles'] or (counts and count >= counts[-1]):
                raise RuntimeError(f'{asset} LOD{level} budget mismatch: {count}')
            counts.append(count)
            settings = editor.get_lod_build_settings(mesh, level)
            expected_uvs = 5 if level == 0 else 3
            if (not settings.use_full_precision_u_vs or settings.generate_lightmap_u_vs
                    or editor.get_num_uv_channels(mesh, level) != expected_uvs):
                raise RuntimeError(f'{asset} LOD{level} semantic UV settings changed')
            if any(editor.get_lod_material_slot(mesh, level, section) != 0
                   for section in range(mesh.get_num_sections(level))):
                raise RuntimeError(f'{asset} LOD{level} has an invalid material slot')
            expected = source_frames(source / f'{name}.glb')
            description = mesh.get_static_mesh_description(level)
            actual = set()
            leaves = 0
            for index in range(description.get_vertex_instance_count()):
                identity = unreal.VertexInstanceID(index)
                xy = description.get_vertex_instance_uv(identity, 1)
                za = description.get_vertex_instance_uv(identity, 2)
                actual.add((xy.x, xy.y, za.x, za.y))
                uv = description.get_vertex_instance_uv(identity, 0)
                leaves += uv.x < 1.5 and 0 <= uv.y <= 1
            for a, b in ((actual, expected), (expected, actual)):
                if any(not any(max(abs(x - y) for x, y in zip(frame, wanted)) < 1e-4 for wanted in b) for frame in a):
                    raise RuntimeError(f'{asset} LOD{level} branch pivots changed during import')
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(
                    lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError(f'{asset} LOD{level} cannot inspect render vertex colors')
            anchored, moving = 0, 0
            for triangle in range(dynamic.get_triangle_count()):
                _, a, b, c, valid = dynamic.get_triangle_vertex_colors(triangle)
                if not valid:
                    raise RuntimeError(f'{asset} LOD{level} lost vertex colors')
                for color in (a, b, c):
                    if not math.isfinite(color.a) or not -0.00001 <= color.a <= 1.00001:
                        raise RuntimeError('Invalid motion alpha')
                    anchored += color.a < 0.00001
                    moving += color.a > 0.25
            if not anchored or not moving or not leaves:
                raise RuntimeError(f'{asset} LOD{level} lost anchored wood, moving strands or leaves')
            print('FORKED_LOD_VERIFIED', asset, level, count, 'triangles', len(actual), 'frames', leaves, 'leaf corners')
        all_counts[asset] = counts

    master = f'{ROOT}/M_temperate_forked_weeping_tree'
    materials = [unreal.load_asset(master)] + [
        unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(master, tier))
        for tier in authored_surface_tiers.contract.TIERS
    ]
    authored_surface_tiers.verify_shader_maps(materials)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(
        include_soft_package_references=True, include_hard_package_references=True)
    pending = [m.get_path_name().split('.')[0] for m in meshes] + [m.get_path_name().split('.')[0] for m in materials]
    visited = set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        for dependency in (registry.get_dependencies(package, options) or ()):
            path = str(dependency)
            if any(marker in path for marker in ('_LocalArtAuditions', '/Transient', '/__TemperateLODImport')):
                raise RuntimeError('Saved forked tree depends on an audition: ' + path)
            if path.startswith('/Game/'):
                pending.append(path)
    print('FORKED_WEEPING_TREE_VERIFIED', all_counts, len(visited), 'saved packages')


if __name__ == '__main__':
    verify()
