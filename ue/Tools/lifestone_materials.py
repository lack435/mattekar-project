"""Shared material graphs for the promoted Life Stone and local auditions."""
import unreal


def make_material(root, role, textures):
    textures = {k:v for k,v in textures.items() if role == "support" and k in ("SupportMap", "SupportNormal", "SupportMetallic")}
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    expr=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    if role=='energy':
        mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_ADDITIVE)
        mat.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        mat.set_editor_property('two_sided',True)
        opacity=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        opacity.set_editor_property('r',.8)
        mel.connect_material_property(opacity,'',unreal.MaterialProperty.MP_OPACITY)
    if role in ('crystal','crystal-far','support','energy'):
        code=(root/(role+'.hlsl')).read_text(encoding='ascii')
    else:
        raise ValueError('Unknown Life Stone material role: '+role)
    # Gate emission in the graph so all finish variants honor Effects.
    expr.set_editor_property('code',code)
    expr.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={'Position':unreal.MaterialExpressionPreSkinnedPosition,
              'WorldPosition':unreal.MaterialExpressionWorldPosition,
              'Normal':unreal.MaterialExpressionVertexNormalWS,
              'LocalNormal':unreal.MaterialExpressionVertexNormalWS,
              'View':unreal.MaterialExpressionCameraVectorWS,
              'LocalView':unreal.MaterialExpressionCameraVectorWS,
              'UV':unreal.MaterialExpressionTextureCoordinate,
              'Time':unreal.MaterialExpressionTime,
              'Color':unreal.MaterialExpressionVertexColor}
    inputs=[]
    for name in (*bindings,*textures,'VioletSurge','HeartPhase','EffectsEnabled'):
        item=unreal.CustomInput()
        item.set_editor_property('input_name',name)
        inputs.append(item)
    expr.set_editor_property('inputs',inputs)
    for name in ('VioletSurge','HeartPhase','EffectsEnabled'):
        parameter=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
        parameter.set_editor_property('parameter_name',name)
        parameter.set_editor_property('default_value',1.0 if name == 'EffectsEnabled' else 0.0)
        mel.connect_material_expressions(parameter,'',expr,name)
    outputs=[]
    for name,size in [('Emission',3),('SurfaceNormal',3),('Roughness',1),('Metalness',1),('Specular',1)]:
        item=unreal.CustomOutput()
        item.set_editor_property('output_name',name)
        item.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3
                                 if size==3 else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(item)
    expr.set_editor_property('additional_outputs',outputs)
    # The close shader converges to the exact distant finish before the runtime
    # swaps materials. Both sides of the hysteresis band therefore look alike.
    expressions=[expr]
    detail=None
    if role=='crystal':
        far=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
        far.set_editor_property('code',(root/'crystal-far.hlsl').read_text(encoding='ascii'))
        far.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        far.set_editor_property('inputs',inputs)
        far.set_editor_property('additional_outputs',outputs)
        expressions.append(far)
        for name in ('VioletSurge','HeartPhase','EffectsEnabled'):
            parameter=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
            parameter.set_editor_property('parameter_name',name)
            parameter.set_editor_property('default_value',1.0 if name == 'EffectsEnabled' else 0.0)
            mel.connect_material_expressions(parameter,'',far,name)
        detail=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
        detail.set_editor_property('parameter_name','InteriorDetail')
        detail.set_editor_property('default_value',1.0)
    time_node=None
    for name,kind in bindings.items():
        node=mel.create_material_expression(mat,kind)
        if name in ('Position','Normal'):
            interp=mel.create_material_expression(mat,unreal.MaterialExpressionVertexInterpolator)
            mel.connect_material_expressions(node,'',interp,'')
            node=interp
        elif name in ('LocalView','LocalNormal'):
            transform=mel.create_material_expression(mat,unreal.MaterialExpressionTransform)
            transform.set_editor_property('transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
            transform.set_editor_property('transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
            mel.connect_material_expressions(node,'',transform,'')
            node=transform
            if name=='LocalNormal':
                interp=mel.create_material_expression(mat,unreal.MaterialExpressionVertexInterpolator)
                mel.connect_material_expressions(node,'',interp,'')
                node=interp
        elif name=='Time':
            time_node=node
        for expression in expressions:
            mel.connect_material_expressions(node,'',expression,name)
    for name,image in textures.items():
        tex=mel.create_material_expression(mat,unreal.MaterialExpressionTextureObjectParameter)
        tex.set_editor_property('parameter_name',name)
        tex.set_editor_property('texture',image)
        mel.connect_material_expressions(tex,'',expr,name)
    for pin,prop in [('',unreal.MaterialProperty.MP_BASE_COLOR),
                     ('Emission',unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                     ('Metalness',unreal.MaterialProperty.MP_METALLIC),
                     ('Specular',unreal.MaterialProperty.MP_SPECULAR),
                     ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                     ('SurfaceNormal',unreal.MaterialProperty.MP_NORMAL)]:
        source=expr
        output=pin
        if detail:
            source=mel.create_material_expression(mat,unreal.MaterialExpressionLinearInterpolate)
            mel.connect_material_expressions(far,pin,source,'A')
            mel.connect_material_expressions(expr,pin,source,'B')
            mel.connect_material_expressions(detail,'',source,'Alpha')
            output=''
        if pin == 'Emission':
            enabled=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
            enabled.set_editor_property('parameter_name','EffectsEnabled')
            enabled.set_editor_property('default_value',1.0)
            multiply=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
            mel.connect_material_expressions(source,output,multiply,'A')
            mel.connect_material_expressions(enabled,'',multiply,'B')
            mel.connect_material_property(multiply,'',prop)
        else:
            mel.connect_material_property(source,output,prop)
    if role=='energy':
        ripple=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
        motion_file=root/'energy-motion.hlsl'
        ripple.set_editor_property('code',motion_file.read_text(encoding='ascii') if motion_file.exists() else
            'float envelope=sin(saturate(Color.r)*3.141593); '
            'float wave=sin(Time*2.1+Position.z*.09+Color.b*6.283185); '
            'float second=sin(Time*3.7+Color.r*24+Color.b*6.283185); '
            'return (normalize(float3(-Position.y,Position.x,.01))*(wave*3+second*1.2) '
            '+float3(0,0,second*1.8))*envelope;')
        ripple.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs=[]
        for name in ('Time','Position','Color','HeartOffset'):
            item=unreal.CustomInput(); item.set_editor_property('input_name',name)
            inputs.append(item)
        ripple.set_editor_property('inputs',inputs)
        position=mel.create_material_expression(mat,unreal.MaterialExpressionPreSkinnedPosition)
        color=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
        heart=mel.create_material_expression(mat,unreal.MaterialExpressionVectorParameter)
        heart.set_editor_property('parameter_name','HeartOffset')
        heart.set_editor_property('default_value',unreal.LinearColor(0,0,0,0))
        for name,node in [('Time',time_node),('Position',position),('Color',color),('HeartOffset',heart)]:
            mel.connect_material_expressions(node,'',ripple,name)
        world_offset=mel.create_material_expression(mat,unreal.MaterialExpressionTransform)
        world_offset.set_editor_property('transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        world_offset.set_editor_property('transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        mel.connect_material_expressions(ripple,'',world_offset,'')
        mel.connect_material_property(world_offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    mel.recompile_material(mat)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError('Candidate material failed: '+role+' '+str(errors))
    return mat
