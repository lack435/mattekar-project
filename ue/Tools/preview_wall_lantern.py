"""Reversible global wall-lantern replacement for visual review.

Console: py <file> <authored exports>, or restore/refresh/verify.
The two exact setup identities share the same 34 x 38 x 60 cm hanging shell.
Source lights, collision and placement remain authoritative. No lights are added.
"""
import importlib.util
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from preview_bottle_grapes import custom

spec = importlib.util.spec_from_file_location('wall_lantern_core', HERE/'preview_tavern_tableware.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)
core.STATE = '_wall_lantern_audition'
core.TAG = 'WallLanternAudition'
core.ROLES = {0x020001BC: 'wall-lantern', 0x020001BD: 'wall-lantern'}
core.SLOTS = {'wall-lantern': {'surface_0x0800012B', 'surface_0x0800012C', 'surface_0x0800012D'}}
core.FINISH = dict.fromkeys(('iron', 'edge', 'glass', 'fuel', 'flame'))
core.on_table = lambda _source, _tables: 0

NOISE = '''struct Hammer {
 float n(float2 p) {
  float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);
  float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),
   dot(i+float2(1,0),float2(127.1,311.7)),dot(i+float2(0,1),float2(127.1,311.7)),
   dot(i+1,float2(127.1,311.7))))*43758.5453);
  return lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
 }
}; Hammer h;float2 p=UV*Scale;float n=h.n(p);
return float3(n,h.n(p+float2(.06,0))-n,h.n(p+float2(0,.06))-n);'''


def constant(mel, mat, value):
    node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', value)
    return node


def material(role):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    grain = custom(mel, mat, NOISE, {'UV': uv, 'Scale': constant(mel, mat, 32 if role == 'glass' else 1.9)})
    if role in ('iron', 'edge', 'fuel'):
        color = custom(mel, mat,
            'float rust=smoothstep(.64,.85,Grain.x); '
            'return Colour.rgb*.22*lerp(.72,1.08,Grain.x)+float3(.007,.002,.0005)*rust;',
            {'Colour': vertex, 'Grain': grain})
        mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
        normal = custom(mel, mat, 'return normalize(float3(-Grain.yz*.38,1));', {'Grain': grain})
        mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
        rough = custom(mel, mat, 'return saturate(Rough+(Grain.x-.5)*.2).xxx;',
                       {'Grain': grain, 'Rough': constant(mel, mat, .72 if role == 'iron' else .5 if role == 'edge' else .96)})
        mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
        mel.connect_material_property(constant(mel, mat, .72 if role != 'fuel' else 0), '', unreal.MaterialProperty.MP_METALLIC)
        mel.connect_material_property(constant(mel, mat, .3), '', unreal.MaterialProperty.MP_SPECULAR)
    else:
        exposure = mel.create_material_expression(mat, unreal.MaterialExpressionEyeAdaptationInverse)
        glow = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        glow.set_editor_property('parameter_name', 'LampGlow')
        glow.set_editor_property('default_value', 1)
        glow.set_editor_property('use_custom_primitive_data', True)
        glow.set_editor_property('primitive_data_index', 0)
        # Bright panes lose visible modulation in the tone mapper. Expand the
        # response to the real light sample, preserving its timing and phase.
        glow_response = custom(mel, mat, 'return (1.2*Glow*Glow).xxx;', {'Glow': glow})
        if role == 'glass':
            mat.set_editor_property('two_sided', True)
            mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
            mat.set_editor_property('translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE)
            # The glow is light leaving the pane, so it must reach the frame at full strength
            # (#2997). Translucent blending multiplies the whole pixel by the pane opacity, so
            # the glow is divided by it here; the lit glass keeps that scaling exactly.
            # (AlphaComposite would leave the lit surface unscaled too, and a Specular input
            # cannot premultiply UE's F90 grazing term.) At full strength the night panes
            # clipped white under the #2970 glow gain, so the pool is halved: lit glass that
            # catches a little thresholded bloom.
            glow_code = (
                'float edge=1-smoothstep(0,.12,min(UV.x,1-UV.x));'
                'float soot=smoothstep(.70,1,UV.y);'
                'float pool=exp(-pow((UV.y-.43)*2.3,2));'
                'return float3(1,.63,.27)*(.55+1.8*pool)*(1-.35*edge)*(1-.55*soot)*'
                'lerp(.94,1.04,Grain.x)*Glow*Exposure/Opacity.x;')
            color = custom(mel, mat, 'return Colour.rgb*.12;', {'Colour': vertex})
            # Never below .08, so the divided glow stays bounded.
            opacity = custom(mel, mat,
                'float edge=1-smoothstep(0,.06,min(UV.x,1-UV.x));'
                'return (.08+.04*Grain.x+.12*edge+.14*smoothstep(.75,1,UV.y)).xxx;',
                {'UV': uv, 'Grain': grain})
            mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
            mel.connect_material_property(opacity, '', unreal.MaterialProperty.MP_OPACITY)
            mel.connect_material_property(constant(mel, mat, .18), '', unreal.MaterialProperty.MP_ROUGHNESS)
        else:
            mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
            mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
            glow_code = (
                'float radial=pow(saturate(dot(Normal,View)),2.2);'
                'float h=saturate((UV.y+44.2)/17.2);'
                'float taper=smoothstep(0,.16,h)*(1-smoothstep(.45,1,h));'
                'return lerp(float3(1,.28,.035),float3(1,.85,.52),radial)*'
                'radial*taper*12*Glow*Exposure;')
        inputs = {'UV': uv, 'Grain': grain, 'Glow': glow_response, 'Exposure': exposure}
        if role == 'glass':
            inputs['Opacity'] = opacity
        if role == 'flame':
            inputs['Normal'] = mel.create_material_expression(mat, unreal.MaterialExpressionPixelNormalWS)
            inputs['View'] = mel.create_material_expression(mat, unreal.MaterialExpressionCameraVectorWS)
        emission = custom(mel, mat, glow_code, inputs)
        mel.connect_material_property(emission, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(mat)
    return mat


geometry_restore = core.restore


def restore():
    state = getattr(unreal, core.STATE, None)
    if state and state.get('light_tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['light_tick'])
    geometry_restore()


def preview(directory):
    core.preview(directory)
    state = getattr(unreal, core.STATE)
    state['light_tick'] = None
    def update(_):
        # Sample after each world frame, with no independent timer or wave.
        # Holding a 100 ms sample made the glass lag the faster light shimmer.
        for pair in state['pairs'].values():
            if not core.valid(pair['source']): continue
            lights = pair['source'].get_owner().get_components_by_class(unreal.PointLightComponent)
            intensity = max((c.get_editor_property('intensity') for c in lights
                             if c.is_visible() and not c.get_editor_property('hidden_in_game')), default=0)
            # Fixture illumination exists in Classic Effects too; follow its
            # actual source light instead of imposing an unrelated FX gate.
            # Do not cap peaks: that flattens flicker on brighter fixtures.
            glow = max(0, intensity/360)
            for c in pair['clones']:
                if not core.valid(c): continue
                tags = list(c.component_tags)
                if 'MattekarLampGlow' not in [str(tag) for tag in tags]:
                    c.set_editor_property('component_tags', tags + ['MattekarLampGlow'])
                # Like the source housing, a small cage must not occlude its own lamp.
                c.set_cast_shadow(False)
                c.set_custom_primitive_data_float(0, glow)
    state['light_tick'] = unreal.register_slate_post_tick_callback(update)
    try: update(0)
    except Exception:
        restore()
        raise
    print('WALL_LANTERN_READY source lights retained; shared identity routing; no additional collision')


core.material = material
core.restore = restore
if __name__ == '__main__':
    if sys.argv[1:] == ['restore']: restore()
    elif sys.argv[1:] == ['refresh']: core.refresh_geometry()
    elif sys.argv[1:] == ['verify']: core.verify()
    else: preview(sys.argv[1])
