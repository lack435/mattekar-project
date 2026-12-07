"""Import the public, accepted two-ended earth/plaster connector without art-lab."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_cottage_props import save
from import_earth_tunnel import correct_earth_winding
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/PlasterTransition'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/PlasterTransition/'
EARTH = '/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/'
CHAMBER = '/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/'
FINISHES = {'Earth': EARTH + 'M_Earth', 'ArchStone': CHAMBER + 'Arches/M_ArchStone',
            'Bedding': CHAMBER + 'M_Bedding', 'EarthFade': EARTH + 'M_MossTransition'}


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.earth-plaster-transition.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid earth/plaster payload identity or license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Earth/plaster payload mismatch: ' + name)
    return json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))


def mesh(name, row, finishes, *, source=SOURCE, root=ROOT):
    task = unreal.AssetImportTask()
    task.filename = str(source / row['files'][0])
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
        raise RuntimeError('Cannot import earth/plaster mesh: ' + name)
    roles = row['materials']
    slots = [str(slot.material_slot_name) for slot in result.static_materials]
    if len(slots) != len(roles) or (len(roles) > 1 and sorted(slots) != sorted(roles)):
        raise RuntimeError('Unexpected earth/plaster material slots: ' + str(slots))
    for index, slot in enumerate(slots):
        result.set_material(index, finishes[roles[0] if len(roles) == 1 else slot])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level in range(4):
        if level and editor.import_lod(result, level, str(source / row['files'][level])) != level:
            raise RuntimeError('Cannot import authored earth/plaster LOD ' + str(level))
        settings = editor.get_lod_build_settings(result, level)
        settings.recompute_normals = settings.recompute_tangents = settings.compute_weighted_normals = False
        settings.use_full_precision_u_vs = True
        if level == 0:
            settings.max_lumen_mesh_cards = 16
        editor.set_lod_build_settings(result, level, settings)
    # The established earth exporter preserves analytical normals through its
    # mirrored payload. The new collar uses the accepted arch export convention.
    if name == 'Straight':
        correct_earth_winding(result)
    counts = [result.get_num_triangles(level) for level in range(4)]
    if counts != row['triangles'] or not all(first > second > 0 for first, second in zip(counts, counts[1:])):
        raise RuntimeError('Wrong authored earth/plaster LOD chain: ' + name + str(counts))
    result.set_editor_property('allow_cpu_access', True)
    dungeon_lod.apply(result)
    save(result)
    return result


def build():
    require_no_play_session('Importing the earth/plaster connector')
    rows = payload()
    finishes = {role: unreal.load_asset(path) for role, path in FINISHES.items()}
    if not all(finishes.values()):
        raise RuntimeError('The shared earth and furnished-room finishes must be installed first')
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        assets = {name: mesh(name, row, finishes) for name, row in rows.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('EARTH_PLASTER_SAVED', {name: [asset.get_num_triangles(i) for i in range(4)]
                                for name, asset in assets.items()})
    return assets


if __name__ == '__main__':
    build()
