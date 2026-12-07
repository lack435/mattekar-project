"""Procedural mineral staining for the reused Remastered geyser crown."""
import os
import sys
import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_graph_edit import clear_expressions

COLOR = r"""
// Object-space deposits stay attached to every instanced crown through rebases.
float3 q = Local * 0.045;
float n = 0;
float amplitude = 0.57;
for (int octave = 0; octave < 4; ++octave)
{
    float3 cell = floor(q);
    float3 f = frac(q); f = f*f*(3-2*f);
    float layer[2];
    for (int z = 0; z < 2; ++z)
    {
        float3 p = cell + float3(0,0,z);
        float4 h = frac(sin(float4(dot(p,float3(127.1,311.7,74.7)),
            dot(p+float3(1,0,0),float3(127.1,311.7,74.7)),
            dot(p+float3(0,1,0),float3(127.1,311.7,74.7)),
            dot(p+float3(1,1,0),float3(127.1,311.7,74.7))))*43758.5453);
        layer[z] = lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
    }
    n += amplitude * lerp(layer[0],layer[1],f.z);
    q = q*2.09 + 11.3;
    amplitude *= 0.5;
}
float height = smoothstep(-3,19,Local.z + (n-0.5)*15);
float deposit = height * smoothstep(0.22,0.65,n);
float vent = 1-smoothstep(35,145,length(Local.xy));
float stain = vent * smoothstep(0.38,0.70,n) * height;
float3 rock = float3(0.045,0.041,0.032);
float3 crust = float3(0.22,0.205,0.16);
float3 ochre = float3(0.19,0.17,0.07);
return lerp(lerp(rock,crust,deposit),ochre,stain*0.72) * lerp(0.8,1.1,n);
"""


def build(save=True):
    from build_runtime_content_base import expression, connect
    import surface_weather_graph as weather
    folder = '/Game/Mattekar/RuntimeContent'
    name = 'M_AcGeyserMineralSurface'
    mel = unreal.MaterialEditingLibrary
    mat = unreal.load_asset(f'{folder}/{name}')
    if mat is None:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, folder, unreal.Material, unreal.MaterialFactoryNew())
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialProperty.MP_ROUGHNESS,
                 unreal.MaterialProperty.MP_SPECULAR, unreal.MaterialProperty.MP_NORMAL):
        mel.disconnect_material_property(mat, prop)
    clear_expressions(mat)
    local = expression(mat, unreal.MaterialExpressionPreSkinnedPosition, -900, 0)
    interpolated = expression(mat, unreal.MaterialExpressionVertexInterpolator, -700, 0)
    connect(mel, local, '', interpolated, '')
    color = expression(mat, unreal.MaterialExpressionCustom, -450, 0)
    entry = unreal.CustomInput()
    entry.set_editor_property('input_name', 'Local')
    color.set_editor_property('inputs', [entry])
    color.set_editor_property('code', COLOR)
    color.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    connect(mel, interpolated, '', color, 'Local')
    rough = expression(mat, unreal.MaterialExpressionConstant, -450, 150)
    rough.set_editor_property('r', 0.86)
    spec = expression(mat, unreal.MaterialExpressionConstant, -450, 250)
    spec.set_editor_property('r', 0.22)
    weather.compose_wet_only(mat, color, '', f'{folder}/MF_AcSurfaceWeather',
                            f'{folder}/MPC_AcWorld', f'{folder}/T_AcCoverageDefault',
                            allow_snow=False, dry_roughness_source=rough, dry_specular_source=spec)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel.recompile_material(mat)
    if save and not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Save geyser mineral material outside PIE')
    unreal.log('GEYSER_MINERAL_BUILT')
    return mat


if __name__ == '__main__':
    build()
