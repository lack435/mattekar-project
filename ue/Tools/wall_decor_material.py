"""Shared saved/preview material construction for authored wall decorations."""
from pathlib import Path
import runpy
import unreal

def material(texture=None,role='artwork',tint=None):
    if role=='flame':
        return runpy.run_path(str(Path(__file__).with_name('wall_decor_flame.py')))['material']()
    m=unreal.new_object(unreal.Material)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    if texture:
        tex=mel.create_material_expression(m,unreal.MaterialExpressionTextureSample)
        tex.set_editor_property('texture',texture)
        mel.connect_material_property(tex,'RGB',unreal.MaterialProperty.MP_BASE_COLOR)
    else:
        node=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
        node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        uv=mel.create_material_expression(m,unreal.MaterialExpressionTextureCoordinate)
        inp=unreal.CustomInput();inp.set_editor_property('input_name','UV')
        node.set_editor_property('inputs',[inp])
        mel.connect_material_expressions(uv,'',node,'UV')
        surface=runpy.run_path(str(Path(__file__).with_name('wall_decor_surface.py')))
        code=surface['color'](role,tint)
        node.set_editor_property('code',code)
        bump=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
        bump.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        bump.set_editor_property('inputs',[inp])
        bump.set_editor_property('code',surface['normal'](role))
        mel.connect_material_expressions(uv,'',bump,'UV')
        mel.connect_material_property(bump,'',unreal.MaterialProperty.MP_NORMAL)
        mel.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    # No interior cell fill: authored surfaces take their light from the room's lighting
    # pass (#2900), so only the flame roles emit.
    if role.startswith('flame'):
        m.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        timer=mel.create_material_expression(m,unreal.MaterialExpressionTime)
        flicker=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
        flicker.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inp=unreal.CustomInput();inp.set_editor_property('input_name','T')
        flicker.set_editor_property('inputs',[inp])
        flicker.set_editor_property('code',('return float3(%s,%s,%s)*(32+4*sin(T*17)+2*sin(T*31));'%tuple(tint[:3])))
        mel.connect_material_expressions(timer,'',flicker,'T')
        mel.connect_material_property(flicker,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for value,prop in [(.9 if texture else .32 if role=='bottle' else .74 if role in ('wood','clay','cream_clay','twine','herb') else .5,unreal.MaterialProperty.MP_ROUGHNESS),
                       (.7 if role=='iron' else 0,unreal.MaterialProperty.MP_METALLIC),
                       (.2,unreal.MaterialProperty.MP_SPECULAR)]:
        node=mel.create_material_expression(m,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value)
        mel.connect_material_property(node,'',prop)
    mel.recompile_material(m)
    return m

