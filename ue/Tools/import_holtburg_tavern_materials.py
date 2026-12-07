"""Import one saved tavern material batch outside PIE from public source art."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
from preview_holtburg_tavern_patch import material
from holtburg_texture_settings import configure as configure_texture
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def maps(source, family, directory, prefix):
    result = {}
    for channel in ('base', 'normal', 'orm'):
        name = 'T_'+family+'_'+channel
        task = unreal.AssetImportTask()
        for key, value in dict(filename=str(source/directory/f'{prefix}_{channel}.png'),
                               destination_path=ROOT, destination_name=name, automated=True,
                               replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
            task.set_editor_property(key, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT+'/'+name)
        if not texture:
            raise RuntimeError('Texture import failed: '+name)
        texture.set_editor_property('srgb', channel == 'base')
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT
                                    if channel == 'base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        texture.set_editor_property('never_stream', False)
        if family == 'Foundation':
            configure_texture(texture, channel == 'base')
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Texture save failed: '+name)
        result[channel] = texture
    return result


def save(name, textures, shader, kind, specular=None, *, exterior=None, dry=None):
    """exterior: the weather preset of a finish the tavern's owner binds outdoors (#2770); dry: why
    an indoor finish stays dry. Exterior_0 keeps its own deck composition."""
    if (exterior is None) == (dry is None) and name != 'Exterior_0':
        raise ValueError('Declare the weather of tavern finish '+name)
    if exterior is not None and specular is not None:
        raise ValueError('A specular override would bypass the weather of '+name)
    candidate = material(textures, shader, kind,
                         exterior_weather=None if exterior is None else {'response': exterior})
    if dry:
        exempt(candidate, dry)
    if name == 'Exterior_0':
        from tavern_deck_weather import compose
        compose(candidate)
        unreal.MaterialEditingLibrary.recompile_material(candidate)
    if specular is not None:
        mel = unreal.MaterialEditingLibrary
        node = mel.create_material_expression(candidate, unreal.MaterialExpressionConstant)
        node.set_editor_property('r', specular)
        mel.connect_material_property(node, '', unreal.MaterialProperty.MP_SPECULAR)
        mel.recompile_material(candidate)
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT+'/M_'+name)
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Material save failed: '+name)
    print('TAVERN_MATERIAL_SAVED', name)


def build(batch):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved materials')
    source = validate()
    textures = {family: maps(source, 'Board_'+family, 'maps/study', family)
                for family in ('floor', 'wall')}
    textures['stone'] = maps(source, 'Stone', 'maps/study', 'stone')
    if batch == 'base':
        # The room surfaces: the shell slots and pieces inside the tavern. Kinds 0, 5 and 6 are also
        # worn by placements that stand outdoors, so they compose the gated stage (#4596).
        for kind in (0, 1, 5, 6, 7):
            shader = 'tavern_surface_v12.hlsl' if kind == 0 else 'tavern_surface.hlsl'
            if kind in (0, 5, 6):
                save('Surface_'+str(kind), textures, source/'study'/shader, kind, exterior=weather.STONE)
            else:
                save('Surface_'+str(kind), textures, source/'study'/shader, kind, dry='interior')
        save('StoneRelief', textures, source/'study/relief_surface.hlsl', 2, dry='interior')
        save('Countertop', textures, source/'study/countertop.hlsl', 0, .08, dry='interior')
    elif batch == 'exterior':
        # Kind 1 is the stone wall, 5 the plank cladding and 6 the framing timber.
        for kind, response in ((0, None), (1, weather.STONE), (5, weather.OAK), (6, weather.OAK)):
            save('Exterior_'+str(kind), textures, source/'study/tavern_exterior.hlsl', kind, exterior=response)
        textures['stone'] = maps(source, 'Plaster', 'maps/gable', 'plaster')
        save('ExteriorPlaster', textures, source/'gable/exterior_plaster.hlsl', 0, exterior=weather.PLASTER)
    elif batch == 'gable':
        textures['stone'] = maps(source, 'Plaster', 'maps/gable', 'plaster')
        # gable.py roles: plaster, timber, iron. The iron also trims the upper room's entry, unbound.
        for kind, response in enumerate((weather.PLASTER, weather.OAK, weather.IRON)):
            save('Gable_'+str(kind), textures, source/'gable/gable.hlsl', kind, exterior=response)
        for name, shader, kind in (('EntryPlaster', 'entry.hlsl', 0),
                                   ('EntryTimber', 'entry_timber.hlsl', 1),
                                   ('EntryRoom', 'entry_room.hlsl', 0)):
            save(name, textures, source/'gable'/shader, kind, dry='interior')
    elif batch == 'foundation':
        textures['stone'] = maps(source, 'Foundation', 'maps/foundation', 'stone')
        save('Foundation', textures, source/'study/relief_surface.hlsl', 2, exterior=weather.STONE)
        mortar = unreal.new_object(unreal.Material)
        mortar.set_editor_property('used_with_instanced_static_meshes', True)
        mel = unreal.MaterialEditingLibrary
        color = mel.create_material_expression(mortar, unreal.MaterialExpressionConstant3Vector)
        color.set_editor_property('constant', unreal.LinearColor(.028, .025, .021, 1))
        mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
        roughness = mel.create_material_expression(mortar, unreal.MaterialExpressionConstant)
        roughness.set_editor_property('r', 1)
        mel.connect_material_property(roughness, '', unreal.MaterialProperty.MP_ROUGHNESS)
        # The composer needs every dry channel: the engine's unconnected defaults, made explicit.
        specular = mel.create_material_expression(mortar, unreal.MaterialExpressionConstant)
        specular.set_editor_property('r', .5)
        mel.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        flat = mel.create_material_expression(mortar, unreal.MaterialExpressionConstant3Vector)
        flat.set_editor_property('constant', unreal.LinearColor(0, 0, 1, 0))
        mel.connect_material_property(flat, '', unreal.MaterialProperty.MP_NORMAL)
        # Exterior corners and the rooms' piers share it; only the bound exterior pieces get wet.
        weather.compose(mortar, weather.STONE, walls=True, owner_gate=weather.EXTERIOR_GATE)
        mel.recompile_material(mortar)
        saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(mortar, ROOT+'/M_Mortar')
        if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Mortar material save failed')
    else:
        raise ValueError('Unknown material batch: '+batch)


if __name__ == '__main__':
    build(sys.argv[1])
