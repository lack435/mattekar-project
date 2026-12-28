"""Import the public earth-tunnel and standing-lantern payload outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
import earth_cut_finish
from import_cottage_props import save
from import_earth_tunnel_materials import (
    SOURCE, EARTH_ROOT, LANTERN_ROOT, hidden_material,
    lantern_materials, output_filter,
)
from material_graph_edit import require_no_play_session


def check_payload(folder):
    manifest = json.loads((folder / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.earth-tunnel-promotion.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid payload identity/license')
    for name, digest in manifest['files'].items():
        path = (folder / name).resolve()
        if not path.is_relative_to(folder.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Payload mismatch: ' + name)


def texture(folder, root, name, filename, normal=False):
    task = unreal.AssetImportTask()
    task.filename = str(folder / filename)
    task.destination_path = root.rstrip('/')
    task.destination_name = name
    task.automated = task.replace_existing = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = unreal.load_asset(root + name)
    if not result:
        raise RuntimeError('Cannot import ' + name)
    result.srgb = not normal
    result.compression_no_alpha = False
    result.compression_settings = (unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP
                                   if normal else unreal.TextureCompressionSettings.TC_DEFAULT)
    result.address_x = result.address_y = unreal.TextureAddress.TA_WRAP
    save(result)
    return result


def correct_earth_winding(asset):
    """Compensate the legacy payload's mirrored Y without changing its normals.

    These FBXs mirror the authored positions/normals but retain the original
    triangle order. UE expects the opposite winding. Two-sided rendering hid
    that mismatch, while signed distance fields treated the cavity as solid.
    Run once on the freshly imported four LODs, before saving.
    """
    descriptions = []
    never_stream = asset.get_editor_property('never_stream')
    for level in range(asset.get_num_lods()):
        description = asset.get_static_mesh_description(level)
        for index in range(description.get_polygon_count()):
            description.reverse_polygon_facing(unreal.PolygonID(index))
        descriptions.append(description)
    asset.build_from_static_mesh_descriptions(descriptions, False, False)
    asset.set_editor_property('never_stream', never_stream)


def mesh(folder, root, name, material, sizes):
    task = unreal.AssetImportTask()
    task.filename = str(folder / (name + '_LOD0.fbx'))
    task.destination_path = root.rstrip('/')
    task.destination_name = 'SM_' + name
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = data.generate_lightmap_u_vs = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    data.compute_weighted_normals = data.remove_degenerates = False
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = next((obj for obj in task.get_objects() if isinstance(obj, unreal.StaticMesh)), None)
    if not result:
        raise RuntimeError('Cannot import ' + name)
    result.set_material(0, material)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level in range(4):
        if level and editor.import_lod(result, level, str(folder / (name + f'_LOD{level}.fbx'))) != level:
            raise RuntimeError('Cannot import authored LOD: ' + name)
        settings = editor.get_lod_build_settings(result, level)
        settings.recompute_normals = settings.recompute_tangents = settings.compute_weighted_normals = False
        settings.use_full_precision_u_vs = True
        if root == EARTH_ROOT and level == 0:
            settings.max_lumen_mesh_cards = 16
        editor.set_lod_build_settings(result, level, settings)
    editor.set_lod_screen_sizes(result, sizes)
    if name in earth_cut_finish.TURN_PARTS:
        # Reimport can retain the donor's old FBX slot beside the exported slot.
        # All four authored levels have a single earth section.
        for level in range(4):
            if result.get_num_sections(level) != 1:
                raise RuntimeError('Unexpected cut-earth section count: ' + name)
            editor.set_lod_material_slot(result, 0, level, 0)
        result.set_editor_property('static_materials', list(result.static_materials)[:1])
    if root == EARTH_ROOT and name not in earth_cut_finish.TURN_PARTS:
        correct_earth_winding(result)
    counts = [result.get_num_triangles(level) for level in range(4)]
    # Tiny glazing/flame parts keep their silhouette; the housing carries reduction.
    if result.get_num_lods() != 4 or not all(a >= b > 0 for a, b in zip(counts, counts[1:])):
        raise RuntimeError('Invalid authored LOD chain: ' + name + ' ' + str(counts))
    result.set_editor_property('allow_cpu_access', True)
    dungeon_lod.apply(result)
    save(result)
    return result


def build_earth():
    require_no_play_session('Importing earth tunnels')
    check_payload(SOURCE / 'EarthTunnel')
    texture(SOURCE / 'EarthTunnel', EARTH_ROOT, 'T_Earth_floor', 'earth-floor.png')
    surface, transition, turn = earth_cut_finish.build(texture)
    hidden_material(EARTH_ROOT)
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    result = {}
    try:
        for name in ('Bend', 'Inlet', 'Outlet', 'Straight', 'MossTransition'):
            material = turn if name in earth_cut_finish.TURN_PARTS else surface
            result[name] = mesh(SOURCE / 'EarthTunnel', EARTH_ROOT, name,
                                transition if name == 'MossTransition' else material, [1, .35, .13, .045])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('EARTH_TUNNEL_SAVED', {name: [asset.get_num_triangles(i) for i in range(4)]
                                 for name, asset in result.items()})
    return result


def build():
    result = build_earth()
    check_payload(SOURCE / 'StandingLantern')
    iron = texture(SOURCE / 'StandingLantern', LANTERN_ROOT, 'T_WorkedIron', 'worked-iron.png')
    iron.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    iron.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    iron.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    iron.set_editor_property('never_stream', False)
    save(iron)
    lantern = lantern_materials(iron)
    hidden_material(LANTERN_ROOT)
    output_filter()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        for part, material in lantern.items():
            result[part] = mesh(SOURCE / 'StandingLantern', LANTERN_ROOT, part, material, [1, .25, .10, .035])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    return result


if __name__ == '__main__':
    build()
