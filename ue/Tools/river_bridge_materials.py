"""Saved bridge finishes: shared stone variants, fixed roles, sheltered soffit."""
from pathlib import Path
import unreal

from import_cottage_props import promote, require, save
from preview_holtburg_tavern_patch import material as surface_material
import fortification_weather

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/RiverBridge'
ROOT='/Game/Mattekar/Rendition/WorldArt/RiverBridge/'
OWNERS=(('01000D72',720.,1200.),('01000D6F',1040.,3600.),
        ('01000D70',1040.,6000.),('01000D71',720.,8400.))


def parent(role,sheltered):
    textures={'stone':{'base':require('/Game/Mattekar/Rendition/WorldArt/SharedFortifications/T_CleftStone')},
              'floor':{'base':require('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_base')}}
    shader=(SOURCE/'bridge-surface.hlsl').read_text(encoding='ascii')
    # The shared builder compiles once before bridge-specific pins exist.
    initial=shader
    for name,value in (('BridgeAlong','1200.'),('BridgeDatum','720.'),('BridgeArchLift','0.'),
                       ('BridgeTint','float3(.80,.82,.76)'),('MeshNormal','cross(ddy(P),ddx(P))')):
        initial=initial.replace(name,value)
    mat=surface_material(textures,SOURCE/'bridge-surface.hlsl',role,model_space=True,shader_code=initial)
    # Every section is a closed solid; avoid rendering the reverse faces.
    mat.set_editor_property('two_sided',False)
    editing=unreal.MaterialEditingLibrary
    normal=editing.create_material_expression(mat,unreal.MaterialExpressionVertexNormalWS)
    bindings={'MeshNormal':(normal,'')}
    for pin,name,value in (('BridgeDatum','BridgeDatumCm',720.),('BridgeAlong','BridgeAlongCm',1200.),
                           ('BridgeArchLift','BridgeArchLift',0.)):
        node=editing.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
        node.set_editor_property('parameter_name',name);node.set_editor_property('default_value',value)
        bindings[pin]=(node,'')
    tint=editing.create_material_expression(mat,unreal.MaterialExpressionVectorParameter)
    tint.set_editor_property('parameter_name','BridgeTint')
    tint.set_editor_property('default_value',unreal.LinearColor(.80,.82,.76,1.))
    bindings['BridgeTint']=(tint,'RGB')
    for node in editing.get_material_expressions(mat):
        if not isinstance(node,unreal.MaterialExpressionCustom):continue
        for name,(source,output) in bindings.items():
            pin=unreal.CustomInput();pin.set_editor_property('input_name',name)
            node.set_editor_property('inputs',[*node.get_editor_property('inputs'),pin])
            if not editing.connect_material_expressions(source,output,node,name):
                raise RuntimeError('Bridge material input: '+name)
        channel=node.get_editor_property('code').rsplit('\n',1)[-1]
        node.set_editor_property('code',shader+'\n'+channel)
    specular=editing.create_material_expression(mat,unreal.MaterialExpressionConstant)
    specular.set_editor_property('r',.10)
    editing.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
    if not sheltered:
        fortification_weather.compose(mat,SOURCE)
        for node in editing.get_material_expressions(mat):
            if isinstance(node,unreal.MaterialExpressionCustom):
                node.set_editor_property('code',node.get_editor_property('code').replace('floor(UV.x+.0001)',str(float(role))))
    editing.recompile_material(mat)
    return mat


def build():
    parents={key:promote(parent(role,sheltered),ROOT+'M_'+key)
             for key,role,sheltered in (('stone',0,False),('mortar',4,False),('sheltered',0,True))}
    editing=unreal.MaterialEditingLibrary
    result={}
    for owner,datum,along in OWNERS:
        result[owner]={}
        for key,base,dressed,lift in (('fort_4','mortar',False,0.),('fort_0','stone',False,0.),
                                      ('dressed_0','stone',True,0.),('arch_0','stone',True,.60),
                                      ('sheltered_0','sheltered',False,0.)):
            name='MI_'+owner+'_'+key
            instance=unreal.load_asset(ROOT+name) if unreal.EditorAssetLibrary.does_asset_exist(ROOT+name) else None
            if not instance:
                instance=unreal.AssetToolsHelpers.get_asset_tools().create_asset(name,ROOT.rstrip('/'),
                    unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew())
            if not instance:raise RuntimeError('Bridge instance creation: '+name)
            editing.set_material_instance_parent(instance,parents[base])
            for parameter,value in (('BridgeDatumCm',datum),('BridgeAlongCm',along),('BridgeArchLift',lift)):
                editing.set_material_instance_scalar_parameter_value(instance,parameter,value)
            tint=(.98,.90,.73,1.) if dressed else (.80,.82,.76,1.)
            editing.set_material_instance_vector_parameter_value(instance,'BridgeTint',unreal.LinearColor(*tint))
            save(instance);result[owner][key]=instance
    return result,parents
