"""Original animated, transparent flame material for the local torch audition."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from glow_gain_graph import connect_emission


def material():
    m=unreal.new_object(unreal.Material)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    m.set_editor_property('blend_mode',unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    mel=unreal.MaterialEditingLibrary
    e=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    e.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    for name in ('UV','T'):
        i=unreal.CustomInput();i.set_editor_property('input_name',name);inputs.append(i)
    e.set_editor_property('inputs',inputs)
    e.set_editor_property('code',r'''
struct Noise {
 float hash(float2 p) {return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
 float n(float2 p) {float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);
 return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);}
 float fb(float2 p) {return .57*n(p)+.28*n(p*2.07)+.15*n(p*4.13);}
};
Noise ns;
T *= 1.5; // User tuning: all visible flame motion runs 50% faster.
float h=1-UV.y,x=(UV.x-.5)*2;
float turbulence=ns.fb(float2(x*4,h*5-T*1.7));
float bend=.10*sin(h*9-T*6)*h+.17*sin(h*15-T*3.8)*h*h;
float width=.46*pow(saturate(1-h),.82);
float tongue=(turbulence-.48)*(.12+.45*h);
float body=saturate((width-abs(x+bend)+tongue)*9);
body*=smoothstep(0,.075,h)*(1-smoothstep(.77,1,h));
float wisps=ns.fb(float2(x*8+2,h*9-T*3));
body*=.55+.45*wisps;
float core=pow(body,1.5)*saturate(1-h*1.6);
float3 col=lerp(float3(1,.055,.003),float3(1,.62,.15),saturate(body*1.4));
col=lerp(col,float3(1,.91,.65),core);
return col*body*(110+15*sin(T*11));
''')
    for name,cls in [('UV',unreal.MaterialExpressionTextureCoordinate),('T',unreal.MaterialExpressionTime)]:
        node=mel.create_material_expression(m,cls);mel.connect_material_expressions(node,'',e,name)
    connect_emission(m,e)  # follows the night glow gain (#2998)
    alpha=mel.create_material_expression(m,unreal.MaterialExpressionConstant)
    alpha.set_editor_property('r',.8)
    mel.connect_material_property(alpha,'',unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(m)
    return m
