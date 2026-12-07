"""Build M_AcFireChar: the char a loose fire lays on what it burns on (#3657).

The game sets fires straight on a bench, a crate, an anvil, a tent's floor or roof. The kit's fire
burns there (UAcFireplaceFireComponent's loose fires), and this overlay, a second translucent pass
over the burning thing's own materials as fire's M_AcWeaponFireCoal is over a weapon's, chars it
round each fire: the wood blackened, alligatored char cracks glowing ember red to orange and
pulsing unevenly, hottest under the flames, a ragged scorched rim outside the char.

The component drives a dynamic instance on each burning mesh: HookCount (scalar) and Hook0..15
(vectors: each fire in the mesh's own space scaled to cm, with how far it chars in A), and
LocalScale (scalar: the mesh's scale, so its own space reads in cm). Intensity (scalar, 0..1)
fades it. Unlit translucent with exposure-compensated glow, so the embers read the same in a
lit tent and at night; the char itself is a darkening, so it takes the scene's light.

Run in the editor with PIE stopped: py ue/Tools/build_fire_char.py
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions, require_no_play_session  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Effects/Fire'
NAME = 'M_AcFireChar'
HOOKS = 16

CODE = '''
struct CharNoise
{
    float Hash(float3 p)
    {
        return frac(sin(dot(p, float3(127.1, 311.7, 74.7))) * 43758.5453);
    }
    float Noise(float3 p)
    {
        float3 i = floor(p);
        float3 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        float a = lerp(lerp(Hash(i), Hash(i + float3(1, 0, 0)), f.x),
                       lerp(Hash(i + float3(0, 1, 0)), Hash(i + float3(1, 1, 0)), f.x), f.y);
        float b = lerp(lerp(Hash(i + float3(0, 0, 1)), Hash(i + float3(1, 0, 1)), f.x),
                       lerp(Hash(i + float3(0, 1, 1)), Hash(i + float3(1, 1, 1)), f.x), f.y);
        return lerp(a, b, f.z);
    }
};
CharNoise n;
// The mesh's own space in centimetres, whatever its scale (a tent's floor is authored in metres).
float3 P = Local * LocalScale;
float4 hooks[16] = {Hook0, Hook1, Hook2, Hook3, Hook4, Hook5, Hook6, Hook7,
                    Hook8, Hook9, Hook10, Hook11, Hook12, Hook13, Hook14, Hook15};
// The nearest fire, as a share of how far it chars: 0 under it, 1 at the char's edge.
float nearest = 1.0e6;
float seed = 0.0;
for (int i = 0; i < 16; ++i)
{
    if (i < HookCount)
    {
        float share = length(P - hooks[i].xyz) / max(hooks[i].w, 1.0);
        if (share < nearest)
        {
            nearest = share;
            seed = float(i) * 1.7;
        }
    }
}
// A ragged edge: how far the char has crept wanders round the fire.
float wander = n.Noise(P * 0.045 + seed);
float reach = nearest + (wander - 0.5) * 0.4;
float charred = 1.0 - smoothstep(0.6, 1.0, reach);
float scorch = (1.0 - smoothstep(0.95, 1.45, reach)) * (1.0 - charred);
float core = 1.0 - smoothstep(0.1, 0.75, reach);
// Alligatored char: two scales of ridged noise in the mesh's own space, so the cracks hold still.
// The space is turned off its axes and warped, or a flat floor's cracks line up in a grid.
float3x3 Turn = float3x3(0.00, 0.80, 0.60, -0.80, 0.36, -0.48, -0.60, -0.48, 0.64);
float3 Q = mul(Turn, P);
Q += (float3(n.Noise(Q * 0.03 + 7.1), n.Noise(Q * 0.03 + 3.7), n.Noise(Q * 0.03 + 5.3)) - 0.5) * 22.0;
float coarse = 1.0 - abs(2.0 * n.Noise(Q * 0.07 + seed) - 1.0);
float fine = 1.0 - abs(2.0 * n.Noise(mul(Turn, Q) * 0.17 + seed * 2.3) - 1.0);
float crack = pow(saturate(max(coarse, fine * 0.85)), 7.0);
// The cracks breathe slowly and unevenly, each patch on its own beat.
float pulse = 0.7 + 0.18 * sin(Time * 1.7 + seed * 2.3 + wander * 6.0) + 0.12 * sin(Time * 4.3 + seed * 5.1 + wander * 3.0);
float3 ember = lerp(float3(0.45, 0.025, 0.0), float3(1.0, 0.32, 0.04), saturate(core * 1.2));
// The cracks glow under the flames and die out toward the char's rim.
float glow = charred * crack * lerp(0.06, 1.0, core) * pulse;
// Only the heart of the char, under the flames, keeps a faint red heat between the cracks.
float3 colour = ember * glow * 1.8 + float3(0.3, 0.02, 0.0) * pow(core, 3.0) * charred * 0.05 * pulse;
float opacity = saturate(charred * 0.85 + scorch * 0.45 + glow) * saturate(Intensity);
return float4(colour, opacity);
'''


def build():
    require_no_play_session('build_fire_char.py')
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(f'{ROOT}/{NAME}')
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    clear_expressions(material)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    # Two-sided: some floors are planes drawn from their back (the burning tent's).
    material.set_editor_property('two_sided', True)

    node = edit.create_material_expression(material, unreal.MaterialExpressionCustom)
    node.set_editor_property('description', 'Char and ember cracks round each fire on the burning mesh')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    names = ['Local', 'LocalScale', 'Time', 'Intensity', 'HookCount'] + [f'Hook{i}' for i in range(HOOKS)]
    inputs = []
    for name in names:
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', CODE)

    def parameter(kind, name, default):
        expression = edit.create_material_expression(material, kind)
        expression.set_editor_property('parameter_name', name)
        expression.set_editor_property('default_value', default)
        return expression

    sources = {
        'Local': edit.create_material_expression(material, unreal.MaterialExpressionLocalPosition),
        'Time': edit.create_material_expression(material, unreal.MaterialExpressionTime),
        'LocalScale': parameter(unreal.MaterialExpressionScalarParameter, 'LocalScale', 1.0),
        'Intensity': parameter(unreal.MaterialExpressionScalarParameter, 'Intensity', 1.0),
        'HookCount': parameter(unreal.MaterialExpressionScalarParameter, 'HookCount', 0.0),
    }
    for i in range(HOOKS):
        sources[f'Hook{i}'] = parameter(unreal.MaterialExpressionVectorParameter, f'Hook{i}', unreal.LinearColor(0, 0, 0, 1))
    for name in names:
        # A hook's reach rides in its vector's alpha, so connect the whole RGBA.
        output = 'RGBA' if name.startswith('Hook') and name != 'HookCount' else ''
        if not edit.connect_material_expressions(sources[name], output, node, name):
            raise RuntimeError('could not connect ' + name)

    rgb = edit.create_material_expression(material, unreal.MaterialExpressionComponentMask)
    for channel, keep in zip('RGBA', (True, True, True, False)):
        rgb.set_editor_property(channel, keep)
    alpha = edit.create_material_expression(material, unreal.MaterialExpressionComponentMask)
    for channel, keep in zip('RGBA', (False, False, False, True)):
        alpha.set_editor_property(channel, keep)
    edit.connect_material_expressions(node, '', rgb, '')
    edit.connect_material_expressions(node, '', alpha, '')
    exposure = edit.create_material_expression(material, unreal.MaterialExpressionEyeAdaptationInverse)
    edit.connect_material_expressions(rgb, '', exposure, 'LightValueInput')
    if not (edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR) and
            edit.connect_material_property(alpha, '', unreal.MaterialProperty.MP_OPACITY)):
        raise RuntimeError('could not connect the char outputs')
    edit.layout_material_expressions(material)
    edit.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('could not save ' + NAME)
    print('FIRE_CHAR_MATERIAL_SAVED', material.get_path_name())


if __name__ == '__main__':
    build()
