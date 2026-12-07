"""Build the saved membrane graph from its promoted original shader payload."""
from pathlib import Path
import unreal
from material_graph_edit import batch,quiet,surface_node,mesh_position
from material_weather_intent import exempt

SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor'
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor/'

def create(veins):
    result=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    with batch(result) as build:
        quiet(result,'blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(result,'shading_model',unreal.MaterialShadingModel.MSM_THIN_TRANSLUCENT)
        quiet(result,'translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(result,'two_sided',True)
        quiet(result,'tangent_space_normal',False)
        quiet(result,'used_with_instanced_static_meshes',True)
        quiet(result,'screen_space_reflections',True)
        quiet(result,'refraction_method',unreal.RefractionMode.RM_NONE)
        vertex=editing.create_material_expression(result,unreal.MaterialExpressionVertexColor)
        uv=editing.create_material_expression(result,unreal.MaterialExpressionTextureCoordinate)
        world=editing.create_material_expression(result,unreal.MaterialExpressionWorldPosition)
        quiet(world,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        normal=editing.create_material_expression(result,unreal.MaterialExpressionVertexNormalWS)
        facing=editing.create_material_expression(result,unreal.MaterialExpressionTwoSidedSign)
        camera=editing.create_material_expression(result,unreal.MaterialExpressionCameraVectorWS)
        fold=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(fold,'parameter_name','DoorFold');quiet(fold,'default_value',0.)
        pigment_uv=editing.create_material_expression(result,unreal.MaterialExpressionCustom)
        coordinate_input=unreal.CustomInput();quiet(coordinate_input,'input_name','UV')
        quiet(pigment_uv,'inputs',[coordinate_input])
        quiet(pigment_uv,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        quiet(pigment_uv,'code','return float2((UV.x*180.+216.)/432.,1.-UV.y*.5);')
        editing.connect_material_expressions(uv,'',pigment_uv,'UV')
        pigment=editing.create_material_expression(result,unreal.MaterialExpressionTextureSample)
        quiet(pigment,'texture',veins)
        quiet(pigment,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        editing.connect_material_expressions(pigment_uv,'',pigment,'UVs')
        code=(SOURCE/'membrane_surface.hlsl').read_text(encoding='ascii')
        channels=surface_node(result,code,dict(Fields=vertex,UV=uv,Vascular=pigment,Relief=(pigment,'A'),WorldP=world,N=normal,Facing=facing,Weight=(vertex,'A'),Open=fold,ToCamera=camera),(('Colour',3),('Roughness',1),('Specular',1),('Opacity',1),('Glow',3),('Transmission',3),('Normal',3),('Coverage',1)))
        for name,prop in (('Colour','MP_BASE_COLOR'),('Roughness','MP_ROUGHNESS'),('Specular','MP_SPECULAR'),('Opacity','MP_OPACITY'),('Glow','MP_EMISSIVE_COLOR'),('Normal','MP_NORMAL')):
            if not editing.connect_material_property(channels[name],'',getattr(unreal.MaterialProperty,prop)):
                raise RuntimeError('Cannot connect membrane '+name)
        film=editing.create_material_expression(result,unreal.MaterialExpressionThinTranslucentMaterialOutput)
        editing.connect_material_expressions(channels['Transmission'],'',film,'TransmittanceColor')
        editing.connect_material_expressions(channels['Coverage'],'',film,'SurfaceCoverage')
        position=editing.create_material_expression(result,unreal.MaterialExpressionWorldPosition)
        quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        local=mesh_position(result,position)
        side=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(side,'parameter_name','LeafSide');quiet(side,'default_value',1.)
        neighbor_side=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(neighbor_side,'parameter_name','WebNeighborSide');quiet(neighbor_side,'default_value',1.)
        release_age=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(release_age,'parameter_name','WebReleaseAge');quiet(release_age,'default_value',4.)
        snap=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(snap,'parameter_name','WebSnapStrength');quiet(snap,'default_value',0.)
        middle_weight=editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        quiet(middle_weight,'parameter_name','WebMiddleWeight');quiet(middle_weight,'default_value',.5)
        parameters={}
        for name,value in (('Rest0',(1.,0.,0.)),('Rest1',(0.,1.,0.)),('Rest2',(0.,0.,1.)),
                           ('RestPosition',(0.,0.,0.)),('Other0',(1.,0.,0.)),('Other1',(0.,1.,0.)),
                           ('Other2',(0.,0.,1.)),('OtherPosition',(0.,0.,0.)),
                           ('Down',(0.,0.,-1.)),('Out',(0.,-1.,0.)),('Center',(0.,0.,0.)),
                           ('RootA',(0.,0.,0.)),('RootB',(0.,0.,0.)),('HeldMiddle',(0.,0.,0.))):
            node=editing.create_material_expression(result,unreal.MaterialExpressionVectorParameter)
            quiet(node,'parameter_name','Web'+name);quiet(node,'default_value',unreal.LinearColor(*value,0.))
            parameters[name]=node
        bindings=dict(P=local,Fields=vertex,Weight=(vertex,'A'),UV=uv,Open=fold,Side=side,NeighborSide=neighbor_side,ReleaseAge=release_age,SnapStrength=snap,MiddleWeight=middle_weight)
        bindings.update(parameters)
        motion=(SOURCE/'seam_web_motion.hlsl').read_text(encoding='ascii')
        offset=surface_node(result,motion,bindings,(('Offset',3),))['Offset']
        transform=editing.create_material_expression(result,unreal.MaterialExpressionTransform)
        quiet(transform,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        quiet(transform,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        editing.connect_material_expressions(offset,'',transform,'')
        editing.connect_material_property(transform,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if build.errors: raise RuntimeError('Membrane shader failed: '+str(build.errors))
    return exempt(result, "interior")
