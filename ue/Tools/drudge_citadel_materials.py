"""Build the reinforced room's two saved materials from the public kit payload.

M_finish is the one surface every lining piece wears: the packed vertex colours pick the
construction (floor, stone, timber, iron, curb, glass, gilt) and carry tone, cavity and
wear. M_shaft is the glowing dusty air under the oculus. The same shader files serve the
art audition (preview_drudge_citadel.py).
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from material_graph_edit import batch, quiet, surface_node, require_no_play_session
from material_weather_intent import exempt, exterior
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/'
# Shader binding -> payload texture. The plates were painted for these roles; see the README.
TEXTURES = {
    'StoneAlbedo': 'stone-albedo.png', 'StoneNormal': 'stone-normal.png', 'StoneRoughness': 'stone-roughness.png',
    'TimberAlbedo': 'timber-r12-albedo.png', 'TimberNormal': 'timber-r12-normal.png', 'TimberResponse': 'timber-r12-response.png',
    'IronAlbedo': 'iron-r10-albedo.png', 'IronNormal': 'iron-r10-normal.png', 'IronResponse': 'iron-r10-response.png',
    'FloorAlbedo': 'floor-r4-albedo.png', 'FloorNormal': 'floor-r4-normal.png', 'FloorRoughness': 'floor-r4-roughness.png',
    'WeatheringNormal': 'weathering-normal.png', 'WeatheringResponse': 'weathering-response.png',
    'ForgedAlbedo': 'iron-r20-albedo.png', 'ForgedNormal': 'iron-r20-normal.png', 'ForgedResponse': 'iron-r20-response.png',
    'FlagAlbedo': 'flag-r27-albedo.png', 'FlagNormal': 'flag-r27-normal.png', 'FlagRoughness': 'flag-r27-roughness.png',
    'RockfaceAlbedo': 'rockface-r29-albedo.png', 'RockfaceNormal': 'rockface-r29-normal.png',
    'RockfaceRoughness': 'rockface-r29-roughness.png',
    'TrimAlbedo': 'floor-albedo.png', 'Violet': 'violet-base.png',
}
WORN_TIMBER_TEXTURES = {
    'TimberAlbedo': 'passage-oak-albedo.png', 'TimberNormal': 'passage-oak-normal.png',
    'TimberResponse': 'passage-oak-response.png', 'WornOak': 'passage-worn-albedo.png',
    'FibrePlate': 'passage-fibres.png',
}
WORN_TIMBER_SHARED = ('ForgedAlbedo', 'ForgedNormal', 'ForgedResponse', 'WeatheringNormal', 'WeatheringResponse')
PASSAGE_TEXTURES = {name.replace('Timber', 'Passage'): filename
                    for name, filename in WORN_TIMBER_TEXTURES.items() if name.startswith('Timber')}
# The audition's shaft, as accepted: radii and height in cm, strength exposure-relative.
SHAFT = dict(top_radius=115.0, floor_radius=270.0, height=545.0, lean=(128.0, -43.0), strength=.098,
             tint=(.62, .40, 1.0), drift=1.0, motes=1.5)


def is_colour(binding):
    return binding.endswith('Albedo') or binding in ('Violet', 'WornOak')


def textures(bindings=TEXTURES):
    """Import the payload maps as saved, streamed textures; returns {binding: texture}."""
    result = {}
    for binding, filename in bindings.items():
        name = 'T_' + Path(filename).stem.replace('-', '_')
        task = unreal.AssetImportTask()
        task.filename = str(SOURCE/'Textures'/filename)
        task.destination_path = ROOT + 'Textures'
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.save = False
        task.factory = unreal.TextureFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT + 'Textures/' + name)
        if not texture:
            raise RuntimeError('Texture import failed: ' + filename)
        texture.set_editor_property('srgb', is_colour(binding))
        if binding.endswith('Roughness'):
            compression = unreal.TextureCompressionSettings.TC_GRAYSCALE
        elif is_colour(binding):
            compression = unreal.TextureCompressionSettings.TC_DEFAULT
        else:
            # Normals and packed responses are read as plain RGB by the shader.
            compression = unreal.TextureCompressionSettings.TC_BC7
        texture.set_editor_property('compression_settings', compression)
        if binding == 'Violet':
            texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
            texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
            texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
            texture.set_editor_property('never_stream', False)
        texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
        texture.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Cannot save texture ' + name)
        result[binding] = texture
    return result


def read_shader(name):
    code = (SOURCE/name).read_text(encoding='ascii')
    include = '#include "passage_oak.hlsl"'
    if include in code:
        code = code.replace(include, (SOURCE/'passage_oak.hlsl').read_text(encoding='ascii'))
    return code


def finish(maps, shader='finish.hlsl', response=None, overlay=None):
    """The lining's surface, promoted to ROOT/M_finish. response composes the gated exterior stage
    instead of the interior exemption (#4596)."""
    material = unreal.new_object(unreal.Material)
    compose_finish(material, maps, shader, overlay)
    if response:
        return exterior(material, response)
    return exempt(material, 'interior')


def compose_finish(material, maps, shader='finish.hlsl', overlay=None, overlay_inputs=None):
    """Build the vertex-selected hall surface in an empty material."""
    require_no_play_session('Save the reinforced room finish')
    editing = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material, 'two_sided', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        vertex = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        rgba = editing.create_material_expression(material, unreal.MaterialExpressionAppendVector)
        if not editing.connect_material_expressions(vertex, '', rgba, 'A') or \
                not editing.connect_material_expressions(vertex, 'A', rgba, 'B'):
            raise RuntimeError('Cannot bind surface wear alpha')
        bindings = {'Blend': rgba, 'UV': editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)}
        # The mesh's own space: small numbers, so the stone projected along the axes stays crisp.
        place = editing.create_material_expression(material, unreal.MaterialExpressionTransformPosition)
        quiet(place, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        quiet(place, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
        if not editing.connect_material_expressions(
                editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition), '', place, ''):
            raise RuntimeError('Cannot bind surface position')
        bindings['Place'] = place
        for name, texture in maps.items():
            node = editing.create_material_expression(material, unreal.MaterialExpressionTextureObject)
            node.set_editor_property('texture', texture)
            bindings[name] = node
        outputs = (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Metallic', 1), ('AO', 1), ('Specular', 1), ('Emissive', 3))
        code = read_shader(shader)
        if overlay:
            for layer in overlay if isinstance(overlay, tuple) else (overlay,):
                code += '\n' + read_shader(layer)
            bindings.update(overlay_inputs or {})
        nodes = surface_node(material, code, bindings, outputs)
        properties = ('MP_BASE_COLOR', 'MP_NORMAL', 'MP_ROUGHNESS', 'MP_METALLIC', 'MP_AMBIENT_OCCLUSION',
                      'MP_SPECULAR', 'MP_EMISSIVE_COLOR')
        for (name, _), prop in zip(outputs, properties):
            if not editing.connect_material_property(nodes[name], '', getattr(unreal.MaterialProperty, prop)):
                raise RuntimeError('Cannot bind ' + name)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))


def shaft():
    """Glowing air, not light: a tapered leaning column drawn on a sphere's inside faces without a
    depth test. Each pixel gathers the haze along its view ray and stops at the scene."""
    require_no_play_session('Save the oculus shaft material')
    editing = unreal.MaterialEditingLibrary
    material = unreal.new_object(unreal.Material)

    def node(kind, **values):
        expression = editing.create_material_expression(material, kind)
        for key, value in values.items():
            quiet(expression, key, value)
        return expression

    with batch(material) as compiled:
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'two_sided', True)
        quiet(material, 'disable_depth_test', True)
        quiet(material, 'used_with_instanced_static_meshes', True)
        origin = node(unreal.MaterialExpressionTransformPosition,
                      transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL,
                      transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        editing.connect_material_expressions(node(unreal.MaterialExpressionConstant3Vector), '', origin, '')
        drift = node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(node(unreal.MaterialExpressionTime), '', drift, 'A')
        editing.connect_material_expressions(node(unreal.MaterialExpressionConstant, r=SHAFT['drift']), '', drift, 'B')
        nodes = surface_node(material, (SOURCE/'shaft.hlsl').read_text(encoding='ascii'), dict(
            FaceSign=node(unreal.MaterialExpressionTwoSidedSign),
            Tint=node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(*SHAFT['tint'], 1.0)),
            Strength=node(unreal.MaterialExpressionConstant, r=SHAFT['strength']),
            Shape=node(unreal.MaterialExpressionConstant3Vector,
                       constant=unreal.LinearColor(SHAFT['top_radius'], SHAFT['floor_radius'], SHAFT['height'], 1.0)),
            Camera=node(unreal.MaterialExpressionCameraPositionWS),
            Pixel=node(unreal.MaterialExpressionWorldPosition),
            Center=origin,
            Lean=node(unreal.MaterialExpressionConstant3Vector,
                      constant=unreal.LinearColor(SHAFT['lean'][0], SHAFT['lean'][1], SHAFT['motes'], 1.0)),
            SceneDepth=node(unreal.MaterialExpressionSceneDepth),
            Drift=drift), (('Glow', 3),))
        nodes['Glow'].set_editor_property('include_file_paths', ['/Plugin/AcBridge/Private/AcGlow.ush'])
        exposed = node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(nodes['Glow'], '', exposed, 'A')
        editing.connect_material_expressions(node(unreal.MaterialExpressionEyeAdaptationInverse), '', exposed, 'B')
        if not editing.connect_material_property(exposed, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Cannot bind shaft glow')
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return exempt(material, 'interior')


def build():
    """Save both materials; returns (finish, shaft)."""
    maps = textures()
    # The lining is also worn by placements open to the sky (#4596).
    hall_maps = dict(maps, **textures(PASSAGE_TEXTURES))
    saved = save_material(finish(hall_maps, response=weather.STONE), ROOT + 'M_finish')
    save_stair_finish(hall_maps)
    save_material(finish(maps, 'pit_shaft.hlsl'), ROOT + 'M_pit_shaft')
    save_slab_finish(maps)
    save_timber_finish(maps)
    return saved, save_material(shaft(), ROOT + 'M_shaft', two_sided=True)


def save_stair_finish(maps):
    return save_material(finish(maps, response=weather.OAK, overlay='stair_finish.hlsl'),
                         ROOT + 'M_braced_timber_stairs')


def save_timber_finish(maps):
    timber = {key: maps[key] for key in WORN_TIMBER_SHARED}
    wood_maps = textures(WORN_TIMBER_TEXTURES)
    timber.update({name.replace('Timber', 'Passage'): texture for name, texture in wood_maps.items()})
    return save_material(finish(timber, 'worn_timber.hlsl', response=weather.OAK), ROOT + 'M_worn_timber')


def save_slab_finish(maps):
    stone = {name: maps[name] for name in ('StoneAlbedo', 'StoneNormal', 'StoneRoughness',
                                            'WeatheringNormal', 'WeatheringResponse')}
    return save_material(finish(stone, 'ceiling_slabs.hlsl'), ROOT + 'M_ceiling_slabs')
