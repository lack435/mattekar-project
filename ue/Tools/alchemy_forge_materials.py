"""Saved original alchemy vat and gently moving green brew finishes."""
import unreal
from material_graph_edit import surface_node
from salvaging_forge_materials import material as crucible_material


def material(role,source):
    if role=='crucible':return crucible_material(role,source)
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    clock=mel.create_material_expression(mat,unreal.MaterialExpressionTime)
    enabled=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
    enabled.set_editor_property('parameter_name','HeatEnabled')
    enabled.set_editor_property('default_value',1)
    shader=(source/'liquid.hlsl').read_text(encoding='ascii')
    inputs={'UV':uv,'Time':clock,'Enabled':enabled}
    surface=surface_node(mat,shader,inputs,(('Colour',3),('Normal',3),('Roughness',1),('Glow',3)))
    for value,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                       ('Normal',unreal.MaterialProperty.MP_NORMAL),
                       ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                       ('Glow',unreal.MaterialProperty.MP_EMISSIVE_COLOR)):
        mel.connect_material_property(surface[value],'',prop)
    for value,prop in ((0,unreal.MaterialProperty.MP_METALLIC),(.1,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat
