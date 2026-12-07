"""Original matte woven rug material, shared by preview and later saved import."""
from pathlib import Path

import unreal


def build(material, textures, shader, gain=1.0, tint=(.88,.95,1.06), desaturation=.18):
    library = unreal.MaterialEditingLibrary
    library.delete_all_material_expressions(material)
    material.set_editor_property('two_sided',True)
    material.set_editor_property('used_with_instanced_static_meshes',True)
    material.set_editor_property('blend_mode',unreal.BlendMode.BLEND_OPAQUE)
    material.set_editor_property('dithered_lod_transition',True)

    def expression(kind, **properties):
        node = library.create_material_expression(material,kind)
        for key,value in properties.items():
            node.set_editor_property(key,value)
        return node

    uv = expression(unreal.MaterialExpressionTextureCoordinate)
    role = expression(unreal.MaterialExpressionVertexColor)
    samples = {}
    for name,texture in textures.items():
        sampler = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if name=='Albedo' else (
            unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if name=='Normal' else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        samples[name] = expression(unreal.MaterialExpressionTextureSample,texture=texture,sampler_type=sampler)
        library.connect_material_expressions(uv,'',samples[name],'UVs')
    scale = expression(unreal.MaterialExpressionScalarParameter,parameter_name='AlbedoGain',default_value=gain)
    color = expression(unreal.MaterialExpressionMultiply)
    library.connect_material_expressions(samples['Albedo'],'RGB',color,'A')
    library.connect_material_expressions(scale,'',color,'B')
    custom = expression(unreal.MaterialExpressionCustom,code=Path(shader).read_text(),
        output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('UV','Role','Base','TexNormal','Surface','Tint','Desaturation'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name',name)
        inputs.append(entry)
    custom.set_editor_property('inputs',inputs)
    outputs = []
    for name,kind in [('Normal',unreal.CustomMaterialOutputType.CMOT_FLOAT3),('Roughness',unreal.CustomMaterialOutputType.CMOT_FLOAT1)]:
        entry = unreal.CustomOutput()
        entry.set_editor_property('output_name',name)
        entry.set_editor_property('output_type',kind)
        outputs.append(entry)
    custom.set_editor_property('additional_outputs',outputs)
    tint_node = expression(unreal.MaterialExpressionVectorParameter,parameter_name='YarnTint',
        default_value=unreal.LinearColor(*tint,1))
    desaturate = expression(unreal.MaterialExpressionScalarParameter,parameter_name='YarnDesaturation',
        default_value=desaturation)
    for node,pin,name in [(uv,'','UV'),(role,'R','Role'),(color,'','Base'),
            (samples['Normal'],'RGB','TexNormal'),(samples['Roughness'],'R','Surface'),
            (tint_node,'RGB','Tint'),(desaturate,'','Desaturation')]:
        library.connect_material_expressions(node,pin,custom,name)
    library.connect_material_property(custom,'',unreal.MaterialProperty.MP_BASE_COLOR)
    library.connect_material_property(custom,'Normal',unreal.MaterialProperty.MP_NORMAL)
    library.connect_material_property(custom,'Roughness',unreal.MaterialProperty.MP_ROUGHNESS)
    specular = expression(unreal.MaterialExpressionConstant,r=.15)
    library.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
    library.recompile_material(material)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Rug material compile failed: '+str(errors))
    return material
