"""Verify saved flower coverage, motion attributes and dependencies in the editor."""
from collections import Counter
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_surface_tiers
from temperate_flower_lods import BLOOMS, _flowers, _read

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'


def flower_signature(mesh, bloom):
    result = Counter()
    for triangle in _flowers(mesh, bloom):
        valid, *positions = mesh.get_triangle_positions(triangle)
        _, *colors, colored = mesh.get_triangle_vertex_colors(triangle)
        coordinates = [mesh.get_triangle_u_vs(channel, triangle) for channel in range(3)]
        if not valid or not colored or not all(row[-1] for row in coordinates):
            raise RuntimeError('Flower triangle lost a required attribute')
        vertices = []
        for index, (position, color) in enumerate(zip(positions, colors)):
            values = [position.x, position.y, position.z, color.r, color.g, color.b, color.a]
            for row in coordinates:
                values.extend((row[index].x, row[index].y))
            if not all(math.isfinite(value) for value in values) or not 0 <= color.a <= 1:
                raise RuntimeError('Invalid flower motion/vertex attribute')
            vertices.append(tuple(round(value, 5) for value in values))
        result[tuple(sorted(vertices))] += 1
    if not result:
        raise RuntimeError('Flowering bush has no blooms')
    return result


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before checking saved mesh source settings')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    dependencies = unreal.AssetRegistryDependencyOptions(
        include_soft_package_references=True, include_hard_package_references=True)
    packages = []
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    for asset, bloom in BLOOMS.items():
        mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
        if mesh.get_num_lods() != 4 or mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError('Expected four non-Nanite bush LODs')
        record = json.loads((source / (asset + '.provenance.json')).read_text())
        if mesh.get_num_triangles(0) != record['geometry']['triangles']:
            raise RuntimeError('LOD0 differs from the authored source triangle count')
        reference = flower_signature(_read(mesh), bloom)
        counts = []
        for level in range(4):
            count = mesh.get_num_triangles(level)
            if count <= 0 or (counts and count >= counts[-1]):
                raise RuntimeError('Bush LOD triangle budgets do not decrease')
            counts.append(count)
            build = editor.get_lod_build_settings(mesh, level)
            if not build.use_full_precision_u_vs or build.generate_lightmap_u_vs:
                raise RuntimeError('Bush LOD lost semantic UV precision')
            if flower_signature(_read(mesh, level), bloom) != reference:
                raise RuntimeError(f'{asset} LOD{level} changed the flower geometry or attributes')
        master = f'{ROOT}/M_' + asset.replace('-', '_')
        materials = [unreal.load_asset(master)] + [unreal.load_asset(
            authored_surface_tiers.contract.authored_variant_path(master, tier))
            for tier in authored_surface_tiers.contract.TIERS]
        authored_surface_tiers.verify_shader_maps(materials)
        packages.extend([mesh.get_path_name().split('.')[0],
                         *[m.get_path_name().split('.')[0] for m in materials]])
        print('FLOWERING_BUSH_VERIFIED', asset, counts, 'flower triangles', sum(reference.values()))
    visited = set()
    while packages:
        package = packages.pop()
        if package in visited:
            continue
        visited.add(package)
        for dependency in registry.get_dependencies(package, dependencies):
            path = str(dependency)
            if '_LocalArtAuditions' in path or '/Transient' in path or '/__TemperateLODImport' in path:
                raise RuntimeError('Saved bush has an audition dependency: ' + path)
            if path.startswith('/Game/'):
                packages.append(path)
    print('FLOWERING_BUSH_DEPENDENCIES_VERIFIED', len(visited), 'packages')


if __name__ == '__main__':
    verify()
