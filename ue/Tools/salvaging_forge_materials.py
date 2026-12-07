"""Original oxidized crucible and flowing molten-charge material recipes."""
import unreal
from material_graph_edit import surface_node


def material(role,source):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    shader=(source/(role+'.hlsl')).read_text(encoding='ascii')
    inputs={'UV':uv}
    if role=='charge':
        mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
        mat.set_editor_property('opacity_mask_clip_value',.08)
        inputs['Time']=mel.create_material_expression(mat,unreal.MaterialExpressionTime)
        enabled=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
        enabled.set_editor_property('parameter_name','HeatEnabled')
        enabled.set_editor_property('default_value',1)
        inputs['Enabled']=enabled
    properties=[('Colour',3,unreal.MaterialProperty.MP_BASE_COLOR),
                ('Normal',3,unreal.MaterialProperty.MP_NORMAL),
                ('Roughness',1,unreal.MaterialProperty.MP_ROUGHNESS)]
    if role=='charge':
        properties+=[('Glow',3,unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                     ('Opacity',1,unreal.MaterialProperty.MP_OPACITY_MASK),
                     ('Offset',3,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)]
    surface=surface_node(mat,shader,inputs,[(value,width) for value,width,_ in properties])
    for value,_,prop in properties:
        mel.connect_material_property(surface[value],'',prop)
    for value,prop in ((.08,unreal.MaterialProperty.MP_METALLIC),(.07,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat
