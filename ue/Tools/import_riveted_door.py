"""Reimport the shared riveted door from public sources and its editable saved graph."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from holtburg_texture_settings import configure as configure_texture
from import_cottage_props import save
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/RivetedDoor'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/RivetedDoor/'
TEXTURES = {'WorkedIron': 'worked-iron-v1.png', 'RoughFoundation': 'rough-foundation-v1.png'}


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.riveted-door.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid riveted door identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Riveted door payload mismatch: ' + name)
    return manifest


def textures():
    result = {}
    for name, filename in TEXTURES.items():
        task = unreal.AssetImportTask()
        task.filename = str(SOURCE / filename)
        task.destination_path = ROOT.rstrip('/')
        task.destination_name = 'T_' + name
        task.automated = task.replace_existing = True
        task.save = False
        task.factory = unreal.TextureFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT + 'T_' + name)
        if not texture:
            raise RuntimeError('Cannot import riveted door texture: ' + name)
        configure_texture(texture, True)
        texture.address_x = texture.address_y = unreal.TextureAddress.TA_WRAP
        save(texture)
        result[name] = texture
    return result


def material(maps):
    result = unreal.load_asset(ROOT + 'M_WeatheredDoor')
    if not isinstance(result, unreal.Material):
        raise RuntimeError('Missing checked-in editable riveted door material graph')
    editing = unreal.MaterialEditingLibrary
    samples = [node for node in editing.get_material_expressions(result)
               if isinstance(node, unreal.MaterialExpressionTextureSample)]
    expected = {'T_WorkedIron': maps['WorkedIron'], 'T_RoughFoundation': maps['RoughFoundation']}
    if len(samples) != 2:
        raise RuntimeError('Unexpected riveted door texture graph')
    for node in samples:
        texture = node.get_editor_property('texture')
        if not texture or texture.get_name() not in expected:
            raise RuntimeError('Unexpected riveted door texture dependency')
        node.set_editor_property('texture', expected[texture.get_name()])
    exempt(result, 'interior')
    editing.recompile_material(result)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:
        raise RuntimeError('Riveted door shader errors: ' + str(errors))
    save(result)
    return result


def mesh(name, row, finish):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / row['lods'][0]['file'])
    task.destination_path = ROOT.rstrip('/')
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
    existing = unreal.load_asset(ROOT + 'SM_' + name)
    if existing:
        previous = existing.get_editor_property('asset_import_data')
        for key in ('normal_import_method', 'vertex_color_import_option', 'compute_weighted_normals',
                    'remove_degenerates', 'generate_lightmap_u_vs'):
            previous.set_editor_property(key, data.get_editor_property(key))
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = next((obj for obj in task.get_objects() if isinstance(obj, unreal.StaticMesh)), None)
    if not asset or len(asset.static_materials) != 1:
        raise RuntimeError('Cannot import single-material door piece: ' + name)
    asset.set_material(0, finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level, lod in enumerate(row['lods']):
        if level and editor.import_lod(asset, level, str(SOURCE / lod['file'])) != level:
            raise RuntimeError('Cannot import authored door LOD: ' + name + ':' + str(level))
        settings = editor.get_lod_build_settings(asset, level)
        settings.use_full_precision_u_vs = True
        settings.recompute_normals = settings.recompute_tangents = settings.compute_weighted_normals = False
        editor.set_lod_build_settings(asset, level, settings)
    if asset.get_num_lods() != 4:
        raise RuntimeError('Missing authored door LODs: ' + name)
    dungeon_lod.apply(asset)
    save(asset)
    return asset


def build():
    require_no_play_session('Importing the riveted door')
    manifest = payload()
    pieces = json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))
    finish = material(textures())
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        meshes = {name: mesh(name, row, finish) for name, row in pieces.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    report = {'source_revision': manifest['source_revision'],
              'meshes': {name: [asset.get_num_triangles(i) for i in range(4)] for name, asset in meshes.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'RivetedDoorImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('RIVETED_DOOR_SAVED', len(meshes))


if __name__ == '__main__':
    build()
