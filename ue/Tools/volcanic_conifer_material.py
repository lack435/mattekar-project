"""Saved bark/needle materials using the accepted weather and secondary-bough rig."""
import unreal
from material_graph_edit import batch,quiet,clear_expressions
import surface_weather_graph as weather


def custom(material,label,code,bindings,kind=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
    editing=unreal.MaterialEditingLibrary
    node=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
    inputs=[]
    for name,source,pin in bindings:
        item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
    quiet(node,'inputs',inputs);quiet(node,'description',label)
    quiet(node,'output_type',kind);quiet(node,'code',code)
    for name,source,pin in bindings:
        assert editing.connect_material_expressions(source,pin,node,name)
    return node


def spring(material,color):
    editing=unreal.MaterialEditingLibrary
    def node(kind):return editing.create_material_expression(material,kind)
    def link(source,target,pin,output=''):assert editing.connect_material_expressions(source,output,target,pin)
    def scalar(value):
        result=node(unreal.MaterialExpressionConstant);quiet(result,'r',value);return result
    def instance_world(source):
        result=node(unreal.MaterialExpressionTransformPosition)
        quiet(result,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(result,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(source,result,'');return result
    uv1=node(unreal.MaterialExpressionTextureCoordinate);quiet(uv1,'coordinate_index',1)
    uv2=node(unreal.MaterialExpressionTextureCoordinate);quiet(uv2,'coordinate_index',2)
    pivot=custom(material,'Conifer twig root in centimetres','return float3(XY.xy,ZA.x)*100.0;',
        [('XY',uv1,''),('ZA',uv2,'')])
    root=instance_world(pivot)
    end=instance_world(custom(material,'Conifer twig heading',
        'float a=ZA.y*6.2831853; return Pivot+float3(cos(a),sin(a),0)*100.0;',
        [('Pivot',pivot,''),('ZA',uv2,'')]))
    motion=node(unreal.MaterialExpressionMaterialFunctionCall)
    function=unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
    if not function:raise RuntimeError('The shared biome motion function is missing')
    motion.set_material_function(function)
    for name,value in dict(Archetype=.25,CalmBreeze=0,Rooted=1,RootHeightCm=1,
            MaximumOffsetCm=60,ContactResponse=-1,RawPush=1,SpringHz=1,MotionStrength=1).items():
        link(scalar(value),motion,name)
    link(root,motion,'WindSamplePosition')
    turn=custom(material,'Secondary-bough spring; trunk stays fixed',
        'float3 T=cross(normalize(End-Root),Force+float3(0,0,-length(Force.xy)*.3)); '
        'float A=length(T); return float4(T/max(A,.0001),.22*tanh(A/40.0)*saturate(Mask));',
        [('End',end,''),('Root',root,''),('Force',motion,'WorldPositionOffset'),('Mask',color,'A')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    position=node(unreal.MaterialExpressionWorldPosition)
    offset=custom(material,'Rigid secondary-bough turn',
        'float3 R=P-Root;float S=sin(T.w),C=cos(T.w);'
        'return R*(C-1)+cross(T.xyz,R)*S+T.xyz*dot(T.xyz,R)*(1-C);',
        [('P',position,''),('Root',root,''),('T',turn,'')])
    assert editing.connect_material_property(offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


def build(material,role,maps):
    editing=unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'dithered_lod_transition',True)
        quiet(material,'two_sided',role=='Needles')
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE if role=='Needles' else unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        def node(kind):return editing.create_material_expression(material,kind)
        def scalar(value):
            result=node(unreal.MaterialExpressionConstant);quiet(result,'r',value);return result
        def property(source,prop,pin=''):assert editing.connect_material_property(source,pin,prop)
        def sample(texture,normal=False,masks=False):
            result=node(unreal.MaterialExpressionTextureSample);result.set_editor_property('texture',texture)
            result.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if normal else
                unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if masks else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
            return result
        color=node(unreal.MaterialExpressionVertexColor)
        spring(material,color)
        if role=='Needles':
            property(color,unreal.MaterialProperty.MP_BASE_COLOR)
            transmission=custom(material,'Dry sparse needle transmission','return Color*.22;',[('Color',color,'')])
            property(transmission,unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
            property(scalar(.91),unreal.MaterialProperty.MP_ROUGHNESS)
            property(scalar(.16),unreal.MaterialProperty.MP_SPECULAR)
            assert unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material,True)
        else:
            pigment=sample(maps['basecolor']);detail=sample(maps['normal'],normal=True)
            surface=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/VolcanicDeadwood/deadwood_surface')
            if not surface:raise RuntimeError('Shared authored deadwood surface texture is missing')
            roughness=custom(material,'Original deadwood roughness','return Surface.r;',
                [('Surface',sample(surface,masks=True),'')],unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            specular=scalar(.25)
            property(pigment,unreal.MaterialProperty.MP_BASE_COLOR)
            property(detail,unreal.MaterialProperty.MP_NORMAL)
            property(roughness,unreal.MaterialProperty.MP_ROUGHNESS)
            property(specular,unreal.MaterialProperty.MP_SPECULAR)
            weather.compose_wet_only(material,pigment,'','/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather',
                '/Game/Mattekar/RuntimeContent/MPC_AcWorld','/Game/Mattekar/RuntimeContent/T_AcCoverageDefault',
                dry_roughness_source=roughness,dry_specular_source=specular)
            wet_normal=editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_NORMAL)
            combined=custom(material,'Bark relief plus shared surface weather',
                'return normalize(float3(Detail.xy+Weather.xy,Detail.z*Weather.z));',
                [('Detail',detail,''),('Weather',wet_normal,'')])
            property(combined,unreal.MaterialProperty.MP_NORMAL)
            uv=node(unreal.MaterialExpressionTextureCoordinate);time=node(unreal.MaterialExpressionTime)
            seed=node(unreal.MaterialExpressionPerInstanceRandom);mask=sample(maps['mask'],masks=True)
            glow=custom(material,'Restrained recessed ember pulse',
                'float P=.88+.10*sin(Time*.8+Seed*27+UV.y*7)+.025*sin(Time*2.1+UV.x*19);'
                'return Mask*float3(.42,.027,.0025)*P;',
                [('Mask',mask,'R'),('Time',time,''),('Seed',seed,''),('UV',uv,'')])
            property(glow,unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if graph.errors:raise RuntimeError('Conifer '+role+' shaders: '+str(graph.errors))
    return material
