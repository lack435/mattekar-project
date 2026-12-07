"""Code-authored Remastered geyser shading; no source texture replacement."""
import os
import sys
import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_graph_edit import clear_expressions


SHAPE = r"""
// Advected value noise breaks a soft envelope into connected wisps. The
// envelope is exactly zero before the quad boundary, at every noise phase.
// Hardware Gfx 0x01000FC3 is an untextured XZ card, bounds
// (-70,0,-70)..(75,0,70) cm. Its source UVs are not a usable shape domain.
float2 p = float2((Local.x - 2.5)/72.5, Local.z/70.0);
float phase = Clock * 0.65 + Seed * 19.0;
float2 q = p * float2(3.8, 2.5) + float2(Seed * 7, -phase);
float n = 0;
float amp = 0.57;
for (int octave = 0; octave < 3; ++octave)
{
    float2 cell = floor(q);
    float2 f = frac(q);
    f = f*f*(3-2*f);
    float4 h = frac(sin(float4(dot(cell,float2(127.1,311.7)),
        dot(cell+float2(1,0),float2(127.1,311.7)),
        dot(cell+float2(0,1),float2(127.1,311.7)),
        dot(cell+1,float2(127.1,311.7)))) * 43758.5453);
    n += amp * lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y);
    q = q * 2.07 + 13.4;
    amp *= 0.5;
}
float curl = sin(p.y*5 + phase)*0.07 + sin(p.y*9-phase*0.6)*0.035;
float width = lerp(0.62, 0.90, Mist);
float radius = length(float2((p.x+curl)/width,p.y/0.94));
float envelope = 1-smoothstep(0.40,0.98,radius);
float wisps = smoothstep(0.23,0.78,n + (1-radius)*0.18);
float edge = (1-smoothstep(0.84,0.99,abs(p.x))) *
    (1-smoothstep(0.84,0.99,abs(p.y)));
return saturate(envelope * wisps * edge * lerp(0.48,0.23,Mist));
"""


def build(save=True):
    from build_runtime_content_base import expression, scalar, connect, connect_property
    name = "M_AcRemasteredGeyser"
    folder = "/Game/Mattekar/RuntimeContent"
    mat = unreal.load_asset(f"{folder}/{name}")
    mel = unreal.MaterialEditingLibrary
    if mat is None:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, folder, unreal.Material, unreal.MaterialFactoryNew())
    else:
        clear_expressions(mat)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    local = expression(mat, unreal.MaterialExpressionPreSkinnedPosition, -950, 0)
    uv = expression(mat, unreal.MaterialExpressionVertexInterpolator, -700, 0)
    connect(mel, local, "", uv, "")
    clock = expression(mat, unreal.MaterialExpressionTime, -700, 100)
    seed = scalar(mat, "GeyserSeed", 0.0, -700, 200)
    seed.set_editor_property("use_custom_primitive_data", True)
    seed.set_editor_property("primitive_data_index", 3)
    mist = scalar(mat, "GeyserMist", 0.0, -700, 300)
    mist.set_editor_property("use_custom_primitive_data", True)
    mist.set_editor_property("primitive_data_index", 4)
    shape = expression(mat, unreal.MaterialExpressionCustom, -350, 0)
    shape.set_editor_property("code", SHAPE)
    shape.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    inputs = []
    for input_name in ("Local", "Clock", "Seed", "Mist"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", input_name)
        inputs.append(entry)
    shape.set_editor_property("inputs", inputs)
    for n, node in (("Local", uv), ("Clock", clock), ("Seed", seed), ("Mist", mist)):
        connect(mel, node, "", shape, n)
    alpha = scalar(mat, "ParticleOpacity", 1.0, -350, 250)
    alpha.set_editor_property("use_custom_primitive_data", True)
    alpha.set_editor_property("primitive_data_index", 2)
    opacity = expression(mat, unreal.MaterialExpressionMultiply, -100, 0)
    connect(mel, shape, "", opacity, "A")
    connect(mel, alpha, "", opacity, "B")
    fade = expression(mat, unreal.MaterialExpressionDepthFade, 100, 0)
    fade.set_editor_property("fade_distance_default", 80.0)
    connect(mel, opacity, "", fade, "Opacity")
    connect_property(mel, fade, "", unreal.MaterialProperty.MP_OPACITY)
    color = expression(mat, unreal.MaterialExpressionConstant3Vector, -300, -200)
    color.set_editor_property("constant", unreal.LinearColor(0.58, 0.64, 0.68))
    exposure = expression(mat, unreal.MaterialExpressionEyeAdaptationInverse, -300, -300)
    exposed = expression(mat, unreal.MaterialExpressionMultiply, 0, -200)
    connect(mel, color, "", exposed, "A")
    connect(mel, exposure, "", exposed, "B")
    connect_property(mel, exposed, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(mat)
    if save and not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError("Could not save geyser material; build outside PIE")
    unreal.log("REMASTERED_GEYSER_MATERIAL_BUILT")


if __name__ == "__main__":
    build()
