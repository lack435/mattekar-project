"""Saved material recipes for the approved interior prop batch."""
from pathlib import Path
import unreal

import preview_tavern_tableware as tableware
import preview_firewood as firewood
import preview_cooperage as cooperage
import preview_iron_chandelier as chandelier
import preview_cooking_forge as forge
import preview_general_store_props as store
import preview_inn_bed as bed
import preview_inn_tableware as inn_tableware
import preview_cellar_storage as cellar
import preview_cooperage_finish as cooperage_finish
import preview_wall_lantern as lantern
import authored_roof_weather as weather
import material_weather_intent as intent

ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
# Weather intent (#2770). The authored-prop owner binds a gated part to its source object's
# weather, so an outdoor placement gets wet and an env-cell one stays dry: every opaque finish is
# gated, whichever rooms its prop usually furnishes (#4458). A family's rooms are no guide (6,480
# placements of "room-only" props stand outdoors) and a server-spawned object can stand anywhere.
# Parts not listed carry their own stage (the forge's clay roof) or are translucent (lantern glass
# and flame).
EXTERIOR = {
    'chandelier': {'iron': weather.IRON, 'edge': weather.IRON, 'brace': weather.IRON,
                   'fitting': weather.IRON, 'chain': weather.IRON, 'fuel': weather.IRON,
                   'wood': weather.OAK},
    'hearth': {'stone': weather.STONE, 'hearth': weather.STONE, 'mortar': weather.STONE,
               'soot': weather.STONE, 'clay': weather.PLASTER, 'ash': weather.PLASTER,
               'wood': weather.OAK},
    'store': {'oak': weather.OAK, 'crate-oak': weather.OAK, 'dark': weather.OAK,
              'shelf-leather': weather.OAK, 'cord': weather.OAK, 'feather': weather.OAK,
              'shelf-pages': weather.PLASTER, 'steel': weather.IRON, 'iron': weather.IRON,
              'brass': weather.IRON, 'blueglass': weather.IRON, 'cork': weather.OAK},
    'forge': {'stone': weather.STONE, 'arch': weather.STONE, 'mortar': weather.STONE,
              'soot': weather.STONE, 'wood': weather.OAK, 'iron': weather.IRON,
              'brace': weather.IRON, 'fitting': weather.IRON},
    'firewood': {'bark': weather.OAK, 'endgrain': weather.OAK, 'split': weather.OAK},
    'cooperage': {'oak': weather.OAK, 'dark': weather.OAK, 'iron': weather.IRON,
                  'edge': weather.IRON, 'brass': weather.IRON, 'kettle': weather.IRON},
    'lantern': {'iron': weather.IRON, 'edge': weather.IRON, 'fuel': weather.IRON},
    'oak': {'oak': weather.OAK},
    'small': {'glass': weather.IRON, 'cork': weather.OAK, 'twine': weather.OAK,
              'berry': weather.PLASTER, 'stem': weather.PLASTER, 'leaf': weather.PLASTER},
}
# Generated ('baked') parts are a generated model's own maps, of any material; they take the stone response,
# the accepted reference finish, between oak's and iron's.
BAKED_RESPONSE = weather.STONE
# Heat parts keep their own animated or glowing material: the forge's coal, the hearth's char and
# embers, a baked part's painted embers (GLOW_SUFFIX). The cooking tripod's stew is a liquid under
# the kettle's rim.
DRY = {('forge', 'coal'): 'emissive', ('hearth', 'char'): 'emissive', ('hearth', 'ember'): 'emissive',
       ('cooperage', 'stew'): 'liquid'}
# A baked family's maps, by part: base colour (sRGB), normal (OpenGL green, as glTF stores it) and
# glTF metallic-roughness (G roughness, B metallic), saved as <part>-<map>.png beside its payload.
BAKED_MAPS = ('base', 'normal', 'mr')
# Baked parts drawn two-sided: Meshy builds loose straw from overlapping shards, some wound inward, which a one-sided
# material culls into see-through holes (the batch-13 haystack).
TWO_SIDED_BAKED = frozenset({'haystack'})
# Baked parts with a lower specular than the engine's 0.5: weathered timber caught the sky at grazing angles as a
# white sheen over its grain, which retail's unlit-specular wood never shows (the batch-18 wreckage).
SPECULAR_BAKED = {'wreckage': 0.15, 'tumerok_torch': 0.15, 'tiki_torch': 0.15, 'orb_staff': 0.15}
# Baked parts that glow by their own paint (the batch-17 hanging braziers' coals, split off as '<part>_embers'): the base
# colour squared and scaled drives emission, so the orange heat between the lumps glows and the black charcoal does not.
GLOW_SUFFIX = '_embers'
GLOW_STRENGTH = 8.0
# Glowing parts whose coals breathe (#4561): the glow swells and ebbs by depth around its strength over period seconds,
# each placement at its own phase (its position, and an instance's own random), so a hall of them never pulses together.
BREATHING_BAKED = {'coal_pedestal_embers': (5.0, .3)}


def weather_intent(candidate, family, part):
    """Declare a prop finish's weather intent before it is promoted or saved. A material rebuilt in
    its own package keeps that package's old declaration, so it is cleared first."""
    part = part.split('__')[0]
    intent.clear(candidate)
    if family == 'baked' and part.endswith(GLOW_SUFFIX):
        intent.exempt(candidate, 'emissive')
        return candidate
    response = BAKED_RESPONSE if family == 'baked' else EXTERIOR.get(family, {}).get(part)
    if response:
        weather.compose_exterior(candidate, {'response': response})
        unreal.MaterialEditingLibrary.recompile_material(candidate)
    elif (family, part) in DRY:
        intent.exempt(candidate, DRY[(family, part)])
    return candidate


def saved_textures(family):
    """The maps an earlier import saved, for a material-only rebuild."""
    names = {'forge': {'clay_' + c: 'T_Forge_clay_' + c for c in ('base', 'normal')},
             'firewood': {c: 'T_Bark_' + c for c in ('base', 'normal', 'roughness')},
             'baked': {'pot-' + c: 'T_Baked_pot_' + c for c in BAKED_MAPS}}.get(family, {})
    textures = {key: unreal.load_asset(ROOT + name) for key, name in names.items()}
    missing = [name for key, name in names.items() if not textures[key]]
    if missing:
        raise RuntimeError('Missing saved prop maps: ' + ', '.join(missing))
    return textures


def import_texture(file, name, linear=False):
    task = unreal.AssetImportTask()
    task.filename = str(file)
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + name)
    if not texture:
        raise RuntimeError('Texture import failed: ' + str(file))
    texture.set_editor_property('srgb', not linear)
    if linear:
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    texture.set_editor_property('max_texture_size', 2048)
    texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    return texture


def material(family, part, directory, textures):
    part = part.split('__')[0]
    path = ROOT + 'M_' + family + '_' + part.replace('-', '_')
    # Load an existing package before replacing its object. Otherwise SaveAsset
    # can load the old disk export over the duplicate during first promotion.
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.load_asset(path)
    if family == 'forge':
        for channel in ('base', 'normal'):
            key = 'clay_' + channel
            if key not in textures:
                textures[key] = import_texture(directory / (key + '.png'),
                                               'T_Forge_' + key, channel == 'normal')
        candidate = forge.material(part, {c: textures['clay_' + c] for c in ('base', 'normal')})
    elif family == 'firewood':
        if not textures:
            for channel in ('base', 'normal', 'roughness'):
                textures[channel] = import_texture(directory / ('bark-' + channel + '.png'),
                                                   'T_Bark_' + channel, channel != 'base')
        candidate = firewood.material(part, textures)
    elif family == 'baked':
        for channel in BAKED_MAPS:
            key = part + '-' + channel
            if key not in textures:
                textures[key] = import_texture(directory / (key + '.png'), 'T_Baked_' + part + '_' + channel,
                                               channel != 'base')
                if channel == 'normal':
                    textures[key].set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
                    textures[key].set_editor_property('flip_green_channel', True)
                    unreal.EditorAssetLibrary.save_loaded_asset(textures[key])
        candidate = baked_material({c: textures[part + '-' + c] for c in BAKED_MAPS}, part in TWO_SIDED_BAKED,
                                   part.endswith(GLOW_SUFFIX), SPECULAR_BAKED.get(part), BREATHING_BAKED.get(part))
    elif family == 'cooperage' and part == 'oak':
        candidate = cooperage_finish.dark_oak()
    elif family == 'store' and part in store.SAVED:
        # A store part wearing another family's finish (the cooperage's dark oak and metals, the tableware's
        # glass and cork) is rebuilt from that family's recipe. The audition borrows the saved finish, which
        # already carries (or declares) its own family's weather; weather_intent must start from a dry graph (#4452).
        source_family, source_part = store.SAVED[part][len('M_'):].split('_', 1)
        candidate = {'cooperage': cooperage, 'tableware': tableware}[source_family].material(source_part)
    else:
        candidate = {'tableware': tableware, 'cooperage': cooperage, 'chandelier': chandelier,
                     'store': store, 'bed': bed, 'inn_tableware': inn_tableware,
                     'cellar': cellar, 'lantern': lantern}[family].material(part)
    # weather_intent rewrites the candidate's declaration: a saved asset handed back here would be relabelled
    # in place for another family.
    if not candidate.get_path_name().startswith('/Engine/Transient'):
        raise RuntimeError('Prop recipe returned a saved material for ' + family + '_' + part + ': ' +
                           candidate.get_path_name())
    return unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(
        weather_intent(candidate, family, part), path)


def breathing(mat, period, depth):
    """1 + depth * sin(2 pi (time + phase) / period): the slow swell of breathing coals, its phase seconds taken from the
    placement's position and an instance's own random, so neighbours drift apart."""
    mel = unreal.MaterialEditingLibrary
    position = mel.create_material_expression(mat, unreal.MaterialExpressionObjectPositionWS)
    spread = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
    spread.set_editor_property('constant', unreal.LinearColor(.0137, .0191, 0., 0.))
    dot = mel.create_material_expression(mat, unreal.MaterialExpressionDotProduct)
    mel.connect_material_expressions(position, '', dot, 'A')
    mel.connect_material_expressions(spread, '', dot, 'B')
    instance = mel.create_material_expression(mat, unreal.MaterialExpressionPerInstanceRandom)
    instance_phase = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    instance_phase.set_editor_property('const_b', period)
    mel.connect_material_expressions(instance, '', instance_phase, 'A')
    time = mel.create_material_expression(mat, unreal.MaterialExpressionTime)
    phase = mel.create_material_expression(mat, unreal.MaterialExpressionAdd)
    mel.connect_material_expressions(dot, '', phase, 'A')
    mel.connect_material_expressions(instance_phase, '', phase, 'B')
    moment = mel.create_material_expression(mat, unreal.MaterialExpressionAdd)
    mel.connect_material_expressions(time, '', moment, 'A')
    mel.connect_material_expressions(phase, '', moment, 'B')
    wave = mel.create_material_expression(mat, unreal.MaterialExpressionSine)
    wave.set_editor_property('period', period)
    mel.connect_material_expressions(moment, '', wave, '')
    swing = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    swing.set_editor_property('const_b', depth)
    mel.connect_material_expressions(wave, '', swing, 'A')
    factor = mel.create_material_expression(mat, unreal.MaterialExpressionAdd)
    factor.set_editor_property('const_b', 1.)
    mel.connect_material_expressions(swing, '', factor, 'A')
    return factor


def baked_material(textures, two_sided=False, glow=False, specular=None, breathe=None):
    """A generated model's own maps, drawn as they are: base colour, normal, metallic-roughness; a glowing part's
    base colour also drives its emission (GLOW_SUFFIX), breathing when breathe (period, depth) is given
    (BREATHING_BAKED); specular, when given, replaces the engine's 0.5 (SPECULAR_BAKED)."""
    mel = unreal.MaterialEditingLibrary
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('two_sided', two_sided)
    samplers = {'base': unreal.MaterialSamplerType.SAMPLERTYPE_COLOR,
                'normal': unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
                'mr': unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR}
    nodes = {}
    for channel, sampler in samplers.items():
        node = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        node.set_editor_property('texture', textures[channel])
        node.set_editor_property('sampler_type', sampler)
        nodes[channel] = node
    for node, pin, prop in ((nodes['base'], 'RGB', unreal.MaterialProperty.MP_BASE_COLOR),
                            (nodes['normal'], 'RGB', unreal.MaterialProperty.MP_NORMAL),
                            (nodes['mr'], 'G', unreal.MaterialProperty.MP_ROUGHNESS),
                            (nodes['mr'], 'B', unreal.MaterialProperty.MP_METALLIC)):
        if not mel.connect_material_property(node, pin, prop):
            raise RuntimeError('Could not connect baked ' + pin + ' to ' + str(prop))
    if specular is not None:
        constant = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
        constant.set_editor_property('r', specular)
        if not mel.connect_material_property(constant, '', unreal.MaterialProperty.MP_SPECULAR):
            raise RuntimeError('Could not connect baked specular')
    if glow:
        square = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        mel.connect_material_expressions(nodes['base'], 'RGB', square, 'A')
        mel.connect_material_expressions(nodes['base'], 'RGB', square, 'B')
        strength = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        strength.set_editor_property('parameter_name', 'GlowStrength')
        strength.set_editor_property('default_value', GLOW_STRENGTH)
        emission = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        mel.connect_material_expressions(square, '', emission, 'A')
        mel.connect_material_expressions(strength, '', emission, 'B')
        if breathe:
            breathed = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
            mel.connect_material_expressions(emission, '', breathed, 'A')
            mel.connect_material_expressions(breathing(mat, *breathe), '', breathed, 'B')
            emission = breathed
        if not mel.connect_material_property(emission, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Could not connect baked glow to emissive')
    mel.recompile_material(mat)
    return mat


def save_flame():
    # The saved master has only an engine placeholder; the fixture binds the
    # player's runtime texture. No retail flame pixels enter this package.
    asset = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(
        chandelier.flame_material(), ROOT + 'M_ChandelierFlame')
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Could not save chandelier flame material')
