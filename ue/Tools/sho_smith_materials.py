"""Reconstruct saved Sho finishes from the public payload and shared authored maps."""
import json
from pathlib import Path

import unreal
import authored_roof_weather as weather
from gharundim_bazaar_materials import finish
from gharundim_terrace_materials import door_dissolve
from gharundim_tower_house_materials import detail_gate
from import_cottage_props import promote, save
from material_graph_edit import batch, quiet, surface_node
from winter_cap_graph import compose_winter_cap

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Sho/Smith'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Sho/Smith/'
WINTER_CAPS = {'roof': 'shingle_and_walls', 'eaves': 'shingle_and_walls'}


def stone_texture():
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / 'textures/stone-grain-base.png')
    task.destination_path, task.destination_name = ROOT.rstrip('/'), 'T_stone_grain_base'
    task.automated = task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + task.destination_name)
    if not texture:
        raise RuntimeError('Sho stone plate import failed')
    texture.set_editor_property('srgb', True)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('max_texture_size', 2048)
    texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
    return save(texture)


def response(role):
    if role == 'roof':
        return dict(weather.STONE, SurfaceWetRoughnessTarget=.57, SurfaceWetSpecularTarget=.32)
    if role == 'eaves':
        return dict(weather.OAK, SurfaceWetRoughnessTarget=.64, SurfaceWetSpecularTarget=.29)
    if 'timber' in role:
        return dict(weather.OAK, SurfaceWetRoughnessTarget=.65, SurfaceWetSpecularTarget=.32)
    return weather.PLASTER


def tangent_finish(role, row, textures):
    material = unreal.new_object(unreal.Material)
    editing, prop = unreal.MaterialEditingLibrary, unreal.MaterialProperty
    with batch(material) as compiled:
        quiet(material, 'used_with_instanced_static_meshes', True)
        quiet(material, 'tangent_space_normal', True)
        vertex = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        bindings = dict(UV=editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate),
                        Vertex=vertex)
        if 'Role' in row['inputs']:
            bindings['Role'] = (vertex, 'A')
        for name in ('Plate', 'Relief'):
            node = editing.create_material_expression(material, unreal.MaterialExpressionTextureObject)
            quiet(node, 'texture', textures[row['inputs'][name]['texture']])
            bindings[name] = node
        bindings['DetailTier'] = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(bindings['DetailTier'], 'r', 1.)
        outputs = surface_node(material, (SOURCE / 'shaders' / row['shader']).read_text(encoding='ascii'),
            bindings, [('Base', 3), ('Roughness', 1), ('Normal', 3), ('Occlusion', 1)])
        for name, channel in (('Base', prop.MP_BASE_COLOR), ('Roughness', prop.MP_ROUGHNESS),
                              ('Normal', prop.MP_NORMAL), ('Occlusion', prop.MP_AMBIENT_OCCLUSION)):
            editing.connect_material_property(outputs[name], '', channel)
        for channel, value in ((prop.MP_SPECULAR, row['specular']), (prop.MP_METALLIC, 0.)):
            node = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
            quiet(node, 'r', value)
            editing.connect_material_property(node, '', channel)
        weather.compose_exterior(material, {'response': response(role)})
    if compiled.errors:
        raise RuntimeError(role + ': ' + str(compiled.errors))
    return material


def roof_response(material):
    editing, prop = unreal.MaterialEditingLibrary, unreal.MaterialProperty
    with batch(material) as compiled:
        targets = {'SurfaceWetRoughnessTarget': .57, 'SurfaceWetSpecularTarget': .32}
        for node in editing.get_material_expressions(material):
            if isinstance(node, unreal.MaterialExpressionScalarParameter):
                name = str(node.get_editor_property('parameter_name'))
                if name in targets:
                    quiet(node, 'default_value', targets[name])
        vertex = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        for channel, value in ((prop.MP_ROUGHNESS, .87), (prop.MP_SPECULAR, .16)):
            wet = editing.get_material_property_input_node(material, channel)
            clay = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
            quiet(clay, 'r', value)
            mix = editing.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate)
            editing.connect_material_expressions(wet, '', mix, 'A')
            editing.connect_material_expressions(clay, '', mix, 'B')
            editing.connect_material_expressions(vertex, 'A', mix, 'Alpha')
            editing.connect_material_property(mix, '', channel)
    if compiled.errors:
        raise RuntimeError('Sho exposed clay weather: ' + str(compiled.errors))


def build():
    textures = {name: unreal.load_asset(path) for name, path in
                json.loads((SOURCE / 'textures.json').read_text(encoding='ascii')).items()}
    if not all(textures.values()):
        raise RuntimeError('Missing shared original Sho finish map')
    textures['stone_grain_base'] = stone_texture()
    result = {}
    for role, row in json.loads((SOURCE / 'finishes.json').read_text(encoding='ascii')).items():
        if row.get('tangent'):
            material = tangent_finish(role, row, textures)
        else:
            recipe = dict(row)
            if 'shader' in recipe:
                recipe['shader'] = 'shaders/' + recipe['shader']
            recipe['weather_role'] = row.get('weather', 'stone')
            material = finish(SOURCE, 'sho_smith_' + role, recipe, textures)
        if role == 'roof':
            roof_response(material)
        if not row.get('hidden'):
            detail_gate(material)
        if row.get('dissolve'):
            door_dissolve(material)
        if role in WINTER_CAPS:
            compose_winter_cap(material, WINTER_CAPS[role])
        result[role] = promote(material, ROOT + 'M_' + role)
    return result
