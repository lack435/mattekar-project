"""Import all 5 Water Tree Family meshes and shared bark/spray-leaf masters outside PIE (#9856)."""
import json
import os
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import import_tall_forks
import swamp_spray_leaf_material as spray
import temperate_conifer_authored_lods
import tree_mesh_import
from material_graph_edit import require_no_play_session
from tools.world_art import temperate_tree_catalog as trees

CORNER_ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
FORKS_ROOT = '/Game/Mattekar/Rendition/WorldArt/TallForks'
CORNER_SOURCE = trees.SOURCE.with_name('TemperateCorner')
REPO_ROOT = HERE.parents[1]


def _resolve_texture(candidates):
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise RuntimeError('Missing baked spray texture in any candidate path: ' + ', '.join(str(p) for p in candidates))


def _ensure_material(root, name):
    path = f'{root}/{name}'
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        mat = unreal.load_asset(path)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, root, unreal.Material, unreal.MaterialFactoryNew())
    if not isinstance(mat, unreal.Material):
        raise RuntimeError('Cannot load or create material: ' + path)
    return mat


def _spray_candidates(env_var, default_dir, artlab_subpath, filename):
    paths = []
    override = os.environ.get(env_var)
    if override:
        paths.append(Path(override) / filename)
    paths.append(default_dir / filename)
    artlab_root = REPO_ROOT.parent / 'mattekar-art-lab'
    paths.append(artlab_root / artlab_subpath / filename)
    return paths


def build_spray_masters():
    water_dir = REPO_ROOT / 'out/water_trees_9856/baked_sprays'
    water_albedo_path = _resolve_texture(_spray_candidates(
        'MATTEKAR_WATER_SPRAYS_OUT', water_dir,
        'source/assets/forked-water-tree/out/baked_sprays', 'T_WaterTreeSpray_Atlas.png'))
    water_fields_path = _resolve_texture(_spray_candidates(
        'MATTEKAR_WATER_SPRAYS_OUT', water_dir,
        'source/assets/forked-water-tree/out/baked_sprays', 'T_WaterTreeSpray_Fields.png'))
    w_albedo = spray.import_spray_texture(
        water_albedo_path, 'T_WaterTreeSpray_Atlas', is_albedo=True, root=CORNER_ROOT)
    w_fields = spray.import_spray_texture(
        water_fields_path, 'T_WaterTreeSpray_Fields', is_albedo=False, root=CORNER_ROOT)
    w_mat = _ensure_material(CORNER_ROOT, 'M_WaterOvalSprayLeaves')
    spray.build(
        w_mat, w_albedo, w_fields,
        tint=(1.00, 1.00, 1.00),
        far_tint=(0.94, 1.00, 0.96),
        far_leaf_rgb=(0.042, 0.115, 0.038),
        sss_range=(0.02, 0.12),
    )
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(w_mat)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(w_mat, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save M_WaterOvalSprayLeaves: {errors}')

    rb_dir = REPO_ROOT / 'out/water_trees_9856/baked_red_bole'
    rb_albedo_path = _resolve_texture(_spray_candidates(
        'MATTEKAR_RED_BOLE_SPRAYS_OUT', rb_dir,
        'source/assets/tall-forks/out/baked_red_bole', 'T_RedBoleSpray_Atlas.png'))
    rb_fields_path = _resolve_texture(
        _spray_candidates(
            'MATTEKAR_RED_BOLE_SPRAYS_OUT', rb_dir,
            'source/assets/tall-forks/out/baked_red_bole', 'T_RedBoleSpray_Fields.png')
        + _spray_candidates(
            'MATTEKAR_RED_BOLE_SPRAYS_OUT', rb_dir,
            'source/assets/tall-forks/textures', 'T_RedBoleSpray_Fields_Matte.png')
    )
    rb_albedo = spray.import_spray_texture(
        rb_albedo_path, 'T_RedBoleSpray_Atlas', is_albedo=True, root=FORKS_ROOT)
    rb_fields = spray.import_spray_texture(
        rb_fields_path, 'T_RedBoleSpray_Fields', is_albedo=False, root=FORKS_ROOT)
    rb_mat = _ensure_material(FORKS_ROOT, 'M_RedBoleSprayLeaves')
    spray.build(
        rb_mat, rb_albedo, rb_fields,
        tint=(0.30, 0.36, 0.35),
        far_tint=(0.28, 0.34, 0.34),
        far_leaf_rgb=(0.015, 0.042, 0.028),
        sss_range=(0.004, 0.026),
    )
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(rb_mat)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(rb_mat, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save M_RedBoleSprayLeaves: {errors}')

    return w_mat, rb_mat


def install_corner_water_tree(asset, bark, leaves):
    mesh = tree_mesh_import.import_mesh(CORNER_ROOT, asset, CORNER_SOURCE / (asset + '.glb'))
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    mesh.set_editor_property('static_materials', [
        unreal.StaticMaterial(material_interface=bark, material_slot_name='Bark'),
        unreal.StaticMaterial(material_interface=leaves, material_slot_name='Leaves'),
    ])
    for index in range(2):
        editor.set_lod_material_slot(mesh, 0, index, index)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = True
    mesh.set_editor_property('nanite_settings', nanite)
    nanite.enabled = False
    nanite.fallback_target = unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles = 1
    nanite.fallback_relative_error = 0
    editor.set_nanite_settings(mesh, nanite, apply_changes=True)
    temperate_conifer_authored_lods.install(mesh)
    editor.remove_collisions(mesh)
    editor_count = mesh.get_num_lods()
    mesh.set_editor_property('lod_for_collision', editor_count - 1)
    record = json.loads((CORNER_SOURCE / (asset + '.provenance.json')).read_bytes())
    padding = max(140, record['geometry']['maximum_wind_offset_cm'])
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(padding, padding, padding))
    levels = record['lod']['screen_sizes']
    if len(levels) != editor_count:
        raise RuntimeError('Unexpected LOD count for ' + asset)
    for level in range(editor_count):
        name = asset + (f'-lod{level}' if level else '')
        expected = json.loads((CORNER_SOURCE / (name + '.provenance.json')).read_bytes())
        if (mesh.get_num_triangles(level) != expected['geometry']['triangles']
                or editor.get_num_uv_channels(mesh, level) != 3
                or [editor.get_lod_material_slot(mesh, level, i)
                    for i in range(mesh.get_num_sections(level))] != [0, 1]):
            raise RuntimeError('Incorrect triangle count, wind coordinates or slots on ' + name)
    library = unreal.EditorAssetLibrary
    if not library.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + asset)
    stubs = CORNER_ROOT + '/' + asset + '/Materials'
    if library.does_directory_exist(stubs) and not library.delete_directory(stubs):
        raise RuntimeError('Cannot remove generated GLB material stubs for ' + asset)
    print('WATER_CORNER', asset, [mesh.get_num_triangles(i) for i in range(editor_count)])


def build():
    require_no_play_session('Importing Water Tree Family')
    trees.build_specs()
    water_leaves, _red_leaves = build_spray_masters()
    import_tall_forks.build()
    river_bark = unreal.load_asset(FORKS_ROOT + '/M_RiverForkBark')
    if not river_bark:
        raise RuntimeError('Missing M_RiverForkBark after TallForks import')
    for asset in ('forked-water-tree', 'forked-water-tree-v1'):
        install_corner_water_tree(asset, river_bark, water_leaves)
    print('WATER_TREE_FAMILY_IMPORTED')


if __name__ == '__main__':
    build()
