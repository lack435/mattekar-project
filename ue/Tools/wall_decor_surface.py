"""Small original surface recipes for the torch and shelf trial."""
NOISE = '''struct Grain {
float hash(float2 p){return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
float n(float2 p){float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);}
}; Grain g;
'''


def color(role,tint):
    if role=='wood':
        return NOISE+'''float2 p=float2(UV.x*1.4,UV.y*52+sin(UV.x*2)*.8);
float grain=g.n(p)*.6+g.n(p*2.1)*.25+g.n(p*5)*.15;
float pores=pow(g.n(p*float2(2,2)),7);
return lerp(float3(.034,.016,.007),float3(.13,.067,.025),grain)*(1-pores*.6);'''
    if role=='iron':
        return NOISE+'''float n=g.n(UV*27),rust=smoothstep(.62,.88,g.n(UV*3));
return lerp(float3(.023,.025,.027),float3(.064,.033,.013),rust)*(.72+.4*n);'''
    base=tuple(tint[:3])
    code=NOISE+'float stain=g.n(UV*float2(7,9)),pore=g.n(UV*210);\n'
    code+=('float3 base=float3(%s,%s,%s);\n'%base)
    if role=='twine':
        code+='base=lerp(base*.7,float3(.025,.013,.007),smoothstep(.15,.95,UV.y));\n'
    return code+'return base*(.68+.38*stain)*(.94+.06*pore);'


def normal(role):
    scale='float2(3,180)' if role=='wood' else 'float2(160,180)'
    strength='.14' if role=='wood' else '.065'
    return NOISE+f'''float2 p=UV*{scale}; float h=g.n(p);
float dx=g.n(p+float2(.05,0))-h,dy=g.n(p+float2(0,.05))-h;
return normalize(float3(-dx*{strength}/.05,-dy*{strength}/.05,1));'''
