"""Saved Sho interior and lighting finishes from the public authored payload."""
import json
from pathlib import Path
import unreal
import authored_roof_weather as weather
from gharundim_bazaar_materials import finish,expression
from gharundim_tower_house_materials import detail_gate
from import_cottage_props import promote,save
from material_graph_edit import batch,quiet,mesh_position,surface_node
from material_weather_intent import exempt

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/SmithInterior'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/'
LIGHTING='/Game/Mattekar/Rendition/WorldArt/Sho/Lighting/'


def plate(filename,name):
    task=unreal.AssetImportTask();task.filename=str(SOURCE/'textures'/filename)
    task.destination_path,task.destination_name=ROOT.rstrip('/'),'T_'+name
    task.automated=task.replace_existing=True;task.save=False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture=unreal.load_asset(ROOT+task.destination_name)
    if not texture:raise RuntimeError('Sho interior texture import failed: '+filename)
    texture.set_editor_property('srgb',True);texture.set_editor_property('max_texture_size',2048)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
    return save(texture)


def heat_gate(material):
    node=expression(material,unreal.MaterialExpressionScalarParameter,parameter_name='HeatEnabled',default_value=1.)
    quiet(node,'use_custom_primitive_data',True);quiet(node,'primitive_data_index',0)
    return node


def floor_timber():
    material=unreal.new_object(unreal.Material);edit,prop=unreal.MaterialEditingLibrary,unreal.MaterialProperty
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True);quiet(material,'tangent_space_normal',True)
        vertex=expression(material,unreal.MaterialExpressionVertexColor)
        inputs=dict(UV=expression(material,unreal.MaterialExpressionTextureCoordinate),Vertex=vertex,Traffic=(vertex,'A'))
        for name,suffix in (('Plate','base'),('Relief','normal')):
            texture=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/T_timber_grain_'+suffix)
            if not texture:raise RuntimeError('Missing shared Sho floor timber '+suffix)
            inputs[name]=expression(material,unreal.MaterialExpressionTextureObject,texture=texture)
        inputs['DetailTier']=expression(material,unreal.MaterialExpressionConstant,r=1.)
        outputs=surface_node(material,(SOURCE/'shaders/floor_timber.hlsl').read_text(encoding='ascii'),inputs,
            [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
        for name,channel in (('Base',prop.MP_BASE_COLOR),('Roughness',prop.MP_ROUGHNESS),('Normal',prop.MP_NORMAL),('Occlusion',prop.MP_AMBIENT_OCCLUSION)):
            edit.connect_material_property(outputs[name],'',channel)
        edit.connect_material_property(expression(material,unreal.MaterialExpressionConstant,r=.18),'',prop.MP_SPECULAR)
        weather.compose_exterior(material,{'response':weather.OAK})
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    detail_gate(material)
    return material


def luminous(role):
    material=unreal.new_object(unreal.Material);edit,prop=unreal.MaterialEditingLibrary,unreal.MaterialProperty
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        world=expression(material,unreal.MaterialExpressionWorldPosition)
        vertex=expression(material,unreal.MaterialExpressionVertexColor)
        inputs=dict(Model=mesh_position(material,world),Vertex=vertex,Edge=(vertex,'A'))
        outputs=[('Base',3),('Roughness',1)]
        if role in ('forge_coal','lantern_glass'):
            inputs['Time']=expression(material,unreal.MaterialExpressionTime)
            if role=='lantern_glass':
                inputs.update(UV=expression(material,unreal.MaterialExpressionTextureCoordinate),
                    HeatEnabled=heat_gate(material),Exposure=expression(material,unreal.MaterialExpressionEyeAdaptationInverse))
            outputs.append(('Emissive',3));exempt(material,'emissive')
        else:outputs.append(('Metallic',1))
        shader='coal.hlsl' if role=='forge_coal' else role+'.hlsl'
        nodes=surface_node(material,(SOURCE/'shaders'/shader).read_text(encoding='ascii'),inputs,outputs)
        if role=='forge_coal':
            multiply=expression(material,unreal.MaterialExpressionMultiply)
            edit.connect_material_expressions(nodes['Emissive'],'',multiply,'A')
            edit.connect_material_expressions(heat_gate(material),'',multiply,'B')
            nodes['Emissive']=multiply
        for name,channel in (('Base',prop.MP_BASE_COLOR),('Roughness',prop.MP_ROUGHNESS),('Emissive',prop.MP_EMISSIVE_COLOR),('Metallic',prop.MP_METALLIC)):
            if name in nodes:edit.connect_material_property(nodes[name],'',channel)
        edit.connect_material_property(expression(material,unreal.MaterialExpressionConstant,r=.12 if role=='forge_coal' else .28),'',prop.MP_SPECULAR)
        if role=='lantern_metal':weather.compose_exterior(material,{'response':weather.IRON})
    if compiled.errors:raise RuntimeError(role+': '+str(compiled.errors))
    return material


def build():
    result={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(result.values()):raise RuntimeError('Missing accepted Sho kit material')
    for kind,texture,shader,specular in (('floor',plate('paving.png','paving'),'paving.hlsl',.15),
                                       ('forge',plate('forge-mineral.png','forge_mineral'),'forge_stone.hlsl',.14)):
        for joint,role in enumerate(('flagstone','joint') if kind=='floor' else ('forge_stone','forge_mortar')):
            inputs=dict(Model={'semantic':'Model'},ModelNormal={'semantic':'ModelNormal'},Vertex={'semantic':'Vertex'},
                Joint=float(joint),Fine={'semantic':'HighQualityDepth','metres':1.},Plate={'texture':'plate'})
            inputs['Tone' if kind=='floor' else 'Edge']={'semantic':'Packing'}
            material=finish(SOURCE,'sho_'+role,dict(shader='shaders/'+shader,specular=specular,weather_role='stone',inputs=inputs),{'plate':texture})
            result[role]=promote(material,ROOT+'M_'+role)
    result['floor_timber']=promote(floor_timber(),ROOT+'M_floor_timber')
    for role in ('forge_coal','lantern_metal','lantern_glass'):
        result[role]=promote(luminous(role),(LIGHTING if role.startswith('lantern_') else ROOT)+'M_'+role)
    for role,material in result.items():
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError(role+': '+str(errors))
    return result
