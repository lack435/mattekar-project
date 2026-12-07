"""Green liquid using the fountain kit's lit, alpha-composite water surface."""
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,require_no_play_session
from material_weather_intent import exempt


def create():
    require_no_play_session('Prepare the linked acid flow')
    material=unreal.new_object(unreal.Material);editing=unreal.MaterialEditingLibrary
    with batch(material) as build:
        for key,value in (('blend_mode',unreal.BlendMode.BLEND_ALPHA_COMPOSITE),
            ('translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING),
            ('screen_space_reflections',True),('two_sided',True),('tangent_space_normal',False),
            ('used_with_instanced_static_meshes',True),('has_pixel_animation',True)):
            quiet(material,key,value)
        def node(kind):return editing.create_material_expression(material,kind)
        active=node(unreal.MaterialExpressionPerInstanceCustomData)
        quiet(active,'data_index',0);quiet(active,'const_default_value',0.)
        fade=node(unreal.MaterialExpressionVertexInterpolator)
        editing.connect_material_expressions(active,'',fade,'')
        tint=node(unreal.MaterialExpressionVectorParameter)
        quiet(tint,'parameter_name','AcidTint');quiet(tint,'default_value',unreal.LinearColor(.32,.64,.055,0))
        bindings=dict(N=node(unreal.MaterialExpressionVertexNormalWS),View=node(unreal.MaterialExpressionCameraVectorWS),Active=fade,Tint=tint)
        code="""float3 Normal=normalize(N);
float rim=1.-saturate(abs(dot(Normal,normalize(View))));
float Coverage;float3 Body;float Shine;
AcSpoutWater(1.,rim,Active,Tint.rgb,Coverage,Body,Shine);
// Blend in Mattekar saliva's denser edge; the acid stays lit and see-through.
float saliva=lerp(.35,.90,pow(rim,2.5))*Active;
Coverage=lerp(Coverage,saliva,.55);
float3 Colour=Tint.rgb*Coverage;
float3 Emissive=float3(.018,.05,.0015)*Coverage;
float Roughness=.10;
float Specular=.85*Shine;
"""
        channels=surface_node(material,code,bindings,(('Colour',3),('Normal',3),('Coverage',1),('Roughness',1),('Specular',1),('Emissive',3)))
        quiet(channels['Colour'],'include_file_paths',['/Plugin/AcBridge/Private/AcWaterSpout.ush'])
        properties=dict(Colour='MP_BASE_COLOR',Normal='MP_NORMAL',Coverage='MP_OPACITY',Roughness='MP_ROUGHNESS',Specular='MP_SPECULAR',Emissive='MP_EMISSIVE_COLOR')
        for name,expression in channels.items():
            assert editing.connect_material_property(expression,'',getattr(unreal.MaterialProperty,properties[name])),name
    if build.errors:raise RuntimeError('Acid flow shader: '+str(build.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('Acid flow shader maps: '+str(errors))
    return exempt(material,'water')
