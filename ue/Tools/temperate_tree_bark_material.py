"""Original procedural conifer bark; no image or retail inputs."""
import unreal


def darken_great_fir_bark(material):
    """Darken only authored wood, preserving foliage and the existing relief."""
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty.MP_BASE_COLOR
    source = mel.get_material_property_input_node(material, prop)
    description = 'Great fir darker bark'
    if isinstance(source, unreal.MaterialExpressionCustom) and source.get_editor_property('description') == description:
        return
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 1800, 300)
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, 2000, 300)
    node.set_editor_property('description', description)
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('Surface', 'Color'):
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', 'return Surface*lerp(1.0,0.55,step(Color.g,Color.r));')
    assert mel.connect_material_expressions(source, '', node, 'Surface')
    assert mel.connect_material_expressions(color, '', node, 'Color')
    assert mel.connect_material_property(node, '', prop)


def add_bark(material, color, mask_color=None):
    # Atlas texels may contain brown twigs; only authored vertex colors classify wood.
    if mask_color is None:
        mask_color = color
    mel = unreal.MaterialEditingLibrary
    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)
    def custom(code, inputs, output, x, y):
        n = node(unreal.MaterialExpressionCustom, x, y)
        n.set_editor_property('code', code)
        n.set_editor_property('output_type', output)
        pins = []
        for name, src, pin in inputs:
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            pins.append(item)
        n.set_editor_property('inputs', pins)
        for name, src, pin in inputs:
            assert mel.connect_material_expressions(src, pin, n, name)
        return n
    local = node(unreal.MaterialExpressionLocalPosition, -1000, -700)
    local.set_editor_property('included_offsets', unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS)
    bark = custom(r"""
struct BarkNoise {
    float hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
    float noise(float2 p) {
        float2 i=floor(p), f=frac(p); f=f*f*(3-2*f);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
                    lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);
    }
};
BarkNoise n;
// Object-space cylindrical mapping follows the trunk through instance transforms.
// Integer circumference count closes the main pattern at the angular seam.
float angle=atan2(P.y,P.x)/6.2831853;
float2 uv=float2(angle*64.0,P.z/65.0);
float2 warp=float2(n.noise(float2(cos(angle*6.2831853),P.z*.013)),
                   n.noise(float2(sin(angle*6.2831853),P.z*.019)))-.5;
uv+=warp*1.2;
uv.x+=(n.noise(float2(angle*128,P.z*.15))-.5)*.45;
uv.y+=(n.noise(float2(angle*220,P.z*.23))-.5)*.18;
float2 cell=floor(uv), f=frac(uv);
float first=100, second=100, plate=0;
for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
    float2 id=cell+float2(x,y);
    float2 periodic=float2(id.x-64*floor(id.x/64),id.y);
    float r=n.hash(periodic);
    float2 offset=float2(.2+.6*r,.2+.6*n.hash(periodic+17));
    float2 d=float2(x,y)+offset-f;
    float dist=dot(d,d);
    if(dist<first) { second=first; first=dist; plate=r; }
    else second=min(second,dist);
}
float crack=smoothstep(.008,.075,second-first);
float grain=n.noise(float2(angle*256,P.z*.12));
float chips=n.noise(float2(angle*130,P.z*.21));
float fine=n.noise(float2(angle*720,P.z*.9));
// Derivative filtering keeps fine relief from becoming distant sparkle.
float fineVisibility=1-smoothstep(.25,1.5,max(length(ddx(float2(angle*720,P.z*.9))),length(ddy(float2(angle*720,P.z*.9)))));
fine=lerp(.5,fine,fineVisibility);
float height=crack*(.45+.30*grain+.18*chips)+.07*fine;
float3 crevice=float3(.028,.019,.013);
float3 face=lerp(float3(.105,.072,.043),float3(.255,.19,.12),plate*.55+grain*.45);
face*=.48+.48*chips+.52*fine;
float3 base=lerp(crevice,face,crack)*.72;
float wood=step(MaskColor.g,MaskColor.r);
return float4(lerp(Color.rgb,base,wood),height*wood);
""", [('P',local,''),('Color',color,''),('MaskColor',mask_color,'')], unreal.CustomMaterialOutputType.CMOT_FLOAT4, -600,-700)
    rgb=node(unreal.MaterialExpressionComponentMask,-350,-700)
    rgb.set_editor_property('r',True)
    rgb.set_editor_property('g',True)
    rgb.set_editor_property('b',True)
    assert mel.connect_material_expressions(bark,'',rgb,'')
    assert mel.connect_material_property(rgb,'',unreal.MaterialProperty.MP_BASE_COLOR)
    world=node(unreal.MaterialExpressionWorldPosition,-900,-450)
    normal=node(unreal.MaterialExpressionVertexNormalWS,-900,-350)
    relief=custom(r"""
float3 N=normalize(Normal);
float3 dx=ddx(Position),dy=ddy(Position);
float3 sx=cross(dy,N),sy=cross(N,dx);
float det=dot(dx,sx);
float height=Surface.a*.65;
float3 gradient=(sx*ddx(height)+sy*ddy(height))/max(abs(det),.0001)*sign(det);
return normalize(N-gradient);
""", [('Position',world,''),('Normal',normal,''),('Surface',bark,'')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,-200,-450)
    material.set_editor_property('tangent_space_normal',False)
    assert mel.connect_material_property(relief,'',unreal.MaterialProperty.MP_NORMAL)
    transmission=custom('return Color.rgb*step(MaskColor.r,MaskColor.g);',
                        [('Color',color,''),('MaskColor',mask_color,'')],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT3,-200,-250)
    assert mel.connect_material_property(transmission,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
