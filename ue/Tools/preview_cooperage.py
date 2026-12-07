"""Global reversible barrel/keg study. Source collision remains authoritative.

Console: py <file> <authored exports>, or restore/refresh/verify.
Scenery uses setup/GfxObj placements; the mirrored tapped keg is recognized by
its full six-slot surface signature, verified against setup 02000975/01001EFA.
There is no tavern or coordinate filter. Native promotion must use asset IDs.
"""
import importlib.util
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_bottle_grapes import custom
spec=importlib.util.spec_from_file_location('cooperage_preview_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_cooperage_audition';core.TAG='CooperageAudition'
core.ROLES={0x020000A4:'open-barrel',0x010005DF:'open-barrel',
            0x020000A5:'closed-barrel',0x01000521:'closed-barrel',
            0x02000975:'tapped-keg',0x01001EFA:'tapped-keg'}
core.SLOTS={'open-barrel':{'surface_0x08000128'},'closed-barrel':{'surface_0x08000128'},
            'tapped-keg':{'surface_0x08000128','surface_0x080002DF','surface_0x080002E0',
                          'surface_0x080002E1','surface_0x080002E2','surface_0x080002E3'}}
core.FINISH={'oak':(.73,0),'iron':(.77,.72),'edge':(.64,.85),'brass':(.65,.8),'dark':(.95,0)}
placement_role=core.source_role


def source_role(source,index,origin):
    # The keg is a live server object, absent from static placement files.
    # Exact full signature and envelope reject other wood/metal furniture.
    if set(map(str,source.get_material_slot_names()))==core.SLOTS['tapped-keg']:
        box=source.static_mesh.get_bounding_box();size=box.max-box.min
        if abs(size.x-81.388)<.2 and abs(size.y-115.52)<.2 and abs(size.z-82.342)<.2:
            return 'tapped-keg'
    return placement_role(source,index,origin)


def material(role):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    if role=='kettle':
        return kettle(mat,mel,vertex,uv)
    if role=='stew':
        return stew(mat,mel,vertex)
    if role=='oak':
        base=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        base.set_editor_property('texture',unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_base'))
        mel.connect_material_expressions(uv,'',base,'UVs')
        color=custom(mel,mat,
            'float grey=dot(Oak.rgb,float3(.2126,.7152,.0722)); '
            'float3 grain=lerp(grey.xxx,Oak.rgb,.6); '
            'return min(pow(max(grain,.0001),.84)*float3(2.3,1.9,1.1),.75)*Colour.rgb;',
            {'Oak':base,'Colour':vertex})
        sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture',unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_normal'))
        sample.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        mel.connect_material_expressions(uv,'',sample,'UVs')
        normal=custom(mel,mat,'return normalize(float3((Encoded.xy*2-1)*.25,max(.2,Encoded.z*2-1)));',{'Encoded':sample})
        mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    else:
        color=custom(mel,mat,
            'float2 p=UV*3;float2 i=floor(p),f=frac(p);f=f*f*(3-2*f); '
            'float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),dot(i+float2(1,0),float2(127.1,311.7)), '
            'dot(i+float2(0,1),float2(127.1,311.7)),dot(i+1,float2(127.1,311.7))))*43758.5453); '
            'float n=lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y); '
            'return Colour.rgb*lerp(.65,1.06,n);',{'UV':uv,'Colour':vertex})
        if role!='dark':
            bump=custom(mel,mat,
                'float2 p=UV*7;float2 fade=1-smoothstep(.15,.65,fwidth(p)); '
                'return normalize(float3(.026*sin(p*6.283185)*fade,1));',{'UV':uv})
            mel.connect_material_property(bump,'',unreal.MaterialProperty.MP_NORMAL)
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    for value,prop in ((core.FINISH[role][0],unreal.MaterialProperty.MP_ROUGHNESS),
                        (core.FINISH[role][1],unreal.MaterialProperty.MP_METALLIC),(.28,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


def kettle(mat,mel,vertex,uv):
    """The cooking tripod's hung kettle: the barn's hammered black iron maps, about 40 cm a tile,
    tinted by the payload's patina and soot (the vertex colour is the finish's albedo; the iron
    base averages 0.06, so it only carries the hammering and pitting)."""
    tile=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
    tile.set_editor_property('const_b',2.4)
    mel.connect_material_expressions(uv,'',tile,'A')
    maps={}
    for channel,sampler in (('base',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                            ('normal',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
                            ('rough',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)):
        sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture',unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/Remaster/T_BlackIron_'+channel))
        sample.set_editor_property('sampler_type',sampler)
        mel.connect_material_expressions(tile,'',sample,'UVs')
        maps[channel]=sample
    color=custom(mel,mat,'return Colour.rgb*Iron.rgb/.06;',{'Colour':vertex,'Iron':maps['base']})
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(maps['normal'],'',unreal.MaterialProperty.MP_NORMAL)
    # Soot and patina dull the iron: its roughness map, lifted.
    lift=mel.create_material_expression(mat,unreal.MaterialExpressionAdd)
    lift.set_editor_property('const_b',.25)
    mel.connect_material_expressions(maps['rough'],'R',lift,'A')
    rough=mel.create_material_expression(mat,unreal.MaterialExpressionSaturate)
    mel.connect_material_expressions(lift,'',rough,'')
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    for value,prop in ((.35,unreal.MaterialProperty.MP_METALLIC),(.28,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


# Bubbles rise through the stew on a 12 cm lattice, one to a cell, each on its own clock: it
# swells as a glossy dome, then pops into a ring that spreads and fades. Pos is centimetres from
# the kit's origin, T seconds. Returns the surface slope (xy) and how much it froths (z).
STEW_BUBBLES=('float2 cell=floor(Pos.xy/12.);float3 b=0;'
    'for(int dx=-1;dx<=1;++dx)for(int dy=-1;dy<=1;++dy){'
    'float2 c=cell+float2(dx,dy);'
    'float h=frac(sin(dot(c,float2(127.1,311.7)))*43758.5453);'
    'float k=frac(sin(dot(c,float2(269.5,183.3)))*43758.5453);'
    'float age=frac(T/(2.2+1.6*k)+h);'
    'float2 d=Pos.xy-(c+.2+.6*float2(h,k))*12.;float l=max(length(d),.01);float2 out2=d/l;'
    'float r=2.8*smoothstep(0.,.8,age)*(.6+.6*h);'
    'if(age<.85){float s=saturate(1.-l/max(r,.01));b.xy+=out2*s*1.2;b.z+=s*s*.5;}'
    'else{float p=(age-.85)/.15;float w=exp(-pow((l-r-3.*p)/.7,2.))*(1.-p);b.xy+=out2*w*.7;b.z+=w*.3;}}'
    'return b;')


def stew(mat,mel,vertex):
    """The cooking tripod's stew, simmering: it heaves slowly, bubbles swell and pop, and it shines
    wet where they froth. Dry (a liquid under the rim); no weather of its own."""
    mat.set_editor_property('tangent_space_normal',False)
    time=mel.create_material_expression(mat,unreal.MaterialExpressionTime)
    world=mel.create_material_expression(mat,unreal.MaterialExpressionWorldPosition)
    origin=mel.create_material_expression(mat,unreal.MaterialExpressionObjectPositionWS)
    local=mel.create_material_expression(mat,unreal.MaterialExpressionSubtract)
    mel.connect_material_expressions(world,'',local,'A')
    mel.connect_material_expressions(origin,'',local,'B')
    bubbles=custom(mel,mat,STEW_BUBBLES,{'Pos':local,'T':time})
    up=mel.create_material_expression(mat,unreal.MaterialExpressionVertexNormalWS)
    normal=custom(mel,mat,'return normalize(N+float3(B.xy,0)*saturate((N.z-.85)/.1));',{'N':up,'B':bubbles})
    mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    color=custom(mel,mat,'return Colour.rgb*(1.+1.2*saturate(B.z));',{'Colour':vertex,'B':bubbles})
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=custom(mel,mat,'return lerp(.38,.12,saturate(B.z)).xxx;',{'B':bubbles})
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    heave=custom(mel,mat,'return float3(0,0,.3*sin(T*1.3+Pos.x*.08)*cos(T*.9+Pos.y*.07));',{'Pos':local,'T':time})
    mel.connect_material_property(heave,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    for value,prop in ((0.,unreal.MaterialProperty.MP_METALLIC),(.5,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


core.source_role=source_role;core.material=material
core.on_table=lambda _source,_tables:0
if __name__=='__main__':
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:core.preview(sys.argv[1])
