"""Rebuild both accepted forked weeping broadleaf variants (V0 + V1) solely from public SourceArt."""
import hashlib
import json
from pathlib import Path
import struct
import sys

import unreal

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSETS = (
    'temperate-forked-weeping-tree',
    'temperate-forked-weeping-tree-v1',
)
MATERIAL_NAME = 'M_temperate_forked_weeping_tree'


def _validated_source(source, asset):
    record = json.loads((source / f'{asset}.provenance.json').read_text(encoding='ascii'))
    glb = source / f'{asset}.glb'
    assert record['provenance'] == 'ProjectAuthored' and record['spdx_license'] == 'MIT'
    glb_bytes = glb.read_bytes()
    assert hashlib.sha256(glb_bytes).hexdigest() == record['export']['sha256']
    assert hashlib.sha256((source / f'{asset}.mesh.json').read_bytes()).hexdigest() == record['promotion']['sha256']
    json_size = struct.unpack_from('<I', glb_bytes, 12)[0]
    glb_doc = json.loads(glb_bytes[20:20 + json_size])
    for primitive in glb_doc['meshes'][0]['primitives']:
        colors = glb_doc['accessors'][primitive['attributes']['COLOR_0']]
        if colors['type'] != 'VEC4':
            raise RuntimeError(f'{asset} GLB must preserve VEC4 vertex color for wind alpha')
    return record, glb


def _configure_mesh(mesh, material, asset, record, source, editor):
    import creature_tree_picking
    from temperate_tree_lods import build_lods
    from tree_mesh_import import warn_mesh_budget

    settings = mesh.get_editor_property('nanite_settings')
    settings.enabled = False
    settings.fallback_target = unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    settings.fallback_percent_triangles = 1
    settings.fallback_relative_error = 0
    editor.set_nanite_settings(mesh, settings, apply_changes=True)
    editor.remove_collisions(mesh)
    for section in range(mesh.get_num_sections(0)):
        editor.set_lod_material_slot(mesh, 0, section, 0)
    mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
        material_interface=material, material_slot_name='ForkedTree')])
    motion_bound = max(140, record.get('geometry', {}).get('maximum_wind_offset_cm', 230))
    mesh.set_editor_property('positive_bounds_extension', unreal.Vector(motion_bound, motion_bound, motion_bound))
    mesh.set_editor_property('negative_bounds_extension', unreal.Vector(motion_bound, motion_bound, motion_bound))
    creature_tree_picking.apply(mesh, asset)
    build_lods(mesh)
    warn_mesh_budget(mesh)

    counts = []
    levels = len(record['lod']['screen_sizes'])
    for level in range(levels):
        name = asset + (f'-lod{level}' if level else '')
        lod_rec = json.loads((source / f'{name}.provenance.json').read_text(encoding='ascii'))
        count = mesh.get_num_triangles(level)
        expected_uvs = 5 if level == 0 else 3
        if count != lod_rec['geometry']['triangles'] or editor.get_num_uv_channels(mesh, level) != expected_uvs:
            raise RuntimeError(
                f'Forked tree {asset} LOD{level} topology/UV mismatch: '
                f'tris={count} (exp {lod_rec["geometry"]["triangles"]}), '
                f'uvs={editor.get_num_uv_channels(mesh, level)} (exp {expected_uvs})'
            )
        counts.append(count)
    return counts


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the forked weeping trees')

    from forked_weeping_tree_material import build as build_material
    import material_weather_intent
    from tree_mesh_import import import_mesh

    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'

    material = unreal.load_asset(f'{ROOT}/{MATERIAL_NAME}')
    if material is None:
        material = tools.create_asset(MATERIAL_NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    build_material(material)
    material_weather_intent.clear(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
        raise RuntimeError('Cannot save forked tree material: ' + material.get_path_name())

    summary = {}
    for asset in ASSETS:
        record, glb = _validated_source(source, asset)
        mesh = import_mesh(ROOT, asset, glb, nanite_enabled=False)
        counts = _configure_mesh(mesh, material, asset, record, source, editor)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save forked tree mesh: ' + mesh.get_path_name())
        summary[asset] = counts

    print('FORKED_WEEPING_TREE_SAVED', summary)


if __name__ == '__main__':
    build()
