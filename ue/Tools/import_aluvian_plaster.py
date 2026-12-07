"""Save the accepted Aluvian exterior plaster and update its authored bindings."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from tools.aluvian_plaster_payload import load
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Aluvian/Plaster'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/'
TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern/'


def require(path):
    value = unreal.load_asset(path)
    if not value:
        raise RuntimeError('Missing accepted plaster dependency: ' + path)
    return value


def save(asset):
    if not asset:
        raise RuntimeError('Plaster asset creation failed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Could not save ' + asset.get_path_name())
    return asset


def texture(channel):
    name = 'T_Weathered_' + channel
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE / 'maps' / ('plaster_' + channel + '.png')),
                           destination_path=ROOT.rstrip('/'), destination_name=name,
                           automated=True, replace_existing=True, save=False,
                           factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = require(ROOT + name)
    result.set_editor_property('srgb', channel == 'base')
    compression = {'base': unreal.TextureCompressionSettings.TC_DEFAULT,
                   'normal': unreal.TextureCompressionSettings.TC_BC7,
                   'orm': unreal.TextureCompressionSettings.TC_MASKS}[channel]
    result.set_editor_property('compression_settings', compression)
    result.set_editor_property('never_stream', False)
    result.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
    result.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
    return save(result)


def build_materials(payload):
    textures = {'stone': {channel: texture(channel) for channel in ('base', 'normal', 'orm')},
                'clean': {'base': require(payload['clean_texture'])},
                'floor': {channel: require(TAVERN + 'T_Board_floor_' + channel)
                          for channel in ('base', 'normal', 'orm')}}
    prefix = (SOURCE / 'weathering.hlsl').read_text(encoding='ascii') + '\n'
    result = {}
    for name, record in payload['materials'].items():
        maps = textures if record['shader'] in ('gable.hlsl', 'framed.hlsl') else {key: textures[key] for key in ('stone', 'clean')}
        code = prefix + (SOURCE / record['shader']).read_text(encoding='ascii')
        candidate = material(maps, SOURCE / record['shader'], record['kind'], model_space=True,
                             shader_code=code, exterior_weather={'response': weather.PLASTER})
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
        if errors:
            raise RuntimeError('Plaster shader failed: ' + name + ': ' + str(errors))
        result[name] = save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT + 'M_' + name))
        print('ALUVIAN_PLASTER_MATERIAL', name)
    return result


def mesh_binding(path, candidate):
    mesh = require(path)
    before = [mesh.get_num_triangles(lod) for lod in range(mesh.get_num_lods())]
    if mesh.get_material(0) != candidate:
        mesh.set_material(0, candidate)
        save(mesh)
    after = [mesh.get_num_triangles(lod) for lod in range(mesh.get_num_lods())]
    if before != after:
        raise RuntimeError('Plaster binding changed geometry/LODs: ' + path)
    print('ALUVIAN_PLASTER_BINDING', path, after)


def presentation_bindings(path, materials, *, tavern=False):
    asset = require(path)
    parts = list(asset.get_editor_property('parts'))
    changed = False
    for part in parts:
        if tavern and not part.get_editor_property('exterior'):
            continue
        surfaces = list(part.get_editor_property('surfaces'))
        for surface in surfaces:
            previous = surface.get_editor_property('material')
            if not previous or previous.get_path_name().split('.')[0] != TAVERN + 'M_ExteriorPlaster':
                continue
            layout = 'Gable' if tavern and surface.get_editor_property('slot') == 4 else 'Panel'
            surface.set_editor_property('material', materials[layout])
            changed = True
        part.set_editor_property('surfaces', surfaces)
    if changed:
        asset.set_editor_property('parts', parts)
        save(asset)
    print('ALUVIAN_PLASTER_PRESENTATION', path, changed)


def bind(materials):
    mesh_binding(TAVERN + 'SM_Architecture_Gable_0_Exterior', materials['TavernGable'])
    mesh_binding('/Game/Mattekar/Rendition/Holtburg/Grocer/SM_Gable_plaster', materials['Infill'])
    mesh_binding('/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/SM_plaster', materials['Wall'])
    presentation_bindings(TAVERN + 'DA_Tavern', materials, tavern=True)
    for name in ('DA_Surrounds', 'DA_Mage'):
        presentation_bindings('/Game/Mattekar/Rendition/Holtburg/Town/' + name, materials)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent Aluvian plaster')
    payload = load(SOURCE)
    materials = build_materials(payload)
    bind(materials)
    print('ALUVIAN_PLASTER_SAVED', len(materials), 'masters, automatic mesh LODs preserved')


if __name__ == '__main__':
    build()
