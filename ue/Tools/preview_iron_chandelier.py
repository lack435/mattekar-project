"""Global reversible hexagonal torch chandelier geometry audition.

Console: py <file> <authored exports>, or restore/refresh/verify.
Exact setup/GfxObj placement matching; lights and flame components stay owned
by the original source. Local material overrides narrow and soften its flames.
This preview adds no lights or particle emitters.
"""
import importlib.util
from pathlib import Path
import sys
import time
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_bottle_grapes import custom
from glow_gain_graph import connect_emission
spec=importlib.util.spec_from_file_location('chandelier_preview_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_iron_chandelier_audition';core.TAG='IronChandelierAudition'
core.ROLES={0x02000081:'hex-chandelier',0x01000622:'hex-chandelier'}
core.SLOTS={'hex-chandelier':{'surface_0x08000384','surface_0x0800045D','surface_0x0800045E','surface_0x08000DBE'}}
core.FINISH={'iron':(.94,.08),'chain':(.94,.08),'edge':(.9,.16),'wood':(.85,0),'fuel':(.97,0),
             'brace':(.82,.35),'fitting':(.61,.5)}

NOISE='''struct Surface {
 float n(float2 p) {
  float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);
  float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),
   dot(i+float2(1,0),float2(127.1,311.7)),dot(i+float2(0,1),float2(127.1,311.7)),
   dot(i+1,float2(127.1,311.7))))*43758.5453);
  return lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
 }
}; Surface s;float2 p=UV*.7;float n=s.n(p);
return float3(n,s.n(p+float2(.12,0))-n,s.n(p+float2(0,.12))-n);'''


def material(role):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    grain=custom(mel,mat,NOISE,{'UV':uv})
    if role=='wood':
        root='/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_'
        sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture',unreal.load_asset(root+'base'))
        mel.connect_material_expressions(uv,'',sample,'UVs')
        color=custom(mel,mat,
            'float grey=dot(Oak.rgb,float3(.2126,.7152,.0722)); '
            'float3 grain=lerp(grey.xxx,Oak.rgb,.7); '
            'return min(pow(max(grain,.0001),.85)*float3(1.8,1.65,1.4),.7)*Colour.rgb;',
            {'Oak':sample,'Colour':vertex})
        normalmap=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        normalmap.set_editor_property('texture',unreal.load_asset(root+'normal'))
        normalmap.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        mel.connect_material_expressions(uv,'',normalmap,'UVs')
        normal=custom(mel,mat,'return normalize(float3((Encoded.xy*2-1)*.22,max(.2,Encoded.z*2-1)));',{'Encoded':normalmap})
    else:
        scale=.32 if role in ('brace','fitting') else .14 if role in ('iron','chain','edge') else 1
        color=custom(mel,mat,f'return Colour.rgb*{scale}*lerp(.7,1.12,Grain.x);',{'Colour':vertex,'Grain':grain})
        normal=custom(mel,mat,'return normalize(float3(-Grain.yz*.1,1));',{'Grain':grain})
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    rough=custom(mel,mat,f'return saturate({core.FINISH[role][0]}+(Grain.x-.5)*.16).xxx;',{'Grain':grain})
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    for value,prop in ((core.FINISH[role][1],unreal.MaterialProperty.MP_METALLIC),(.045,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value);mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


def flame_material(texture=None):
    """Reuse the player's live flame texture, with a narrower, softer transfer.

    No retail pixels are copied into an authored asset. Particle simulation,
    billboarding, life opacity and the six existing anchors stay authoritative.
    """
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    narrow=custom(mel,mat,'return float2((UV.x-.5)/.56+.5,1-UV.y);',{'UV':uv})
    narrow.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSampleParameter2D)
    sample.set_editor_property('parameter_name','BaseColor')
    sample.set_editor_property('texture',texture or unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture'))
    mel.connect_material_expressions(narrow,'',sample,'UVs')
    life=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
    life.set_editor_property('parameter_name','ParticleOpacity')
    life.set_editor_property('default_value',1)
    life.set_editor_property('use_custom_primitive_data',True)
    life.set_editor_property('primitive_data_index',2)
    exposure=mel.create_material_expression(mat,unreal.MaterialExpressionEyeAdaptationInverse)
    color=custom(mel,mat,
        'float inside=step(0,UV.x)*step(UV.x,1)*step(0,UV.y)*step(UV.y,1); '
        'return Flame.rgb*Flame.a*float3(1,.8,.4)*1.7*pow(saturate(Life),1.6)*inside*Exposure;',
        {'Flame':sample,'UV':narrow,'Life':life,'Exposure':exposure})
    mel.connect_material_expressions(sample,'RGBA',color,'Flame')
    connect_emission(mat,color)  # follows the night glow gain (#2998)
    alpha=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    alpha.set_editor_property('r',1)
    mel.connect_material_property(alpha,'',unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(mat)
    return mat


_restore_geometry=core.restore


def restore():
    state=getattr(unreal,core.STATE,None)
    fx=state.get('flames') if state else None
    if fx:
        unreal.unregister_slate_post_tick_callback(fx['tick'])
        for c,original,_override in fx['parts'].values():
            if core.valid(c):c.set_material(0,original)
    _restore_geometry()


def preview(directory):
    core.preview(directory)
    state=getattr(unreal,core.STATE)
    fx=dict(parts={},materials={},tick=None,last_scan=0)
    state['flames']=fx
    rendition=core.rendition_subsystem()
    def tick(_):
        enabled=core.remastered(rendition)
        if time.monotonic()-fx['last_scan']>=1:
            fx['last_scan']=time.monotonic()
            for pair in state['pairs'].values():
                if not core.valid(pair['source']):continue
                for c in pair['source'].get_owner().get_components_by_class(unreal.AcParticlePrimitive):
                    key=c.get_path_name()
                    if key in fx['parts'] or not c.static_mesh:continue
                    if set(map(str,c.get_material_slot_names()))!={'surface_0x08000143'}:continue
                    original=c.get_material(0)
                    texture=original.get_texture_parameter_value('BaseColor')
                    if not texture:continue
                    name=texture.get_path_name()
                    if name not in fx['materials']:fx['materials'][name]=flame_material(texture)
                    fx['parts'][key]=[c,original,fx['materials'][name]]
        for key,entry in list(fx['parts'].items()):
            c,original,override=entry
            if not core.valid(c):del fx['parts'][key];continue
            current=c.get_material(0)
            # The native presenter can switch its full/fading MID on recycling.
            if current!=override:entry[1]=original=current
            target=override if enabled else original
            if current!=target:c.set_material(0,target)
    fx['tick']=unreal.register_slate_post_tick_callback(tick)
    try:tick(0)
    except Exception:restore();raise
    print('CHANDELIER_FLAME_READY',len(fx['parts']),'source particles; width .56, soft orange emission')


core.material=material
core.on_table=lambda _source,_tables:0
core.restore=restore
if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:preview(sys.argv[1])
