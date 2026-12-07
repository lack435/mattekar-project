"""Verify the saved riveted door's fit, authored LODs, packed channels and closure."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_riveted_door import ROOT, SOURCE, TEXTURES, payload
from manifest_io import write_json_atomic


def verify():
    manifest = payload()
    pieces = json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))
    material = unreal.load_asset(ROOT + 'M_WeatheredDoor')
    if not isinstance(material, unreal.Material) or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
        raise RuntimeError('Missing/failed saved door material graph')
    report = {'source_revision': manifest['source_revision'], 'meshes': {}, 'textures': {}, 'dependencies': []}
    for name, row in pieces.items():
        asset = unreal.load_asset(ROOT + 'SM_' + name)
        if not isinstance(asset, unreal.StaticMesh) or asset.get_num_lods() != 4:
            raise RuntimeError('Missing saved mesh/four authored LODs: ' + name)
        counts = [asset.get_num_triangles(level) for level in range(4)]
        if counts != [lod['triangles'] for lod in row['lods']]:
            raise RuntimeError('Wrong authored LOD triangle counts: ' + name + ': ' + str(counts))
        if any(asset.get_num_sections(level) != 1 for level in range(4)) or asset.get_material(0) != material:
            raise RuntimeError('Wrong saved material binding: ' + name)
        if [str(slot.material_slot_name) for slot in asset.static_materials] != [row['material']]:
            raise RuntimeError('Wrong semantic material slot: ' + name)
        bounds = asset.get_bounds()
        for actual, expected in zip((bounds.origin - bounds.box_extent, bounds.origin + bounds.box_extent),
                                    row['lods'][0]['bounds_cm']):
            if any(abs(a - b) > .05 for a, b in zip((actual.x, actual.y, actual.z), expected)):
                raise RuntimeError('Wrong native-part fit: ' + name)
        # RGB tint and alpha metallic coverage are shader inputs, not display
        # colors. Check the render buffer as well as the source mesh description.
        dynamic = unreal.DynamicMesh()
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            asset, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
            unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=0))
        if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Cannot inspect saved door channels: ' + name)
        sample = row['lods'][0]
        matched = False
        # FBX may reorder triangles and their corners. Identify the authored
        # sample by position/UV together, rather than pinning render-buffer order.
        for triangle in range(dynamic.get_num_triangle_i_ds()):
            positions = unreal.GeometryScript_MeshQueries.get_triangle_positions(dynamic, triangle)
            for corner, position in enumerate(positions[1:]):
                if not positions[0] or any(abs(a - b) > .001 for a, b in
                                            zip((position.x, position.y, position.z), sample['first_position_cm'])):
                    continue
                uvs = unreal.GeometryScript_MeshQueries.get_triangle_u_vs(dynamic, 0, triangle)
                uv = uvs[corner]
                if not uvs[-1] or any(abs(a - b) > .0001 for a, b in zip((uv.x, uv.y), sample['first_uv'])):
                    continue
                colors = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                color = colors[corner + 1]
                if colors[-1] and [round(v * 255) for v in (color.r, color.g, color.b, color.a)] == sample['first_color_bytes']:
                    matched = True
                    break
            if matched:
                break
        if not matched:
            raise RuntimeError('Door UV orientation or packed tint/metal coverage changed on import: ' + name)
        report['meshes'][name] = counts
    samples = [node for node in unreal.MaterialEditingLibrary.get_material_expressions(material)
               if isinstance(node, unreal.MaterialExpressionTextureSample)]
    if {node.get_editor_property('texture').get_path_name().split('.')[0] for node in samples} != {
            ROOT + 'T_' + name for name in TEXTURES}:
        raise RuntimeError('Door graph has unsaved or incorrect texture inputs')
    for name in TEXTURES:
        texture = unreal.load_asset(ROOT + 'T_' + name)
        size = [texture.blueprint_get_size_x(), texture.blueprint_get_size_y()]
        if not texture.srgb or texture.compression_settings != unreal.TextureCompressionSettings.TC_BC7:
            raise RuntimeError('Wrong saved color texture format: ' + name)
        if texture.mip_gen_settings != unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE or any(
                value < 2 or value & (value - 1) for value in size):
            raise RuntimeError('Missing mipmapped power-of-two door texture: ' + name)
        report['textures'][name] = size
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                   include_hard_package_references=True)
    queue = [str(data.package_name) for data in registry.get_assets_by_path(ROOT.rstrip('/'), recursive=True)]
    visited = set()
    while queue:
        path = queue.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Non-product or missing door dependency: ' + path)
        visited.add(path)
        queue.extend(str(p) for p in registry.get_dependencies(path, options) or ()
                     if not str(p).startswith(('/Script/', '/Engine/')))
    report['dependencies'] = sorted(visited)
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'RivetedDoorVerification.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('RIVETED_DOOR_VERIFIED', report)
    return report


if __name__ == '__main__':
    verify()
