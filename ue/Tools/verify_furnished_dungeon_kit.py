"""Inspect the saved kit's fit, LODs, bindings and public dependency closure."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_furnished_dungeon_kit import ROOT, SOURCE, payload
from manifest_io import write_json_atomic


def verify():
    manifest = payload()
    pieces = json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))
    report = {'meshes': {}, 'materials': {}, 'dependencies': []}
    for name, row in pieces.items():
        asset = unreal.load_asset(ROOT + 'SM_' + name)
        if not isinstance(asset, unreal.StaticMesh) or asset.get_num_lods() != 4:
            raise RuntimeError('Missing saved mesh/four LODs: ' + name)
        counts = [asset.get_num_triangles(level) for level in range(4)]
        if counts[0] != row['triangles'] or not all(0 < b <= a for a, b in zip(counts, counts[1:])):
            raise RuntimeError('Unexpected source/reduction counts: ' + name + ': ' + str(counts))
        if name != 'HearthFlame' and counts[0] > 100 and counts[-1] >= counts[0] * .8:
            raise RuntimeError('Ineffective distance reduction: ' + name)
        if any(asset.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Unexpected material sections: ' + name)
        if asset.get_material(0) != unreal.load_asset(ROOT + 'M_' + row['material']):
            raise RuntimeError('Wrong saved material: ' + name)
        actual = dungeon_lod.level_extents(asset)
        for corner, expected in zip(actual, row['bounds_cm']):
            if any(abs(a - b) > .05 for a, b in zip(corner, expected)):
                raise RuntimeError('Wrong native-frame fit: ' + name + ': ' + str(actual))
        if name == 'Floor':
            # RGB seeds and alpha wear are shader inputs. One byte of FBX
            # truncation can select a visibly different parent-stone tone.
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                asset, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=0))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect saved floor vertex colors')
            _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, 0)
            if not valid or any([round(v * 255) for v in (color.r, color.g, color.b, color.a)]
                                != row['render_color_sample'] for color in (first, second, third)):
                raise RuntimeError('Floor shader selectors changed during FBX color packing')
        if name == 'HearthFlame':
            # The shader's h=1-V grows upward. A Blender/FBX V flip can retain
            # every dimension/count while turning the visible flame upside down.
            description = asset.get_static_mesh_description(0)
            base = row['bounds_cm'][0][2]
            for index in range(description.get_vertex_instance_count()):
                instance = unreal.VertexInstanceID(index)
                position = description.get_vertex_position(description.get_vertex_instance_vertex(instance))
                expected_v = 1. if abs(position.z - base) < .01 else 0.
                if abs(description.get_vertex_instance_uv(instance, 0).y - expected_v) > .001:
                    raise RuntimeError('Flame UVs are inverted relative to its native frame')
        report['meshes'][name] = counts
    for part in (0, 2):
        post = unreal.load_asset(ROOT + 'SM_DoorPost' + str(part)).get_bounds()
        pier = unreal.load_asset(ROOT + 'SM_DoorPier' + str(part)).get_bounds()
        overlap = pier.origin.z + pier.box_extent.z - (post.origin.z - post.box_extent.z)
        if not -1. <= overlap <= 5.:
            raise RuntimeError('Door timber must seat on the pier cap, not cover its face: ' + str(part))
    for role in manifest['materials']:
        material = unreal.load_asset(ROOT + 'M_' + role)
        if not isinstance(material, unreal.Material):
            raise RuntimeError('Missing saved graph: ' + role)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError('Shader map failed: ' + role + ': ' + str(errors))
        textures = []
        for node in unreal.MaterialEditingLibrary.get_material_expressions(material):
            if isinstance(node, (unreal.MaterialExpressionTextureObject, unreal.MaterialExpressionTextureSample)):
                texture = node.get_editor_property('texture')
                if texture:
                    path = texture.get_path_name()
                    if not path.startswith('/Game/Mattekar/'):
                        raise RuntimeError('Unsaved texture: ' + role + ': ' + path)
                    textures.append(path)
            if isinstance(node, unreal.MaterialExpressionCollectionParameter):
                collection = node.get_editor_property('collection')
                if not collection or not collection.get_path_name().startswith('/Game/Mattekar/'):
                    raise RuntimeError('Unsaved collection: ' + role)
        report['materials'][role] = sorted(set(textures))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                   include_hard_package_references=True)
    queue = [str(data.package_name) for data in registry.get_assets_by_path(ROOT.rstrip('/'), recursive=True)]
    visited = set()
    while queue:
        path = queue.pop()
        if path in visited:
            continue
        visited.add(path)
        if not path.startswith('/Game/Mattekar/'):
            raise RuntimeError('Non-product dependency: ' + path)
        if not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing dependency: ' + path)
        for dependency in registry.get_dependencies(path, options) or ():
            dependency = str(dependency)
            if dependency.startswith('/Script/') or dependency.startswith('/Engine/'):
                continue
            queue.append(dependency)
    report['dependencies'] = sorted(visited)
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'FurnishedDungeonKitVerification.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('FURNISHED_DUNGEON_KIT_VERIFIED', len(pieces), len(manifest['materials']), len(visited))
    return report


if __name__ == '__main__':
    verify()
