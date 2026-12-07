"""Small animated water and blue-flame materials; no runtime texture animation."""
import unreal
from gharundim_bazaar_materials import expression
from material_graph_edit import batch,mesh_position,quiet,surface_node
from material_weather_intent import exempt


def water(source):
    editing=unreal.MaterialEditingLibrary
    material=unreal.new_object(unreal.Material)
    def node(kind,**values):return expression(material,kind,**values)
    with batch(material) as compiled:
        quiet(material,'blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material,'translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material,'screen_space_reflections',True)
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',False)
        position=mesh_position(material,node(unreal.MaterialExpressionWorldPosition))
        view=node(unreal.MaterialExpressionTransform,
            transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
            transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        editing.connect_material_expressions(node(unreal.MaterialExpressionCameraVectorWS),'',view,'')
        outputs=surface_node(material,(source/'basin_water.hlsl').read_text(encoding='ascii'),
            {'Model':position,'View':view,'Clock':node(unreal.MaterialExpressionTime)},
            [('Base',3),('Normal',3),('Roughness',1),('Opacity',1)])
        for name,prop in [('Base','MP_BASE_COLOR'),('Roughness','MP_ROUGHNESS'),('Opacity','MP_OPACITY')]:
            editing.connect_material_property(outputs[name],'',getattr(unreal.MaterialProperty,prop))
        normal=node(unreal.MaterialExpressionTransform,
            transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
            transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        editing.connect_material_expressions(outputs['Normal'],'',normal,'')
        editing.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
        editing.connect_material_property(node(unreal.MaterialExpressionConstant,r=.25),'',unreal.MaterialProperty.MP_SPECULAR)
        exempt(material,'liquid')
    if compiled.errors:raise RuntimeError('Basin water: '+str(compiled.errors))
    return material


def flame(source):
    material=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material,'two_sided',True)
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'blend_mode',unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        shader=expression(material,unreal.MaterialExpressionCustom)
        quiet(shader,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        quiet(shader,'code',(source/'lantern_blue_flame.hlsl').read_text(encoding='ascii'))
        inputs=[]
        for name in ('UV','T','Phase','Camera','Normal'):
            item=unreal.CustomInput();quiet(item,'input_name',name);inputs.append(item)
        quiet(shader,'inputs',inputs)
        opacity=unreal.CustomOutput();quiet(opacity,'output_name','Opacity')
        quiet(opacity,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        shader.set_editor_property('additional_outputs',[opacity])
        for name,kind in [('UV',unreal.MaterialExpressionTextureCoordinate),('T',unreal.MaterialExpressionTime),
            ('Camera',unreal.MaterialExpressionCameraVectorWS),
            ('Normal',unreal.MaterialExpressionPixelNormalWS)]:
            editing.connect_material_expressions(expression(material,kind),'',shader,name)
        # Saved fixtures are individual components, so PerInstanceRandom is zero.
        # A position hash keeps neighboring flames out of phase without a MID.
        phase=expression(material,unreal.MaterialExpressionCustom)
        phase_input=unreal.CustomInput();quiet(phase_input,'input_name','Position')
        quiet(phase,'inputs',[phase_input])
        quiet(phase,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        quiet(phase,'code','return frac(sin(dot(Position, float3(.013,.027,.019))) * 43758.5453);')
        editing.connect_material_expressions(expression(material,unreal.MaterialExpressionObjectPositionWS),'',phase,'Position')
        editing.connect_material_expressions(phase,'',shader,'Phase')
        collection=unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcLighting')
        if not collection:raise RuntimeError('Missing lighting collection')
        gain=expression(material,unreal.MaterialExpressionCollectionParameter)
        gain.set_editor_property('collection',collection);gain.set_editor_property('parameter_name','GlowGain')
        scaled=expression(material,unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(shader,'',scaled,'A')
        editing.connect_material_expressions(gain,'',scaled,'B')
        editing.connect_material_property(scaled,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        editing.connect_material_property(shader,'Opacity',unreal.MaterialProperty.MP_OPACITY)
    if compiled.errors:raise RuntimeError('Blue flame: '+str(compiled.errors))
    return material
