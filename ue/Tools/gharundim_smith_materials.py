"""Saved smith finishes built only from the public authored payload."""
import json
from pathlib import Path

import unreal

import authored_roof_weather as weather
from gharundim_bazaar_materials import expression, finish
from import_cottage_props import promote, save
from material_graph_edit import batch, mesh_position, surface_node

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Smith'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/'
MODEL = {'Model': {'semantic': 'Model'}, 'ModelNormal': {'semantic': 'ModelNormal'},
         'Vertex': {'semantic': 'Vertex'}, 'Packing': {'semantic': 'Packing'}}
# The smithy's masonry and furnace stand open to the sky in placed Setups too, so they compose the
# gated exterior stage, which stays dry under a roof (#4596); the glowing coal takes no weather.
EXTERIOR = {'workshop_stone': weather.STONE, 'foundation_stone': weather.STONE,
            'foundation_mortar': weather.PLASTER, 'furnace_masonry': weather.STONE,
            'furnace_packing': weather.STONE, 'furnace_flue': weather.STONE}
DRY = {'furnace_coal': 'emissive'}


def physical(role, shader, inputs, textures, specular=.18):
    row = {'shader': shader, 'specular': specular, 'inputs': dict(MODEL, **inputs)}
    if role in EXTERIOR:
        row['weather_response'] = EXTERIOR[role]
    else:
        row['weather_exemption'] = DRY.get(role, 'interior')
    material = finish(SOURCE, 'smith_' + role, row, textures)
    return promote(material, ROOT + 'M_' + role)


def build():
    from import_assets_materials import import_texture
    materials = {role: unreal.load_asset(path) for role, path in
        json.loads((SOURCE / 'reuse.json').read_text(encoding='ascii')).items()}
    textures = {name: unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/T_' + name)
                for name in ('rough_stone_base', 'rough_stone_normal')}
    if not all(materials.values()) or not all(textures.values()):
        raise RuntimeError('Missing shared Gharundim finishes')
    stone = {'Plate': {'texture': 'rough_stone_base'}, 'Relief': {'texture': 'rough_stone_normal'}}
    materials['workshop_stone'] = physical('workshop_stone', 'workshop_masonry.hlsl',
        dict(stone, Scale=.65, Strength=.396, Mortar=0.), textures, .25)
    for role, joint in (('foundation_stone', 0.), ('foundation_mortar', 1.)):
        materials[role] = physical(role, 'foundation_masonry.hlsl', dict(stone, Joint=joint), textures)
    for channel in ('base', 'normal', 'orm'):
        compression = {'base': unreal.TextureCompressionSettings.TC_DEFAULT,
            'normal': unreal.TextureCompressionSettings.TC_NORMALMAP,
            'orm': unreal.TextureCompressionSettings.TC_MASKS}[channel]
        path = import_texture(unreal.AssetToolsHelpers.get_asset_tools(),
            str(SOURCE / ('paving-stone_' + channel + '.png')), ROOT + 'Textures',
            channel == 'base', compression, save=False, strict=True)
        texture = unreal.load_asset(path)
        # Model-space projection has no usable streamer UV density. The shared
        # three-map set stays resident; mip selection and compression stay enabled.
        texture.set_editor_property('never_stream', True)
        texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
        texture.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
        textures['paving_' + channel] = save(texture)
    paving = {'Plate': {'texture': 'paving_base'}, 'Relief': {'texture': 'paving_normal'},
              'Response': {'texture': 'paving_orm'}}
    for role, joint in (('paving_stone', 0.), ('paving_grout', 1.)):
        materials[role] = physical(role, 'paving_stone.hlsl', dict(paving, Joint=joint), textures, .22)
    for role, value in (('masonry', 0.), ('packing', 1.), ('coal', 2.), ('flue', 3.)):
        name = 'furnace_' + role
        material = physical(name, 'furnace.hlsl', dict(stone, Role=value), textures, .07 if role == 'flue' else .18)
        if role == 'coal':
            with batch(material) as compiled:
                world = expression(material, unreal.MaterialExpressionWorldPosition)
                model = mesh_position(material, world)
                vertex = expression(material, unreal.MaterialExpressionVertexColor)
                clock = expression(material, unreal.MaterialExpressionTime)
                enabled = expression(material, unreal.MaterialExpressionScalarParameter,
                    parameter_name='HeatEnabled', default_value=0.)
                output = surface_node(material, (SOURCE / 'coal_heat.hlsl').read_text(encoding='ascii'),
                    {'Model': model, 'Heat': (vertex, 'A'), 'Time': clock, 'Enabled': enabled}, [('Glow', 3)])
                unreal.MaterialEditingLibrary.connect_material_property(output['Glow'], '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            if compiled.errors: raise RuntimeError(str(compiled.errors))
            save(material)
        materials[name] = material
    materials.update(build_steps())
    return materials


def build_steps():
    shared = '/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/'
    textures = {name: unreal.load_asset(shared+'T_bench_wood_'+name)
        for name in ('base', 'relief', 'roughness')}
    if not all(textures.values()):
        raise RuntimeError('Missing shared step timber textures')
    materials = {}
    axes = {'tread': [0,1,0], 'stringer': [1,0,.8], 'rail': [1,0,0],
            'post': [0,0,1], 'peg': [0,1,0]}
    for role, axis in axes.items():
        key = 'smith_step_'+role
        material = finish(SOURCE, key, {'shader': 'step_timber.hlsl', 'specular': .25,
            'weather_response': weather.OAK, 'inputs': {
                'Model': {'semantic': 'Model'}, 'ModelNormal': {'semantic': 'ModelNormal'},
                'Vertex': {'semantic': 'Vertex'}, 'Phase': {'semantic': 'Packing'},
                'Plate': {'texture': 'base'}, 'Relief': {'texture': 'relief'},
                'Rough': {'texture': 'roughness'}, 'Axis': axis,
                'Tint': [.78,.62,.41] if role != 'peg' else [.55,.43,.28]}}, textures)
        materials[key] = promote(material, ROOT+'M_'+key)
    return materials


def refinement_materials():
    materials = {role: unreal.load_asset(path) for role, path in
        json.loads((SOURCE/'reuse.json').read_text(encoding='ascii')).items()}
    for role in ('foundation_stone', 'foundation_mortar', 'paving_stone', 'paving_grout'):
        materials[role] = unreal.load_asset(ROOT+'M_'+role)
    if not all(materials.values()):
        raise RuntimeError('Missing saved smith baseline materials')
    materials.update(build_steps())
    return materials
