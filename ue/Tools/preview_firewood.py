"""World-wide original firewood audition, using the shared prop preview owner.

Console: py <file> <firewood exports>, or restore/refresh/verify.
Only source asset identities select replacements. No room or coordinate filter.
"""
import importlib.util
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_bottle_grapes import custom

# A separate module namespace gives the log study its own state, callbacks and
# material functions while sharing the already exercised prop placement code.
spec=importlib.util.spec_from_file_location('firewood_preview_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_firewood_audition'
core.TAG='FirewoodAudition'
core.ROLES={0x02000109:'loose-log',0x01000692:'loose-log',
            0x0200010A:'log-stack',0x01000695:'log-stack'}
core.SLOTS={role:{'surface_0x080011DD'} for role in ('loose-log','log-stack')}
core.FINISH={'bark':(.9,0),'endgrain':(.83,0),'split':(.97,0)}
DIRECTORY=None

NOISE='''
struct Grain {
 float n(float2 p) {
  float2 i=floor(p), f=frac(p); f=f*f*(3-2*f);
  float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),
   dot(i+float2(1,0),float2(127.1,311.7)),
   dot(i+float2(0,1),float2(127.1,311.7)),
   dot(i+1,float2(127.1,311.7))))*43758.5453);
  return lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
 }
}; Grain g;
'''


def material(role, textures=None):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    inputs={'Colour':vertex,'UV':uv}
    if role=='bark':
        world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
        coords=custom(mel,mat,'return UV/float2(60,90);',{'UV':uv})
        coords.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        for channel,prop in (('base',unreal.MaterialProperty.MP_BASE_COLOR),
                              ('normal',unreal.MaterialProperty.MP_NORMAL),
                              ('roughness',unreal.MaterialProperty.MP_ROUGHNESS)):
            tex=textures[channel] if textures else unreal.RenderingLibrary.import_file_as_texture2d(world,str(DIRECTORY/('bark-'+channel+'.png')))
            if not tex:raise RuntimeError('Missing firewood bark '+channel)
            if channel!='base':tex.set_editor_property('srgb',False)
            sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
            sample.set_editor_property('texture',tex)
            sample.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
                                       if channel=='base' else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            mel.connect_material_expressions(coords,'',sample,'UVs')
            value=sample
            if channel=='base':
                value=custom(mel,mat,'return Bark.rgb*clamp(Colour.r/.115,.82,1.08);',{'Bark':sample,'Colour':vertex})
            elif channel=='normal':
                value=custom(mel,mat,'return normalize(Encoded.xyz*2-1);',{'Encoded':sample})
            mel.connect_material_property(value,'',prop)
        mel.recompile_material(mat)
        return mat
    elif role=='endgrain':
        code=NOISE+'''float2 q=UV-float2(.07,-.04);
         float r=length(q*float2(1,.94));
         float phase=r*68+g.n(q*9)*1.6+sin(atan2(q.y,q.x)*5)*.16;
         float ringline=pow(.5+.5*sin(phase),12);
         float fade=1-smoothstep(.6,2.0,fwidth(phase));
         float grain=lerp(.88,1.10,g.n(q*40));
         return Colour.rgb*grain*(1-.24*ringline*fade)*lerp(.78,1,saturate(r*2.8));'''
    else:code='return Colour.rgb;'
    color=custom(mel,mat,code,inputs)
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    for value,prop in ((core.FINISH[role][0],unreal.MaterialProperty.MP_ROUGHNESS),
                       (.22,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


core.material=material


def ground_offset(source,_tables):
    """Close only small measured gaps to the visible support, anywhere in-world."""
    box=source.static_mesh.get_bounding_box()
    point=unreal.Vector((box.min.x+box.max.x)*.5,(box.min.y+box.max.y)*.5,box.min.z)
    bottom=unreal.MathLibrary.transform_location(source.get_world_transform(),point)
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    hit=unreal.SystemLibrary.line_trace_single(world,
        unreal.Vector(bottom.x,bottom.y,bottom.z+.75),
        unreal.Vector(bottom.x,bottom.y,bottom.z-6),unreal.TraceTypeQuery.ECC_CAMERA,
        True,[source.get_owner()],unreal.DrawDebugTrace.NONE,True)
    if not hit:return 0
    result=hit.to_tuple()
    if not result[0] or result[1] or result[7].z<.75:return 0
    offset=result[4].z+.20-bottom.z
    return offset if -6<=offset<=0 else 0


core.on_table=ground_offset
if __name__=='__main__':
    state=getattr(unreal,core.STATE,None)
    DIRECTORY=Path(state['source']) if state else None
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:
        DIRECTORY=Path(sys.argv[1]).resolve()
        core.preview(DIRECTORY)
