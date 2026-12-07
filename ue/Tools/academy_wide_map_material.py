"""Authored gold frame with an independently bound map texture."""
from pathlib import Path

import unreal


def build(material, shader, tint, artwork=None):
    library = unreal.MaterialEditingLibrary
    library.delete_all_material_expressions(material)
    material.set_editor_property('two_sided',True)
    material.set_editor_property('used_with_instanced_static_meshes',True)
    material.set_editor_property('blend_mode',unreal.BlendMode.BLEND_OPAQUE)
    material.set_editor_property('dithered_lod_transition',True)

    def expression(kind,**properties):
        node = library.create_material_expression(material,kind)
        for key,value in properties.items():
            node.set_editor_property(key,value)
        return node

    uv = expression(unreal.MaterialExpressionTextureCoordinate)
    role = expression(unreal.MaterialExpressionVertexColor)
    artwork = expression(unreal.MaterialExpressionTextureSampleParameter2D,parameter_name='MapArtwork',
        texture=artwork or unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture'),
        sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    flip = expression(unreal.MaterialExpressionScalarParameter,parameter_name='MapVFlip',default_value=0)
    map_uv = expression(unreal.MaterialExpressionCustom,code='return float2(UV.x,lerp(UV.y,1.0-UV.y,VFlip));',
        output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    uv_inputs = []
    for name in ('UV','VFlip'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name',name)
        uv_inputs.append(entry)
    map_uv.set_editor_property('inputs',uv_inputs)
    assert library.connect_material_expressions(uv,'',map_uv,'UV')
    assert library.connect_material_expressions(flip,'',map_uv,'VFlip')
    assert library.connect_material_expressions(map_uv,'',artwork,'UVs')
    gold = expression(unreal.MaterialExpressionVectorParameter,parameter_name='GoldTint',
        default_value=unreal.LinearColor(*tint,1))
    custom = expression(unreal.MaterialExpressionCustom,code=Path(shader).read_text(),
        output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('UV','Role','MapColor','Tint'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name',name)
        inputs.append(entry)
    custom.set_editor_property('inputs',inputs)
    outputs = []
    for name,kind in [('Normal',unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ('Roughness',unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ('Metallic',unreal.CustomMaterialOutputType.CMOT_FLOAT1)]:
        entry = unreal.CustomOutput()
        entry.set_editor_property('output_name',name)
        entry.set_editor_property('output_type',kind)
        outputs.append(entry)
    custom.set_editor_property('additional_outputs',outputs)
    for node,pin,name in ((uv,'','UV'),(role,'','Role'),(artwork,'RGB','MapColor'),(gold,'RGB','Tint')):
        assert library.connect_material_expressions(node,pin,custom,name),name
    for pin,property_name in (('',unreal.MaterialProperty.MP_BASE_COLOR),
            ('Normal',unreal.MaterialProperty.MP_NORMAL),('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
            ('Metallic',unreal.MaterialProperty.MP_METALLIC)):
        library.connect_material_property(custom,pin,property_name)
    specular = expression(unreal.MaterialExpressionMultiply)
    amount = expression(unreal.MaterialExpressionConstant,r=.5)
    assert library.connect_material_expressions(role,'R',specular,'A')
    assert library.connect_material_expressions(amount,'',specular,'B')
    assert library.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
    library.recompile_material(material)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Frame material compile failed: '+str(errors))
    return material
