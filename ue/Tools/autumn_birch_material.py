"""Build the approved pale-barked autumn tree material from public inputs."""
import unreal
from material_graph_edit import batch, quiet, clear_expressions


def custom(material, description, code, bindings, kind=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
    editing=unreal.MaterialEditingLibrary
    result=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
    quiet(result,'description',description)
    quiet(result,'output_type',kind)
    pins=[]
    for name,_,_ in bindings:
        pin=unreal.CustomInput()
        quiet(pin,'input_name',name)
        pins.append(pin)
    quiet(result,'inputs',pins)
    quiet(result,'code',code)
    for name,node,output in bindings:
        if not editing.connect_material_expressions(node,output,result,name):
            raise RuntimeError('Cannot bind '+description+': '+name)
    return result


def build(material):
    editing=unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material,'two_sided',True)
        quiet(material,'dithered_lod_transition',True)
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(material,'tangent_space_normal',False)
        def node(kind):
            return editing.create_material_expression(material,kind)
        def link(value,target,pin,output=''):
            if not editing.connect_material_expressions(value,output,target,pin):
                raise RuntimeError('Autumn tree pin '+pin)
        def scalar(value):
            item=node(unreal.MaterialExpressionConstant)
            quiet(item,'r',value)
            return item
        def instance_world(value):
            item=node(unreal.MaterialExpressionTransformPosition)
            quiet(item,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(item,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            link(value,item,'')
            return item
        vertex=node(unreal.MaterialExpressionVertexColor)
        uv=node(unreal.MaterialExpressionTextureCoordinate)
        uv1=node(unreal.MaterialExpressionTextureCoordinate)
        quiet(uv1,'coordinate_index',1)
        uv2=node(unreal.MaterialExpressionTextureCoordinate)
        quiet(uv2,'coordinate_index',2)
        pivot=custom(material,'Authored bough root in centimetres',
            'return float3(XY.xy,ZA.x)*100.0;',[('XY',uv1,''),('ZA',uv2,'')])
        pivot_world=instance_world(pivot)
        endpoint=instance_world(custom(material,'Authored bough rest direction',
            'float a=ZA.y*6.2831853; return Pivot+float3(cos(a),sin(a),0)*100.0;',
            [('Pivot',pivot,''),('ZA',uv2,'')]))
        motion=node(unreal.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
        for name,value in dict(Archetype=.25,CalmBreeze=0,Rooted=1,RootHeightCm=1,
                MaximumOffsetCm=60,ContactResponse=-1,RawPush=1,SpringHz=1,MotionStrength=1).items():
            link(scalar(value),motion,name)
        link(pivot_world,motion,'WindSamplePosition')
        turn=custom(material,'Rooted branch spring turn',
            'float3 Rest=normalize(End-Pivot); float3 Load=Force+float3(0,0,-length(Force.xy)*.3); '
            'float3 Torque=cross(Rest,Load); float A=length(Torque); '
            'return float4(Torque/max(A,.0001),.20*tanh(A/45.0)*saturate(Mask));',
            [('End',endpoint,''),('Pivot',pivot_world,''),('Force',motion,'WorldPositionOffset'),
             ('Mask',vertex,'A')],unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        position=node(unreal.MaterialExpressionWorldPosition)
        offset=custom(material,'Rigid bough rotation',
            'float3 R=P-Pivot; float S=sin(Turn.w),C=cos(Turn.w); '
            'return R*(C-1)+cross(Turn.xyz,R)*S+Turn.xyz*dot(Turn.xyz,R)*(1-C);',
            [('P',position,''),('Pivot',pivot_world,''),('Turn',turn,'')])
        editing.connect_material_property(offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        pigment=custom(material,'Ivory bark with horizontal lenticels; autumn leaf veins',r'''
struct BirchNoise {
 float hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
 float noise(float2 p) {
  float2 i=floor(p), f=frac(p); f=f*f*(3-2*f);
  return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
              lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);
 }
};
BirchNoise n;
if(UV.x<1.5) {
 if(UV.y>1.5) return Color.rgb;
 float2 L=float2(UV.x,1-UV.y);
 float middle=1-smoothstep(.008,.030,abs(L.x-.5));
 float side=1-smoothstep(.015,.050,abs(frac(L.y*5.0-abs(L.x-.5)*1.4)-.5));
 float grain=n.noise(L*float2(36,48));
 return Color.rgb*(.84+.23*grain)*(1-.14*side)+middle*float3(.025,.018,.004);
}
float2 B=float2((UV.x-2)*30.0,UV.y*9.0);
 B+=float2(n.noise(B*float2(.21,.15))-.5,n.noise(B*float2(.09,.13))-.5)*2.4;
float2 cell=floor(B), f=frac(B);
float h=n.hash(cell), len=lerp(.06,.82,n.hash(cell+7));
float ragged=(n.noise(B*float2(4.0,7.0))-.5)*.10;
float slope=(n.hash(cell+13)-.5)*.25;
float ScarDistance=abs(f.y-(.18+.64*h)+(f.x-.5)*slope+ragged);
float thickness=lerp(.018,.075,n.hash(cell+41));
float dark=(1-smoothstep(thickness,thickness+.04,ScarDistance))*
           (1-smoothstep(len,len+.12,abs(f.x-.5)*2)) * step(.28,h);
float age=n.noise(float2(B.x*.19,B.y*.16));
float fine=n.noise(B*float2(4,.5));
float baseHeight=max(0,-UV.y);
float patch=n.noise(float2(B.x*.33,B.y*.13));
float grain=n.noise(B*float2(13,8));
float peeling=n.noise(B*float2(1.4,.8));
float3 ivory=lerp(float3(.24,.255,.215),float3(.49,.48,.39),age)*(.72+.35*fine);
ivory*=lerp(.66,1.13,smoothstep(.16,.84,patch));
ivory*=.88+.18*grain;
float stain=(1-smoothstep(.2,1.7,baseHeight))*(.5+.5*patch);
ivory=lerp(ivory,ivory*float3(.60,.64,.50),stain*.60);
float torn=dark*smoothstep(.12,.65,peeling+.25);
return lerp(ivory,float3(.055,.052,.038),torn*.86);
''',[('UV',uv,''),('Color',vertex,'')])
        editing.connect_material_property(pigment,'',unreal.MaterialProperty.MP_BASE_COLOR)
        transmission=custom(material,'Only leaves transmit light',
            'return Color*.38*(1-step(1.5,UV.x))*step(0,UV.y)*step(UV.y,1.01);',
            [('Color',pigment,''),('UV',uv,'')])
        editing.connect_material_property(transmission,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        editing.connect_material_property(scalar(.84),'',unreal.MaterialProperty.MP_ROUGHNESS)
        editing.connect_material_property(scalar(.20),'',unreal.MaterialProperty.MP_SPECULAR)
        normal=node(unreal.MaterialExpressionVertexNormalWS)
        interpolator=node(unreal.MaterialExpressionVertexInterpolator)
        link(turn,interpolator,'')
        moved=custom(material,'Surface normal follows its branch',
            'float3 N=normalize(Normal); float S=sin(Turn.w),C=cos(Turn.w); '
            'return normalize(N*C+cross(Turn.xyz,N)*S+Turn.xyz*dot(Turn.xyz,N)*(1-C));',
            [('Normal',normal,''),('Turn',interpolator,'')])
        relief=custom(material,'Fine bark relief follows pigment features',
            'float3 N=normalize(Normal); float3 X=ddx(P),Y=ddy(P); '
            'float3 S=cross(Y,N),T=cross(N,X); float D=dot(X,S); '
            'float H=dot(Pigment,float3(.22,.71,.07))*.7*step(1.5,UV.x); '
            'float3 G=(S*ddx(H)+T*ddy(H))*sign(D)/max(abs(D),.0001); '
            'return normalize(N-G);',
            [('Normal',moved,''),('P',position,''),('Pigment',pigment,''),('UV',uv,'')])
        editing.connect_material_property(relief,'',unreal.MaterialProperty.MP_NORMAL)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material,True):
            raise RuntimeError('Cannot compose shared vegetation weather')
    if graph.errors:
        raise RuntimeError('Autumn tree shaders: '+str(graph.errors))
    return material
