"""Surface-weather + snow material builders for the AC->UE importer (domain module of
import_assets.py). Verbatim code motion out of import_assets.py; shares helpers/constants
via import_assets_materials."""
import os
import sys
_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import unreal
from import_assets_materials import (
    RUNTIME_CONTENT_ROOT,
    WATER_MF_DEEP_COLOR_FACTOR,
    _coverage_default_texture,
    _expr,
    _fresh_material,
)
from material_graph_edit import FunctionInterface
import precision_field

# P6C: surface snow must remain a layer over authored materials rather than converging to a
# replacement-white material. Ultra still gets a stronger tint because its separate masked shell
# supplies real depth, but both paths retain enough source albedo for texture identity to survive.
SURFACE_SNOW_COLOR_BLEND = 0.12

SURFACE_SNOW_DISPLACED_COLOR_BLEND = 0.28

# The same value scales VisualShell and ends its SmoothStep, so the resulting opacity is the
# normalized bank coverage (with live track cuts) while keeping the generated graph tunable here.
SNOW_SHELL_OPACITY_FEATHER = 0.55

def build_surface_weather_mf(tools, weather_mpc_obj, world_mpc_obj=None, mf_path=RUNTIME_CONTENT_ROOT,
                             mf_name="MF_AcSurfaceWeather"):
    """ADR 0016: the shared surface-response material function, composed into every lit response
    master (terrain now; palette/override in P3) so they share ONE implementation and one set of
    parameter names. Samples MPC_AcWeather.Wetness/RainIntensity/Wind and, at Wetness=0 and
    RainIntensity=0, is a mathematical no-op (dry is identical to the current look). Inputs:
    BaseColor (v3), Roughness (s), SkyOpen (s), WaterMask (s), CollectionMask (s). Outputs:
    BaseColor, Roughness, Specular, Normal. Wet surfaces darken, smooth toward glossy, and gain a
    little specular (AC's
    dry world has none); live rain adds world-anchored, wind-advected normals to puddles and water.
    PuddleAffinity comes from stable DAT terrain/material response metadata: zero drains to a damp
    finish while one forms standing water readily.

    P1 (baked coverage): SkyOpen gates the whole effect -- effective wetness = Wetness * SkyOpen, so
    ground under a roof/overhang (SkyOpen=0) stays fully dry even in a downpour. SkyOpen is a REQUIRED
    input (no preview default): a master that composes this function must wire it (the terrain master
    feeds the coverage SDF; a future master with no coverage wires a constant 1.0). Leaving it
    unconnected is a loud compile error, never a silent always-dry (or always-covered) surface.

    Puddle noise is anchored to ABSOLUTE AC world XY (precision_field.add_world_position_cm) so
    puddles stay fixed in the world across world-origin rebases -- the P0 version sampled the raw
    origin-relative WorldPosition and the puddles swam on every rebase (world_mpc_obj carries the
    MPC_AcWorld collection; absent -> falls back to raw WorldPosition, the pre-P1 behaviour)."""
    obj = f"{mf_path}/{mf_name}.{mf_name}"
    MEL = unreal.MaterialEditingLibrary
    # Rebuilt in place: its callers bind each pin to the saved input and output nodes, and the
    # pipeline does not rebuild every caller (#3984).
    mf = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if mf is None:
        mf = tools.create_asset(mf_name, mf_path, unreal.MaterialFunction,
                                unreal.MaterialFunctionFactoryNew())
    if mf is None:
        unreal.log_warning("[import_assets] MF_AcSurfaceWeather creation failed")
        return None
    interface = FunctionInterface(mf)

    def fx(cls, x, y):
        return MEL.create_material_expression_in_function(mf, cls, x, y)

    # Inputs. Both are always connected by the composing master, so no preview default is needed
    # (the standalone function preview simply uses zero).
    in_color = interface.input("BaseColor", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -760, -120)
    in_rough = interface.input("Roughness", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 120)
    # SkyOpen: 1 = open to the sky (wets normally), 0 = under a roof/overhang (stays dry). REQUIRED --
    # no preview default, so a composing master that forgets to wire it fails to compile loudly rather
    # than silently defaulting to always-dry (preview zero) or always-wet. The terrain master feeds the
    # coverage SDF here; P0-era callers wire a constant 1.0 for identical wet-everywhere behaviour.
    in_sky = interface.input("SkyOpen", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 240)
    # Terrain type 0x10 reaches this required mask through the splat weights. Non-terrain
    # callers wire 0: they can puddle on upward faces but are never treated as an AC water body.
    in_water = interface.input("WaterMask", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 320)
    # Terrain enables standing-water puddles and the shared impact-ring normal. P3 non-terrain
    # masters wire zero: buildings, characters, armor, and override textures receive only the
    # coherent damp darken/gloss response (and the dissolve variant remains wetness-only).
    in_puddle = interface.input("PuddleStrength", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 390)
    in_affinity = interface.input("PuddleAffinity", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 410)
    in_response = interface.input("ResponseStrength", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 430)
    in_snow = interface.input("SnowDepth", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 470)
    # Generated terrain supplies a deterministic local-depression mask through vertex color R.
    # Imported/legacy terrain masters wire one so this additive input cannot suppress their response.
    in_collection = interface.input("CollectionMask", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 510)
    # Generated terrain carries continuous shared-vertex pooling eligibility in vertex color G.
    # Flat values form standing water; the complementary slope response drives downhill runoff.
    in_slope_feather = interface.input("SlopeFeather", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 550)
    # Generated terrain selects its smoothed geometric vertex/twist channel. Other callers use the
    # stable interpolated vertex normal as the fallback; screen derivatives expose triangle edges.
    in_slope_mode = interface.input("UseSlopeFeather", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 590)
    # Generated terrain carries a signed, view-independent downhill vector in vertex color BA,
    # remapped from [-1,1] to [0,1]. Its magnitude is the non-cancelling local relief response.
    in_runoff_x = interface.input("RunoffX", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 630)
    in_runoff_y = interface.input("RunoffY", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 670)
    # Wetness driver. ORDER MATTERS (as in the splat material): set collection BEFORE parameter_name
    # so the hidden parameter GUID resolves. Absent/unwritten collection reads 0 -> dry no-op.
    wet = fx(unreal.MaterialExpressionCollectionParameter, -760, 440)
    wet.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    wet.set_editor_property("parameter_name", "Wetness")
    rain = fx(unreal.MaterialExpressionCollectionParameter, -760, 520)
    rain.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    rain.set_editor_property("parameter_name", "RainIntensity")
    # Effective wetness = Wetness * SkyOpen: covered ground (SkyOpen=0) is exactly dry no matter the
    # rain. Everything downstream (damp darken/gloss/spec + the puddle mask) keys off wet_eff, so the
    # coverage gate needs no per-effect plumbing -- one multiply disables the whole response under roofs.
    wet_covered = fx(unreal.MaterialExpressionMultiply, -600, 380)
    MEL.connect_material_expressions(wet, "", wet_covered, "A")
    MEL.connect_material_expressions(in_sky, "", wet_covered, "B")
    # Presentation scales visible response, not hydration: dimming moonlit sheen must
    # not raise the puddle formation threshold on already saturated ground.
    presentation = fx(unreal.MaterialExpressionCollectionParameter, -600, 460)
    presentation.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    presentation.set_editor_property("parameter_name", "WetPresentationScale")
    wet_presented = fx(unreal.MaterialExpressionMultiply, -530, 380)
    MEL.connect_material_expressions(wet_covered, "", wet_presented, "A")
    MEL.connect_material_expressions(presentation, "", wet_presented, "B")
    wet_eff = fx(unreal.MaterialExpressionMultiply, -460, 380)
    MEL.connect_material_expressions(wet_presented, "", wet_eff, "A")
    MEL.connect_material_expressions(in_response, "", wet_eff, "B")
    wet_hydration = fx(unreal.MaterialExpressionMultiply, -460, 480)
    MEL.connect_material_expressions(wet_covered, "", wet_hydration, "A")
    MEL.connect_material_expressions(in_response, "", wet_hydration, "B")
    # Film roughness follows hydration, not the sheen brightness control. Scaling
    # hydration by 0.4 left saturated terrain above the reflection roughness cutoff.
    # Keep a smooth dry bypass at presentation zero without making water matte.
    wet_film = fx(unreal.MaterialExpressionCustom, -600, 240)
    wet_film.set_editor_property("description", "Hydrated film roughness with presentation bypass")
    wet_film.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    film_inputs = []
    for input_name in ("Hydration", "Presentation"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        film_inputs.append(custom_input)
    wet_film.set_editor_property("inputs", film_inputs)
    wet_film.set_editor_property("code",
        "return saturate(Hydration) * smoothstep(0.0, 0.15, Presentation);")
    MEL.connect_material_expressions(wet_hydration, "", wet_film, "Hydration")
    MEL.connect_material_expressions(presentation, "", wet_film, "Presentation")
    wet_retained = fx(unreal.MaterialExpressionCustom, -300, 440)
    wet_retained.set_editor_property("description", "Material-aware visible damp retention")
    wet_retained.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    retention_inputs = []
    for input_name in ("Wet", "Affinity"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        retention_inputs.append(custom_input)
    wet_retained.set_editor_property("inputs", retention_inputs)
    wet_retained.set_editor_property("code", """
float W = saturate(Wet);
float Exponent = lerp(1.0, 2.2, saturate(Affinity));
return saturate(1.0 - pow(1.0 - W, Exponent));
""")
    MEL.connect_material_expressions(wet_eff, "", wet_retained, "Wet")
    MEL.connect_material_expressions(in_affinity, "", wet_retained, "Affinity")

    def const(v, x, y):
        c = fx(unreal.MaterialExpressionConstant, x, y)
        c.set_editor_property("r", v)
        return c

    def lerp(a_expr, a_pin, b_expr, b_pin, alpha_expr, x, y):
        n = fx(unreal.MaterialExpressionLinearInterpolate, x, y)
        MEL.connect_material_expressions(a_expr, a_pin, n, "A")
        MEL.connect_material_expressions(b_expr, b_pin, n, "B")
        MEL.connect_material_expressions(alpha_expr, "", n, "Alpha")
        return n

    # --- World-anchored puddle mask ---------------------------------------------------------
    # Instead of a uniform wet sheen, pool water into puddles: layered noise over WORLD XY,
    # thresholded by wetness so puddles appear and grow as the ground saturates. World position keeps
    # puddles fixed in the world (they never swim with the camera). Two gates keep it physical and
    # keep dry a no-op: an up-facing gate (water pools on the flat, sheds off slopes -- and, once this
    # shared function is composed onto walls/characters in P2/P3, it degrades to plain damp there), and
    # a final multiply by wetness so the mask is exactly zero when dry.
    # Anchor the puddle field to ABSOLUTE AC world position: WorldPosition is origin-RELATIVE under
    # world-origin rebasing, so add the rebasing offset back -- otherwise puddles slide every rebase.
    # The impact rings below are centimetres wide and take their offsets from the exact LWC form;
    # the flow, runoff, shoreline and drift waves are metre-scale and read the float form
    # (precision_field). Without the world MPC (older callers) fall back to the raw (swimming)
    # position.
    if world_mpc_obj:
        abspos = precision_field.add_world_position_cm(fx, world_mpc_obj, -1040, 540)
    else:
        abspos = fx(unreal.MaterialExpressionWorldPosition, -1280, 560)
    noise = fx(unreal.MaterialExpressionNoise, -900, 560)
    noise.set_editor_property("scale", 0.0025)            # ~4 m puddle features
    noise.set_editor_property("noise_function", unreal.NoiseFunction.NOISEFUNCTION_SIMPLEX_TEX)
    noise.set_editor_property("quality", 2)
    noise.set_editor_property("levels", 3)
    noise.set_editor_property("turbulence", True)
    noise.set_editor_property("output_min", 0.0)
    noise.set_editor_property("output_max", 1.0)
    MEL.connect_material_expressions(abspos, "", noise, "Position")

    # Material-aware fill: permeable terrain keeps the threshold high even when saturated, while
    # stone/road lowers it early enough to retain standing water. PuddleAffinity is authored semantic
    # metadata from datpipe, never inferred from a texture or slot name.
    dry_thr = lerp(const(0.995, -980, 680), "", const(0.94, -980, 720), "",
                   in_affinity, -820, 690)
    wet_thr = lerp(const(0.92, -980, 760), "", const(0.62, -980, 800), "",
                   in_affinity, -820, 770)
    thr = lerp(dry_thr, "", wet_thr, "", wet_hydration, -660, 720)
    thr_hi = fx(unreal.MaterialExpressionAdd, -600, 740)
    MEL.connect_material_expressions(thr, "", thr_hi, "A")
    MEL.connect_material_expressions(const(0.12, -740, 800), "", thr_hi, "B")
    pud_raw = fx(unreal.MaterialExpressionSmoothStep, -460, 700)
    MEL.connect_material_expressions(thr, "", pud_raw, "Min")
    MEL.connect_material_expressions(thr_hi, "", pud_raw, "Max")
    MEL.connect_material_expressions(noise, "", pud_raw, "Value")

    # A puddle must be in a collection area as well as on a flat face. Generated terrain derives
    # CollectionMask from its cross-landblock height neighborhood, so noise can break up a real
    # depression but cannot invent standing water across every impermeable flat.
    pud_collection = fx(unreal.MaterialExpressionMultiply, -380, 700)
    MEL.connect_material_expressions(pud_raw, "", pud_collection, "A")
    MEL.connect_material_expressions(in_collection, "", pud_collection, "B")

    # Up-facing gate: generated terrain supplies a continuous shared-vertex relief response.
    # Interpolation preserves one value across duplicated cell/landblock edges, while the complementary
    # response remains available for running water instead of making slopes abruptly dry.
    slope_normal = fx(unreal.MaterialExpressionVertexNormalWS, -720, 920)
    slope = fx(unreal.MaterialExpressionCustom, -560, 920)
    slope.set_editor_property("description", "Geometric terrain plane slope gate")
    slope.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    slope_inputs = []
    for input_name in ("WorldNormal", "SlopeFeather", "UseSlopeFeather"):
        slope_input = unreal.CustomInput()
        slope_input.set_editor_property("input_name", input_name)
        slope_inputs.append(slope_input)
    slope.set_editor_property("inputs", slope_inputs)
    slope.set_editor_property("code", """
float3 N = normalize(WorldNormal);
float GeometricUp = abs(N.z);
float GeometricGate = smoothstep(0.90, 0.99, GeometricUp);
float AuthoredGate = saturate(SlopeFeather);
float FinalGate = lerp(GeometricGate, AuthoredGate, saturate(UseSlopeFeather));
return float3(GeometricGate, AuthoredGate, FinalGate);
""")
    MEL.connect_material_expressions(slope_normal, "", slope, "WorldNormal")
    MEL.connect_material_expressions(in_slope_feather, "", slope, "SlopeFeather")
    MEL.connect_material_expressions(in_slope_mode, "", slope, "UseSlopeFeather")
    slope_geometric = fx(unreal.MaterialExpressionComponentMask, -420, 880)
    slope_geometric.set_editor_property("r", True); slope_geometric.set_editor_property("g", False)
    slope_geometric.set_editor_property("b", False); slope_geometric.set_editor_property("a", False)
    MEL.connect_material_expressions(slope, "", slope_geometric, "")
    slope_authored = fx(unreal.MaterialExpressionComponentMask, -300, 900)
    slope_authored.set_editor_property("r", False); slope_authored.set_editor_property("g", True)
    slope_authored.set_editor_property("b", False); slope_authored.set_editor_property("a", False)
    MEL.connect_material_expressions(slope, "", slope_authored, "")
    slope_final = fx(unreal.MaterialExpressionComponentMask, -180, 920)
    slope_final.set_editor_property("r", False); slope_final.set_editor_property("g", False)
    slope_final.set_editor_property("b", True); slope_final.set_editor_property("a", False)
    MEL.connect_material_expressions(slope, "", slope_final, "")

    pud_s = fx(unreal.MaterialExpressionMultiply, -380, 780)
    MEL.connect_material_expressions(pud_collection, "", pud_s, "A")
    MEL.connect_material_expressions(slope_final, "", pud_s, "B")
    pud_wet = fx(unreal.MaterialExpressionMultiply, -260, 780) # zero when dry OR covered
    MEL.connect_material_expressions(pud_s, "", pud_wet, "A")
    # Puddle coverage is water coverage, not sheen opacity. Partly blending a
    # saturated puddle with matte dirt erases its reflection even when its mask exists.
    MEL.connect_material_expressions(wet_film, "", pud_wet, "B")
    # Authored type 0x10 water receives the uniform damp response and rain ripples, but must not get
    # a second patchy layer of procedural "puddles on water".
    no_water = fx(unreal.MaterialExpressionOneMinus, -260, 860)
    MEL.connect_material_expressions(in_water, "", no_water, "")
    pud = fx(unreal.MaterialExpressionMultiply, -120, 800)
    MEL.connect_material_expressions(pud_wet, "", pud, "A")
    MEL.connect_material_expressions(no_water, "", pud, "B")
    pud_enabled = fx(unreal.MaterialExpressionMultiply, 20, 800)
    MEL.connect_material_expressions(pud, "", pud_enabled, "A")
    MEL.connect_material_expressions(in_puddle, "", pud_enabled, "B")
    pud = pud_enabled

    # --- Rain ripples ----------------------------------------------------------------------
    # Localized rings consume the same bounded impact slots that launch the salient Niagara drops.
    # Each slot carries absolute AC XY, signed seconds since landing, and a validity flag. Negative
    # age is the visible drop's travel time; the ring begins at age zero, exactly when that Niagara
    # particle terminates. There is no independent shader random source.
    abs_xy = fx(unreal.MaterialExpressionComponentMask, -1040, 1120)
    abs_xy.set_editor_property("r", True); abs_xy.set_editor_property("g", True)
    abs_xy.set_editor_property("b", False); abs_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(abspos, "", abs_xy, "")
    ripple_impacts = fx(unreal.MaterialExpressionCustom, -620, 1160)
    ripple_impacts.set_editor_property("description", "Shared Niagara landing impact rings")
    ripple_impacts.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    impact_count = 24
    custom_inputs = []
    for input_name in ("AbsXY", *(f"Impact{i}" for i in range(impact_count))):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        custom_inputs.append(custom_input)
    ripple_impacts.set_editor_property("inputs", custom_inputs)
    impact_values = ", ".join(f"Impact{i}" for i in range(impact_count))
    ripple_impacts.set_editor_property("code", f"""
float4 Impacts[{impact_count}] = {{ {impact_values} }};
float2 Slope = float2(0.0, 0.0);
[unroll]
for (int I = 0; I < {impact_count}; ++I)
{{
    float Age = Impacts[I].z;
    float Active = Impacts[I].w * step(0.0, Age) * step(Age, 0.6);
    // Rings are centimetres wide: take the offset at large-world precision (#3975).
    float2 Delta = WSDemote(WSSubtract(LWCAbsXY, WSPromote(Impacts[I].xy)));
    float Distance = max(length(Delta), 0.001);
    float Radius = 5.0 + Age * 88.0;
    float Width = 6.0 + Age * 3.0;
    float RingDistance = (Distance - Radius) / Width;
    float Life = (1.0 - smoothstep(0.35, 0.6, Age)) * smoothstep(0.0, 0.04, Age);
    float RingSlope = -2.0 * RingDistance * exp(-RingDistance * RingDistance);
    Slope += (Delta / Distance) * RingSlope * Life * Active;
}}
return Slope * 0.65;
""")
    MEL.connect_material_expressions(abs_xy, "", ripple_impacts, "AbsXY")
    for i in range(impact_count):
        impact = fx(unreal.MaterialExpressionCollectionParameter, -1040, 1200 + i * 70)
        impact.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
        impact.set_editor_property("parameter_name", f"RainImpact{i}")
        MEL.connect_material_expressions(impact, "", ripple_impacts, f"Impact{i}")

    # Every shared landing dimples an exposed wet film; puddles and terrain type 0x10 water receive
    # the full ring. This prevents a collision-valid drop from silently disappearing merely because
    # the procedural puddle mask is below its narrow pooling threshold at that exact pixel.
    wet_film_ripple = fx(unreal.MaterialExpressionMultiply, 40, 1400)
    MEL.connect_material_expressions(wet_eff, "", wet_film_ripple, "A")
    MEL.connect_material_expressions(const(0.35, -100, 1460), "", wet_film_ripple, "B")
    pooled_ripple = fx(unreal.MaterialExpressionMax, 180, 1400)
    MEL.connect_material_expressions(wet_film_ripple, "", pooled_ripple, "A")
    MEL.connect_material_expressions(pud, "", pooled_ripple, "B")
    ripple_surface = fx(unreal.MaterialExpressionMax, 320, 1400)
    MEL.connect_material_expressions(pooled_ripple, "", ripple_surface, "A")
    MEL.connect_material_expressions(in_water, "", ripple_surface, "B")
    exposed_rain = fx(unreal.MaterialExpressionMultiply, 320, 1340)
    MEL.connect_material_expressions(rain, "", exposed_rain, "A")
    MEL.connect_material_expressions(in_sky, "", exposed_rain, "B")
    ripple_gate = fx(unreal.MaterialExpressionMultiply, 460, 1320)
    MEL.connect_material_expressions(ripple_surface, "", ripple_gate, "A")
    MEL.connect_material_expressions(exposed_rain, "", ripple_gate, "B")
    ripple_enabled = fx(unreal.MaterialExpressionMultiply, 540, 1360)
    MEL.connect_material_expressions(ripple_gate, "", ripple_enabled, "A")
    MEL.connect_material_expressions(in_puddle, "", ripple_enabled, "B")
    ripple_amp = fx(unreal.MaterialExpressionMultiply, 600, 1240)
    MEL.connect_material_expressions(ripple_impacts, "", ripple_amp, "A")
    MEL.connect_material_expressions(ripple_enabled, "", ripple_amp, "B")
    ripple_small = fx(unreal.MaterialExpressionMultiply, 740, 1240)
    MEL.connect_material_expressions(ripple_amp, "", ripple_small, "A")
    MEL.connect_material_expressions(const(0.32, 600, 1400), "", ripple_small, "B")

    # P6A authored water remains inside the terrain splat. Add a low-frequency analytic slope that
    # advects with the client-authored wind but is evaluated from absolute AC XY, so origin rebases
    # cannot reset or slide the flow. This is independent of rain; shared impact rings add on top.
    surface_wind = fx(unreal.MaterialExpressionCollectionParameter, 600, 1500)
    surface_wind.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    surface_wind.set_editor_property("parameter_name", "Wind")
    flow_time = fx(unreal.MaterialExpressionTime, 600, 1560)
    water_flow = fx(unreal.MaterialExpressionCustom, 780, 1500)
    water_flow.set_editor_property("description", "World-anchored authored-water flow")
    water_flow.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    flow_inputs = []
    for input_name in ("AbsXY", "Wind", "Time", "WaterMask"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        flow_inputs.append(custom_input)
    water_flow.set_editor_property("inputs", flow_inputs)
    water_flow.set_editor_property("code", """
float2 W = Wind.xy;
W = dot(W, W) > 0.0001 ? normalize(W) : normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsXY, W);
float V = dot(AbsXY, C);
float LongWave = cos(U * 0.0032 - Time * 1.7 + sin(V * 0.0011) * 0.9);
float CrossWave = cos(V * 0.0051 - Time * 1.15 + sin(U * 0.0017) * 0.65);
float FineWave = cos((U + V) * 0.0095 - Time * 2.6);
float2 Slope = W * (LongWave * 0.055 + FineWave * 0.016) + C * (CrossWave * 0.035);
return Slope * saturate(WaterMask);
""")
    MEL.connect_material_expressions(abs_xy, "", water_flow, "AbsXY")
    MEL.connect_material_expressions(surface_wind, "", water_flow, "Wind")
    MEL.connect_material_expressions(flow_time, "", water_flow, "Time")
    MEL.connect_material_expressions(in_water, "", water_flow, "WaterMask")

    # Rain that cannot pool becomes a thin downhill film rather than disappearing at the slope gate.
    # The streamed shared-vertex vector supplies both physical fall direction and local activation.
    # A fixed world-space orientation bank keeps every candidate ribbon field continuous across
    # landblock-local mesh origins. Downhill direction only steers the blend between those fields, so it
    # cannot rotate a large absolute coordinate into a new phase on each polygon. Wavelength is world
    # constant rather than slope-scaled. No screen derivative enters the mask, so camera yaw cannot
    # rotate or noise the ribbons. PuddleStrength restricts this to terrain.
    runoff_view_distance = fx(unreal.MaterialExpressionPixelDepth, 600, 1720)
    runoff_flow = fx(unreal.MaterialExpressionCustom, 780, 1660)
    runoff_flow.set_editor_property("description", "World-anchored downhill terrain runoff")
    runoff_flow.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    runoff_inputs = []
    for input_name in ("RunoffX", "RunoffY", "AbsXY", "Generated", "Time",
                       "Rain", "Wet", "Terrain", "NoWater", "ViewDistanceCm"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        runoff_inputs.append(custom_input)
    runoff_flow.set_editor_property("inputs", runoff_inputs)
    runoff_flow.set_editor_property("code", """
float2 SlopeVector = float2(RunoffX, RunoffY) * 2.0 - 1.0;
float SlopeSin = saturate(length(SlopeVector));
float2 DownXY = SlopeSin > 1e-4 ? SlopeVector / SlopeSin : float2(1.0, 0.0);
float SlopeUp = sqrt(max(1.0 - SlopeSin * SlopeSin, 0.0));
float GeometricGate = smoothstep(0.985, 0.998, SlopeUp);
// Broad flow remains legible at distance; only the fine surface relief fades nearby.
float DistanceFade = 1.0 - smoothstep(13000.0, 17000.0, ViewDistanceCm);
float DetailFade = 1.0 - smoothstep(2500.0, 5000.0, ViewDistanceCm);
float Active = saturate(Wet) * saturate(Rain) * saturate(1.0 - GeometricGate)
    * saturate(Terrain) * saturate(NoWater) * saturate(Generated) * DistanceFade;
static const float2 Directions[8] = {
    float2(1.0, 0.0), float2(0.7071068, 0.7071068), float2(0.0, 1.0),
    float2(-0.7071068, 0.7071068), float2(-1.0, 0.0),
    float2(-0.7071068, -0.7071068), float2(0.0, -1.0),
    float2(0.7071068, -0.7071068)
};
float WeightedRibbon = 0.0;
float2 WeightedSlope = float2(0.0, 0.0);
float WeightSum = 0.0;
[unroll]
for (int I = 0; I < 8; ++I)
{
    float2 Direction = Directions[I];
    float Weight = pow(saturate(dot(DownXY, Direction)), 12.0);
    float U = dot(AbsXY, Direction);
    float V = dot(AbsXY, float2(-Direction.y, Direction.x));
    float BroadMeander = sin(U * 0.00055 + sin(V * 0.0004) * 1.1);
    float BroadLane = pow(saturate(0.5 + 0.5 * sin(V * 0.0028 + BroadMeander)), 3.0);
    float BroadPulse = 0.5 + 0.5 * sin(U * 0.0014 - Time * 1.8 + sin(V * 0.0008) * 0.45);
    float BroadFlow = (0.15 + 0.85 * BroadLane) * (0.82 + 0.18 * BroadPulse);
    float Meander = sin(U * 0.006 + sin(V * 0.004) * 1.1);
    float LaneSeed = floor(V * 0.035 / 6.2831853);
    float Variation = frac(sin(LaneSeed * 127.1) * 43758.5453);
    float Phase = V * 0.035 + Meander + 0.65 * sin(U * 0.014 + Variation * 6.2831853);
    float LaneBase = saturate(0.5 + 0.5 * sin(Phase));
    float LanePower = lerp(6.0, 12.0, Variation);
    float Lane = pow(LaneBase, LanePower);
    float FlowPhase = U * 0.045 - Time * 5.4 + sin(V * 0.008) * 0.45;
    float Pulse = 0.5 + 0.5 * sin(FlowPhase);
    float ChannelBreakup = smoothstep(-0.5, 0.4, sin(U * 0.007 + sin(V * 0.011) * 2.3));
    float Ribbon = BroadFlow;
    WeightedRibbon += Weight * Ribbon;
    // Centimetre-scale meniscus and travelling surface ripples catch light along
    // the channel. Analytic world-space slopes do not depend on camera derivatives.
    float Across = 0.45 * pow(LaneBase, LanePower - 1.0) * cos(Phase);
    float Along = 0.08 * Lane * cos(FlowPhase);
    WeightedSlope += Weight * BroadFlow * DetailFade * ChannelBreakup *
        (float2(-Direction.y, Direction.x) * Across + Direction * Along);
    WeightSum += Weight;
}
return Active * float3(WeightedSlope, WeightedRibbon) / max(WeightSum, 1.0e-4);
""")
    MEL.connect_material_expressions(in_runoff_x, "", runoff_flow, "RunoffX")
    MEL.connect_material_expressions(in_runoff_y, "", runoff_flow, "RunoffY")
    MEL.connect_material_expressions(abs_xy, "", runoff_flow, "AbsXY")
    MEL.connect_material_expressions(in_slope_mode, "", runoff_flow, "Generated")
    MEL.connect_material_expressions(flow_time, "", runoff_flow, "Time")
    MEL.connect_material_expressions(rain, "", runoff_flow, "Rain")
    MEL.connect_material_expressions(wet_film, "", runoff_flow, "Wet")
    MEL.connect_material_expressions(in_puddle, "", runoff_flow, "Terrain")
    MEL.connect_material_expressions(no_water, "", runoff_flow, "NoWater")
    MEL.connect_material_expressions(runoff_view_distance, "", runoff_flow, "ViewDistanceCm")
    runoff_mask = fx(unreal.MaterialExpressionComponentMask, 960, 1700)
    runoff_mask.set_editor_property("r", False); runoff_mask.set_editor_property("g", False)
    runoff_mask.set_editor_property("b", True); runoff_mask.set_editor_property("a", False)
    MEL.connect_material_expressions(runoff_flow, "", runoff_mask, "")
    runoff_slope = fx(unreal.MaterialExpressionComponentMask, 960, 1780)
    runoff_slope.set_editor_property("r", True); runoff_slope.set_editor_property("g", True)
    runoff_slope.set_editor_property("b", False); runoff_slope.set_editor_property("a", False)
    MEL.connect_material_expressions(runoff_flow, "", runoff_slope, "")

    combined_water_slope = fx(unreal.MaterialExpressionAdd, 1020, 1320)
    MEL.connect_material_expressions(ripple_small, "", combined_water_slope, "A")
    MEL.connect_material_expressions(water_flow, "", combined_water_slope, "B")
    surface_water_slope = fx(unreal.MaterialExpressionAdd, 1100, 1320)
    MEL.connect_material_expressions(combined_water_slope, "", surface_water_slope, "A")
    MEL.connect_material_expressions(runoff_slope, "", surface_water_slope, "B")
    ripple_xyz = fx(unreal.MaterialExpressionAppendVector, 880, 1240)
    MEL.connect_material_expressions(surface_water_slope, "", ripple_xyz, "A")
    MEL.connect_material_expressions(const(1.0, 740, 1400), "", ripple_xyz, "B")
    out_normal = fx(unreal.MaterialExpressionNormalize, 1020, 1240)
    MEL.connect_material_expressions(ripple_xyz, "", out_normal, "")

    # --- Blend damp (non-puddle wet) vs pooled/authored water for each output ---
    water_surface = fx(unreal.MaterialExpressionMax, -430, 20)
    MEL.connect_material_expressions(pud, "", water_surface, "A")
    MEL.connect_material_expressions(in_water, "", water_surface, "B")

    # A narrow, lightly animated band makes the transition from authored water to adjacent terrain
    # legible without introducing a separate water mesh. The mask itself is streamed/world-anchored;
    # absolute XY only modulates it, so the edge remains stable across camera motion and rebases.
    shoreline = fx(unreal.MaterialExpressionCustom, -430, 80)
    shoreline.set_editor_property("description", "Readable world-anchored terrain shoreline")
    shoreline.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    shore_inputs = []
    for input_name in ("AbsXY", "Time", "WaterMask"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        shore_inputs.append(custom_input)
    shoreline.set_editor_property("inputs", shore_inputs)
    shoreline.set_editor_property("code", """
float Edge = smoothstep(0.18, 0.88, saturate(4.0 * WaterMask * (1.0 - WaterMask)));
float Grain = 0.82 + 0.18 * sin(dot(AbsXY, float2(0.0107, -0.0083)) - Time * 0.85);
return Edge * Grain;
""")
    MEL.connect_material_expressions(abs_xy, "", shoreline, "AbsXY")
    MEL.connect_material_expressions(flow_time, "", shoreline, "Time")
    MEL.connect_material_expressions(in_water, "", shoreline, "WaterMask")

    # BaseColor: damp darkens ~20%; pooled water is darker, with a readable shallow edge.
    damp_dark = lerp(const(1.0, -560, -80), "", const(0.8, -560, -20), "",
                     wet_retained, -430, -60)
    water_color_fac = lerp(const(WATER_MF_DEEP_COLOR_FACTOR, -430, 40), "", const(0.68, -430, 100), "",
                           shoreline, -300, 60)
    pooled_color_fac = lerp(damp_dark, "", water_color_fac, "", water_surface, -160, -20)
    color_fac = lerp(pooled_color_fac, "", const(0.38, -160, 80), "",
                     runoff_mask, -20, -20)
    out_color = fx(unreal.MaterialExpressionMultiply, -160, -120)
    MEL.connect_material_expressions(in_color, "", out_color, "A")
    MEL.connect_material_expressions(color_fac, "", out_color, "B")

    # Ordinary damp soil stays rough; the separate puddle/runoff masks own glossy water.
    damp_rough = lerp(in_rough, "", const(0.60, -560, 200), "", wet_film, -430, 160)
    water_rough = lerp(const(0.03, -430, 260), "", const(0.16, -430, 320), "",
                       shoreline, -300, 280)
    pooled_rough = lerp(damp_rough, "", water_rough, "", water_surface, -160, 180)
    out_rough = lerp(pooled_rough, "", const(0.10, -160, 300), "",
                     runoff_mask, -20, 180)

    # Wet film gains a dielectric reflection; presentation still attenuates its strength.
    damp_spec = lerp(const(0.0, -560, 360), "", const(0.15, -560, 420), "",
                     wet_retained, -430, 360)
    water_spec = lerp(const(0.6, -430, 480), "", const(0.42, -430, 540), "",
                      shoreline, -300, 500)
    pooled_spec = lerp(damp_spec, "", water_spec, "", water_surface, -160, 380)
    out_spec = lerp(pooled_spec, "", const(0.32, -160, 560), "",
                    runoff_mask, -20, 380)

    # P4 terrain snow: depth is stored in metres (0..0.30). The first live pass mapped depth
    # directly to a constant white lerp, which correctly proved accumulation/gating but bleached
    # Frost Haven into a uniform overlay. Turn depth into world-anchored wind-shaped cover instead:
    # shallow snow catches only drift crests, deeper snow fills around them, and even deep valleys
    # retain a thin veil. The field is absolute-world anchored, so it survives origin rebases.
    snow_wind = surface_wind
    snow_alpha = fx(unreal.MaterialExpressionCustom, 20, -300)
    snow_alpha.set_editor_property("description", "World-anchored snow drift coverage")
    snow_alpha.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    snow_alpha_inputs = []
    for input_name in ("AbsPos", "Depth", "Wind"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_alpha_inputs.append(custom_input)
    snow_alpha.set_editor_property("inputs", snow_alpha_inputs)
    snow_alpha.set_editor_property("code", """
float D = saturate(Depth / 0.22);
float2 W = Wind.xy;
W = dot(W, W) > 0.0001 ? normalize(W) : normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsPos.xy, W);
float V = dot(AbsPos.xy, C);
float LongDrift = 0.5 + 0.5 * sin(U * 0.00055 + sin(V * 0.0017) * 1.15);
float CrossDrift = 0.5 + 0.5 * sin(V * 0.00105 + U * 0.00019);
float Fine = 0.5 + 0.5 * sin(dot(AbsPos.xy, float2(0.0037, -0.0029)) + sin(U * 0.0008));
float Field = saturate(LongDrift * 0.52 + CrossDrift * 0.30 + Fine * 0.18);
float Threshold = lerp(0.82, 0.36, D);
float Patch = smoothstep(Threshold - 0.10, Threshold + 0.10, Field);
float Bank = smoothstep(Threshold - 0.10, 1.02, Field) * D;
return saturate(max(D * 0.18 + Patch * D * 0.82, Bank));
""")
    MEL.connect_material_expressions(abspos, "", snow_alpha, "AbsPos")
    MEL.connect_material_expressions(in_snow, "", snow_alpha, "Depth")
    MEL.connect_material_expressions(snow_wind, "", snow_alpha, "Wind")

    # Keep the client's authored terrain identity visible under accumulated snow. Full drift cover
    # lifts/desaturates the source rather than replacing it with a flat color; the spatial alpha
    # above leaves still more source detail visible in troughs.
    snow_color = fx(unreal.MaterialExpressionConstant3Vector, 180, -220)
    snow_color.set_editor_property("constant", unreal.LinearColor(0.74, 0.79, 0.84, 1.0))
    snow_displacement = fx(unreal.MaterialExpressionCollectionParameter, 20, -120)
    snow_displacement.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    snow_displacement.set_editor_property("parameter_name", "SnowDisplacement")
    # SnowDisplacement is a height multiplier (default 3), not a normalized blend. Feeding it
    # straight to Lerp extrapolates past the displaced tint and washes the authored terrain flat.
    snow_displacement_gate = fx(unreal.MaterialExpressionClamp, 160, -120)
    MEL.connect_material_expressions(snow_displacement, "", snow_displacement_gate, "")
    snow_tint_strength = lerp(const(SURFACE_SNOW_COLOR_BLEND, 20, -180), "",
                              const(SURFACE_SNOW_DISPLACED_COLOR_BLEND, 20, -140), "",
                              snow_displacement_gate, 200, -180)
    retained_snow_color = lerp(out_color, "", snow_color, "",
                               snow_tint_strength, 340, -180)
    snowed_color = lerp(out_color, "", retained_snow_color, "", snow_alpha, 520, -180)
    snowed_rough = lerp(out_rough, "", const(0.82, 180, 80), "", snow_alpha, 520, 100)
    snowed_spec = lerp(out_spec, "", const(0.10, 180, 300), "", snow_alpha, 520, 320)
    snow_normal = fx(unreal.MaterialExpressionCustom, 780, 1040)
    snow_normal.set_editor_property("description", "World-anchored settled snow drift normal")
    snow_normal.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    snow_normal_inputs = []
    for input_name in ("AbsPos", "Depth", "Wind"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_normal_inputs.append(custom_input)
    snow_normal.set_editor_property("inputs", snow_normal_inputs)
    snow_normal.set_editor_property("code", """
float D = saturate(Depth / 0.22);
float2 W = Wind.xy;
W = dot(W, W) > 0.0001 ? normalize(W) : normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsPos.xy, W);
float V = dot(AbsPos.xy, C);
float LongPhase = U * 0.00055 + sin(V * 0.0017) * 1.15;
float2 LongGrad = 0.5 * cos(LongPhase) *
    (W * 0.00055 + C * cos(V * 0.0017) * (0.0017 * 1.15));
float CrossPhase = V * 0.00105 + U * 0.00019;
float2 CrossGrad = 0.5 * cos(CrossPhase) * (C * 0.00105 + W * 0.00019);
float FinePhase = dot(AbsPos.xy, float2(0.0037, -0.0029)) + sin(U * 0.0008);
float2 FineGrad = 0.5 * cos(FinePhase) *
    (float2(0.0037, -0.0029) + W * cos(U * 0.0008) * 0.0008);
float2 DriftSlope = (LongGrad * 0.52 + CrossGrad * 0.30 + FineGrad * 0.18) * (95.0 * D);
float2 Grain = float2(sin(U * 0.013 + V * 0.007), sin(V * 0.014 - U * 0.006)) * 0.025;
return normalize(float3(-DriftSlope + Grain * D, 1.0));
""")
    MEL.connect_material_expressions(abspos, "", snow_normal, "AbsPos")
    MEL.connect_material_expressions(in_snow, "", snow_normal, "Depth")
    MEL.connect_material_expressions(snow_wind, "", snow_normal, "Wind")
    snowed_normal = lerp(out_normal, "", snow_normal, "", snow_alpha, 980, 1080)

    # Terrain uses the same final-output diagnostic CVar as wrapped objects. Modes 4..8 expose
    # the four masks that decide whether a procedural puddle can exist, which makes a uniform
    # noise field distinguishable from authored affinity, depression, and slope failures. Mode 6
    # is RGB: derivative geometric gate, generated shared-vertex gate, selected final gate; mode 8
    # shows the complementary animated runoff response.
    debug_mode = fx(unreal.MaterialExpressionCollectionParameter, 760, -420)
    debug_mode.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    debug_mode.set_editor_property("parameter_name", "SurfaceDebugMode")
    debug_output = fx(unreal.MaterialExpressionCustom, 980, -360)
    debug_output.set_editor_property("description", "Terrain surface and puddle diagnostic")
    debug_output.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    debug_inputs = []
    for input_name in ("BaseColor", "WetGate", "SnowGate", "Affinity", "WaterMask",
                       "Collection", "GeometricSlope", "AuthoredSlope", "Slope", "Puddle",
                       "Runoff", "Mode"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        debug_inputs.append(custom_input)
    debug_output.set_editor_property("inputs", debug_inputs)
    debug_output.set_editor_property("code", """
float M = floor(clamp(Mode, 0.0, 8.0) + 0.5);
if (M < 0.5) return BaseColor;
if (M < 1.5)
{
    float A = saturate(Affinity);
    float W = saturate(WaterMask);
    return float3(A, W, saturate(1.0 - max(A, W)));
}
if (M >= 5.5 && M < 6.5)
    return saturate(float3(GeometricSlope, AuthoredSlope, Slope));
if (M >= 7.5)
{
    float R = saturate(Runoff);
    return float3(0.0, R, R);
}
float Gate = M < 2.5 ? WetGate :
    (M < 3.5 ? SnowGate :
    (M < 4.5 ? Affinity :
    (M < 5.5 ? Collection :
    (M < 6.5 ? Slope : Puddle))));
Gate = saturate(Gate);
return float3(Gate, 0.0, Gate);
""")
    MEL.connect_material_expressions(snowed_color, "", debug_output, "BaseColor")
    MEL.connect_material_expressions(wet_eff, "", debug_output, "WetGate")
    MEL.connect_material_expressions(snow_alpha, "", debug_output, "SnowGate")
    MEL.connect_material_expressions(in_affinity, "", debug_output, "Affinity")
    MEL.connect_material_expressions(in_water, "", debug_output, "WaterMask")
    MEL.connect_material_expressions(in_collection, "", debug_output, "Collection")
    MEL.connect_material_expressions(slope_geometric, "", debug_output, "GeometricSlope")
    MEL.connect_material_expressions(slope_authored, "", debug_output, "AuthoredSlope")
    MEL.connect_material_expressions(slope_final, "", debug_output, "Slope")
    MEL.connect_material_expressions(pud, "", debug_output, "Puddle")
    MEL.connect_material_expressions(runoff_mask, "", debug_output, "Runoff")
    MEL.connect_material_expressions(debug_mode, "", debug_output, "Mode")

    # Diagnostics must report masks, not the live water BRDF. Neutralize roughness, specular, and
    # normal whenever a debug mode is active so camera angle cannot turn a stable mask into shimmer.
    debug_active = fx(unreal.MaterialExpressionCustom, 980, -260)
    debug_active.set_editor_property("description", "Surface diagnostic presentation gate")
    debug_active.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    debug_active_input = unreal.CustomInput()
    debug_active_input.set_editor_property("input_name", "Mode")
    debug_active.set_editor_property("inputs", [debug_active_input])
    debug_active.set_editor_property("code", "return step(0.5, Mode);")
    MEL.connect_material_expressions(debug_mode, "", debug_active, "Mode")
    debug_rough = lerp(snowed_rough, "", const(1.0, 820, -180), "",
                       debug_active, 1020, -160)
    debug_spec = lerp(snowed_spec, "", const(0.0, 820, -100), "",
                      debug_active, 1020, -80)
    neutral_normal = fx(unreal.MaterialExpressionConstant3Vector, 820, 0)
    neutral_normal.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    debug_normal = lerp(snowed_normal, "", neutral_normal, "",
                        debug_active, 1020, 40)

    # Outputs (the function's single-input default pin is "").
    o_color = interface.output("BaseColor", -40, -120)
    MEL.connect_material_expressions(debug_output, "", o_color, "")
    o_rough = interface.output("Roughness", -40, 120)
    MEL.connect_material_expressions(debug_rough, "", o_rough, "")
    o_spec = interface.output("Specular", -40, 340)
    MEL.connect_material_expressions(debug_spec, "", o_spec, "")
    o_normal = interface.output("Normal", 1160, 1240)
    MEL.connect_material_expressions(debug_normal, "", o_normal, "")

    interface.finish()
    MEL.update_material_function(mf, None)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built surface-weather MF -> {obj}")
    return obj

def build_snow_accumulation_material(tools, mat_path=RUNTIME_CONTENT_ROOT,
                                     mat_name="M_AcSnowAccumulate"):
    """Build the P4/P5 full-screen ping-pong update material.

    The RG16F target stores snow depth plus trail compaction. ReprojectOffset preserves the overlap
    when the absolute-world window moves by a landblock; UVs outside the old window restore from the
    durable per-landblock HistorySeed instead of becoming zero. The CPU-built SnowGate already
    contains terrain-climate blend x baked sky exposure. On Ultra, current mobile positions carve
    persistent depressions into the same buffer.
    """
    mat, obj = _fresh_material(tools, mat_name, mat_path)
    if mat is None:
        unreal.log_warning("[import_assets] snow accumulation material creation failed")
        return None
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)

    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -900, -80)
    offset = _expr(mat, unreal.MaterialExpressionVectorParameter, -900, 40)
    offset.set_editor_property("parameter_name", "ReprojectOffset")
    offset.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    offset_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -740, 40)
    offset_xy.set_editor_property("r", True); offset_xy.set_editor_property("g", True)
    offset_xy.set_editor_property("b", False); offset_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(offset, "", offset_xy, "")
    old_uv = _expr(mat, unreal.MaterialExpressionAdd, -580, -40)
    MEL.connect_material_expressions(uv, "", old_uv, "A")
    MEL.connect_material_expressions(offset_xy, "", old_uv, "B")

    default_black = unreal.load_asset(_coverage_default_texture(tools))
    previous = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, -140)
    previous.set_editor_property("parameter_name", "PreviousDepth")
    previous.set_editor_property("texture", default_black)
    previous.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    MEL.connect_material_expressions(old_uv, "", previous, "UVs")
    history_seed = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, -40)
    history_seed.set_editor_property("parameter_name", "HistorySeed")
    history_seed.set_editor_property("texture", default_black)
    history_seed.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    MEL.connect_material_expressions(uv, "", history_seed, "UVs")
    gate = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, 60)
    gate.set_editor_property("parameter_name", "SnowGate")
    gate.set_editor_property("texture", default_black)
    gate.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    MEL.connect_material_expressions(uv, "", gate, "UVs")
    snowfall = _expr(mat, unreal.MaterialExpressionScalarParameter, -380, 220)
    snowfall.set_editor_property("parameter_name", "SnowfallRate")
    dt = _expr(mat, unreal.MaterialExpressionScalarParameter, -380, 300)
    dt.set_editor_property("parameter_name", "FixedDt")
    dt.set_editor_property("default_value", 0.1)
    active_track_count = _expr(mat, unreal.MaterialExpressionScalarParameter, -380, 360)
    active_track_count.set_editor_property("parameter_name", "TrackCount")
    active_track_count.set_editor_property("default_value", 0.0)

    update = _expr(mat, unreal.MaterialExpressionCustom, -100, 0)
    update.set_editor_property("description", "ADR 0016 fixed-step snow accumulation")
    update.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    track_count = 24
    inputs = []
    for name in ("Previous", "Seed", "UV", "OldUV", "Gate", "Rate", "Dt", "TrackCount",
                 *(f"Track{i}" for i in range(track_count))):
        item = unreal.CustomInput(); item.set_editor_property("input_name", name); inputs.append(item)
    update.set_editor_property("inputs", inputs)
    track_values = ", ".join(f"Track{i}" for i in range(track_count))
    update.set_editor_property("code", f"""
float Valid = step(0.0, OldUV.x) * step(OldUV.x, 1.0) *
              step(0.0, OldUV.y) * step(OldUV.y, 1.0);
float Depth = lerp(Seed.r * 1.2, Previous.r, Valid);
float Compaction = Previous.g * Valid;
Compaction = max(0.0, Compaction - max(Dt, 0.0) / 45.0);
float Settles = saturate(Gate) * step(0.0001, Rate);
float Next = (Settles > 0.0)
    ? Depth + 0.02 * saturate(Rate) * Settles * (1.0 - Compaction) * max(Dt, 0.0)
    : Depth - 0.004 * max(Dt, 0.0);
float4 Tracks[{track_count}] = {{ {track_values} }};
float Carve = 0.0;
float4 PreviousTrack = float4(0.0, 0.0, 0.0, 0.0);
int ActiveTrackCount = clamp((int)(TrackCount + 0.5), 0, {track_count});
[loop]
for (int I = 0; I < ActiveTrackCount; ++I)
{{
    float RawRadius = Tracks[I].z;
    float Radius = abs(RawRadius);
    float Active = step(0.000001, Radius);
    float PlayerTrack = Active * step(0.0, RawRadius);
    // W=0 is a live full-strength point. Persisted replay encodes negative W on the first
    // endpoint (reset the capsule chain) and abs(W) as the visible expiry/capacity-fade strength.
    float EncodedStrength = Tracks[I].w;
    float ReplayStrength = lerp(saturate(abs(EncodedStrength)), 1.0,
                                step(abs(EncodedStrength), 0.000001));
    float SegmentReset = step(EncodedStrength, -0.000001);
    float Distance = length(UV - Tracks[I].xy) / max(Radius, 0.000001);
    float SegmentActive = PlayerTrack * step(0.000001, PreviousTrack.z) * (1.0 - SegmentReset);
    float2 Segment = Tracks[I].xy - PreviousTrack.xy;
    float Along = saturate(dot(UV - PreviousTrack.xy, Segment) /
                           max(dot(Segment, Segment), 0.00000001));
    float SegmentDistance = length(UV - (PreviousTrack.xy + Segment * Along)) /
                            max(Radius, 0.000001);
    Distance = min(Distance, lerp(1000000.0, SegmentDistance, SegmentActive));
    float Footprint = 1.0 - smoothstep(0.30, 1.0, Distance);
    Carve = max(Carve, Footprint * Active * ReplayStrength);
    PreviousTrack = Tracks[I];
}}
float TrackContact = saturate(Carve) * step(0.0001, Dt);
Next = lerp(Next, 0.0, TrackContact);
Compaction = max(Compaction, TrackContact);
return float2(clamp(Next, 0.0, 0.30), saturate(Compaction));
""")
    MEL.connect_material_expressions(previous, "", update, "Previous")
    MEL.connect_material_expressions(history_seed, "", update, "Seed")
    MEL.connect_material_expressions(uv, "", update, "UV")
    MEL.connect_material_expressions(old_uv, "", update, "OldUV")
    MEL.connect_material_expressions(gate, "R", update, "Gate")
    MEL.connect_material_expressions(snowfall, "", update, "Rate")
    MEL.connect_material_expressions(dt, "", update, "Dt")
    MEL.connect_material_expressions(active_track_count, "", update, "TrackCount")
    for i in range(track_count):
        track = _expr(mat, unreal.MaterialExpressionVectorParameter, -380, 380 + i * 70)
        track.set_editor_property("parameter_name", f"Track{i}")
        track.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        track_rgba = _expr(mat, unreal.MaterialExpressionAppendVector, -210, 380 + i * 70)
        MEL.connect_material_expressions(track, "", track_rgba, "A")
        MEL.connect_material_expressions(track, "A", track_rgba, "B")
        MEL.connect_material_expressions(track_rgba, "", update, f"Track{i}")
    MEL.connect_material_property(update, "", MP.MP_EMISSIVE_COLOR)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built snow accumulation material -> {obj}")
    return obj

def build_snow_shell_material(tools, weather_mpc_obj, world_mpc_obj,
                              mat_path=RUNTIME_CONTENT_ROOT, mat_name="M_AcSnowShell"):
    """Build the P5 snow-only geometry material.

    The authored terrain stays fixed. A dense, non-colliding procedural section uses this masked
    material for accumulated snow height, so exposing a footprint can never reveal raised stone.
    """
    mat, obj = _fresh_material(tools, mat_name, mat_path)
    if mat is None:
        return None
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    # Translucent triangles within one procedural section are not depth-sorted, producing
    # view-dependent dark seams where angled terrain faces meet. Masked temporal dithering writes
    # depth deterministically while TAA preserves the soft snow-to-dirt fade.
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", 0.5)
    mat.set_editor_property("two_sided", True)

    # Large-world XY: the buffer UV below is graph math (exact); the shell's drift waves and leg
    # distances are metre-scale and read the float form; the fringe noise reads LWCAbsXY (#3975).
    abs_pos = precision_field.add_world_position_cm(
        lambda cls, ex, ey: _expr(mat, cls, ex, ey), world_mpc_obj, -1300, -280)
    abs_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -1170, -280)
    abs_xy.set_editor_property("r", True); abs_xy.set_editor_property("g", True)
    abs_xy.set_editor_property("b", False); abs_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(abs_pos, "", abs_xy, "")

    scale = _expr(mat, unreal.MaterialExpressionVectorParameter, -1170, -120)
    scale.set_editor_property("parameter_name", "SnowBufferScale")
    offset = _expr(mat, unreal.MaterialExpressionVectorParameter, -1170, -40)
    offset.set_editor_property("parameter_name", "SnowBufferOffset")
    scale_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -1010, -120)
    scale_xy.set_editor_property("r", True); scale_xy.set_editor_property("g", True)
    scale_xy.set_editor_property("b", False); scale_xy.set_editor_property("a", False)
    offset_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -1010, -40)
    offset_xy.set_editor_property("r", True); offset_xy.set_editor_property("g", True)
    offset_xy.set_editor_property("b", False); offset_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(scale, "", scale_xy, "")
    MEL.connect_material_expressions(offset, "", offset_xy, "")
    uv_mul = _expr(mat, unreal.MaterialExpressionMultiply, -850, -140)
    MEL.connect_material_expressions(abs_xy, "", uv_mul, "A")
    MEL.connect_material_expressions(scale_xy, "", uv_mul, "B")
    snow_uv = _expr(mat, unreal.MaterialExpressionAdd, -690, -100)
    MEL.connect_material_expressions(uv_mul, "", snow_uv, "A")
    MEL.connect_material_expressions(offset_xy, "", snow_uv, "B")
    depth = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -520, -100)
    depth.set_editor_property("parameter_name", "SnowDepthBuffer")
    depth.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    depth.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    MEL.connect_material_expressions(snow_uv, "", depth, "UVs")

    wind = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 80)
    wind.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    wind.set_editor_property("parameter_name", "Wind")
    enabled = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 160)
    enabled.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    enabled.set_editor_property("parameter_name", "SnowDisplacement")
    snow_cover = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 200)
    snow_cover.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    snow_cover.set_editor_property("parameter_name", "SnowCover")
    normal = _expr(mat, unreal.MaterialExpressionVertexNormalWS, -520, 880)
    normal_z = _expr(mat, unreal.MaterialExpressionComponentMask, -360, 880)
    normal_z.set_editor_property("r", False); normal_z.set_editor_property("g", False)
    normal_z.set_editor_property("b", True); normal_z.set_editor_property("a", False)
    MEL.connect_material_expressions(normal, "", normal_z, "")
    shell = _expr(mat, unreal.MaterialExpressionCustom, -260, 0)
    shell.set_editor_property("description", "Dense snow shell height and mask")
    shell.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    foot_l = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 240)
    foot_l.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    foot_l.set_editor_property("parameter_name", "PlayerSnowFootL")
    foot_r = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 320)
    foot_r.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    foot_r.set_editor_property("parameter_name", "PlayerSnowFootR")
    knee_l = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 400)
    knee_l.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    knee_l.set_editor_property("parameter_name", "PlayerSnowKneeL")
    knee_r = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 480)
    knee_r.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    knee_r.set_editor_property("parameter_name", "PlayerSnowKneeR")
    trail_start_l = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 560)
    trail_start_l.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    trail_start_l.set_editor_property("parameter_name", "PlayerSnowTrailStartL")
    trail_end_l = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 640)
    trail_end_l.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    trail_end_l.set_editor_property("parameter_name", "PlayerSnowTrailEndL")
    trail_start_r = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 720)
    trail_start_r.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    trail_start_r.set_editor_property("parameter_name", "PlayerSnowTrailStartR")
    trail_end_r = _expr(mat, unreal.MaterialExpressionCollectionParameter, -520, 800)
    trail_end_r.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    trail_end_r.set_editor_property("parameter_name", "PlayerSnowTrailEndR")
    shell_inputs = []
    for name in ("AbsXY", "SnowUV", "Depth", "Compaction", "SnowCover", "Wind", "Enabled", "NormalZ",
                 "FootL", "FootR", "KneeL", "KneeR",
                 "TrailStartL", "TrailEndL", "TrailStartR", "TrailEndR"):
        item = unreal.CustomInput(); item.set_editor_property("input_name", name); shell_inputs.append(item)
    shell.set_editor_property("inputs", shell_inputs)
    shell.set_editor_property("code", f"""
float BufferValid = step(0.0, SnowUV.x) * step(SnowUV.x, 1.0) *
                    step(0.0, SnowUV.y) * step(SnowUV.y, 1.0);
// The local buffer owns nearby accumulation/shelter detail. Outside its 3x3 window, use the
// global cover rather than clamping and stretching an edge texel across distant terrain.
float D = lerp(saturate(SnowCover), saturate(Depth / 0.22), BufferValid);
// Track boundaries must never reach WPO. Shell geometry uses the greater of the smooth global
// cover and local accumulated depth, so it cannot sink below the displaced terrain. Compaction,
// shelter, and live legs still affect only the per-pixel visual mask below.
// Raised geometry under a transparent trail does not write depth, so it cannot outline the cut.
float GeometryD = saturate(SnowCover);
GeometryD = max(GeometryD, D);
float2 W = Wind.xy;
W = dot(W, W) > 0.0001 ? normalize(W) : normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsXY, W);
float V = dot(AbsXY, C);
float LongDrift = 0.5 + 0.5 * sin(U * 0.00055 + sin(V * 0.0017) * 1.15);
float CrossDrift = 0.5 + 0.5 * sin(V * 0.00105 + U * 0.00019);
float Fine = 0.5 + 0.5 * sin(dot(AbsXY, float2(0.0037, -0.0029)) + sin(U * 0.0008));
float Field = saturate(LongDrift * 0.52 + CrossDrift * 0.30 + Fine * 0.18);
// Snow sheds from very steep terrain. Apply the same smooth gate to opacity and WPO so
// partially covered slopes cannot expose coplanar shell triangles at grazing angles.
float Slope = smoothstep(0.35, 0.90, NormalZ);
float Threshold = lerp(0.82, 0.36, D);
float Bank = smoothstep(Threshold - 0.10, 1.02, Field) * D * Slope;
float GeometryThreshold = lerp(0.82, 0.36, GeometryD);
float GeometryBank = smoothstep(GeometryThreshold - 0.10, 1.02, Field) * GeometryD * Slope;
float2 LegL = KneeL.xy - FootL.xy;
float2 LegR = KneeR.xy - FootR.xy;
float AlongL = saturate(dot(AbsXY - FootL.xy, LegL) / max(dot(LegL, LegL), 1.0));
float AlongR = saturate(dot(AbsXY - FootR.xy, LegR) / max(dot(LegR, LegR), 1.0));
float DistL = distance(AbsXY, FootL.xy + LegL * AlongL);
float DistR = distance(AbsXY, FootR.xy + LegR * AlongR);
float CutL = (1.0 - smoothstep(FootL.z * 0.35, FootL.z, DistL)) *
             step(0.5, FootL.w);
float CutR = (1.0 - smoothstep(FootR.z * 0.35, FootR.z, DistR)) *
             step(0.5, FootR.w);
float2 TrailL = TrailEndL.xy - TrailStartL.xy;
float2 TrailR = TrailEndR.xy - TrailStartR.xy;
float TrailAlongL = saturate(dot(AbsXY - TrailStartL.xy, TrailL) /
                             max(dot(TrailL, TrailL), 1.0));
float TrailAlongR = saturate(dot(AbsXY - TrailStartR.xy, TrailR) /
                             max(dot(TrailR, TrailR), 1.0));
float TrailDistL = distance(AbsXY, TrailStartL.xy + TrailL * TrailAlongL);
float TrailDistR = distance(AbsXY, TrailStartR.xy + TrailR * TrailAlongR);
float TrailCutL = (1.0 - smoothstep(TrailStartL.z * 0.35, TrailStartL.z, TrailDistL)) *
                  step(0.5, TrailStartL.w);
float TrailCutR = (1.0 - smoothstep(TrailStartR.z * 0.35, TrailStartR.z, TrailDistR)) *
                  step(0.5, TrailStartR.w);
float HeightScale = clamp(Enabled, 0.0, 10.0);
float LiveCut = max(max(CutL, CutR), max(TrailCutL, TrailCutR));
// Snow opacity is independent of displacement height. Scaling WPO must not sharpen or widen the
// snow-to-dirt blend (and scale zero means flat snow, not invisible snow).
// The separate constant-color shell must not replace the terrain material. Scaling bank coverage
// and the opacity feather by the same authored value yields smoothstep(0, 1, Bank*(1-LiveCut)):
// authored splat remains visible in gaps while mature bank cores can carry a readable silhouette.
float VisualShell = Bank * {SNOW_SHELL_OPACITY_FEATHER:g} * (1.0 - LiveCut);
// WPO is vertex-evaluated while opacity is pixel-evaluated. Keep the entire hidden shell a safe
// 2 cm off the authored terrain whenever snow exists, so interior pixels never expose the coarse
// triangle intersection pattern as their opacity fades.
float GeometrySeparation = step(0.0001, GeometryD) * (2.0 / 12.0);
// Taper the raised bank to ground level where COVERAGE fades (roads, gate boundaries, drift
// edges), or the displaced silhouette ends the snow as a full-height rounded cliff no opacity
// treatment can soften. Deliberately computed WITHOUT the live-leg/trail cut, so trails still
// carve only the visual mask and can never dent the geometry.
float GeoEdgeTaper = smoothstep(0.02, 0.14, Bank * {SNOW_SHELL_OPACITY_FEATHER:g});
float GeometryShell = max(GeometryBank * HeightScale, GeometrySeparation) * GeoEdgeTaper;
return float2(VisualShell, GeometryShell);
""")
    MEL.connect_material_expressions(abs_xy, "", shell, "AbsXY")
    MEL.connect_material_expressions(snow_uv, "", shell, "SnowUV")
    MEL.connect_material_expressions(depth, "R", shell, "Depth")
    MEL.connect_material_expressions(depth, "G", shell, "Compaction")
    MEL.connect_material_expressions(snow_cover, "", shell, "SnowCover")
    MEL.connect_material_expressions(wind, "", shell, "Wind")
    MEL.connect_material_expressions(enabled, "", shell, "Enabled")
    MEL.connect_material_expressions(normal_z, "", shell, "NormalZ")
    MEL.connect_material_expressions(foot_l, "", shell, "FootL")
    MEL.connect_material_expressions(foot_r, "", shell, "FootR")
    MEL.connect_material_expressions(knee_l, "", shell, "KneeL")
    MEL.connect_material_expressions(knee_r, "", shell, "KneeR")
    MEL.connect_material_expressions(trail_start_l, "", shell, "TrailStartL")
    MEL.connect_material_expressions(trail_end_l, "", shell, "TrailEndL")
    MEL.connect_material_expressions(trail_start_r, "", shell, "TrailStartR")
    MEL.connect_material_expressions(trail_end_r, "", shell, "TrailEndR")

    visual_shell = _expr(mat, unreal.MaterialExpressionComponentMask, -40, -20)
    visual_shell.set_editor_property("r", True); visual_shell.set_editor_property("g", False)
    visual_shell.set_editor_property("b", False); visual_shell.set_editor_property("a", False)
    geometry_shell = _expr(mat, unreal.MaterialExpressionComponentMask, -40, 100)
    geometry_shell.set_editor_property("r", False); geometry_shell.set_editor_property("g", True)
    geometry_shell.set_editor_property("b", False); geometry_shell.set_editor_property("a", False)
    MEL.connect_material_expressions(shell, "", visual_shell, "")
    MEL.connect_material_expressions(shell, "", geometry_shell, "")

    height_cm = _expr(mat, unreal.MaterialExpressionMultiply, 20, 80)
    MEL.connect_material_expressions(geometry_shell, "", height_cm, "A")
    height_scale = _expr(mat, unreal.MaterialExpressionConstant, -120, 180)
    height_scale.set_editor_property("r", 12.0)
    MEL.connect_material_expressions(height_scale, "", height_cm, "B")
    # Settled snow has vertical depth. Offsetting along each terrain polygon's normal pulls
    # adjoining angled faces apart and exposes a seam; world-up WPO keeps their shared edge welded.
    world_up = _expr(mat, unreal.MaterialExpressionConstant3Vector, 20, 180)
    world_up.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 0.0))
    wpo = _expr(mat, unreal.MaterialExpressionMultiply, 180, 140)
    MEL.connect_material_expressions(world_up, "", wpo, "A")
    MEL.connect_material_expressions(height_cm, "", wpo, "B")
    MEL.connect_material_property(wpo, "", MP.MP_WORLD_POSITION_OFFSET)
    opacity = _expr(mat, unreal.MaterialExpressionSmoothStep, 20, -20)
    MEL.connect_material_expressions(_expr(mat, unreal.MaterialExpressionConstant, -120, -40), "", opacity, "Min")
    opacity_max = _expr(mat, unreal.MaterialExpressionConstant, -120, 20)
    # Pair this with VisualShell's scale above; the ratio is normalized bank coverage.
    opacity_max.set_editor_property("r", SNOW_SHELL_OPACITY_FEATHER)
    MEL.connect_material_expressions(opacity_max, "", opacity, "Max")
    MEL.connect_material_expressions(visual_shell, "", opacity, "Value")
    # The engine DitherTemporalAA function leaks pixels at AlphaThreshold == 0: its screen-space
    # smoothing divides by derivative magnitudes that are zero for a constant threshold, and the
    # resulting non-finite mask survives clip() (NaN comparisons are false). With zero snow the
    # shell is also exactly coplanar with the terrain (GeometrySeparation gates on the same D),
    # so those surviving pixels rendered as bright cellular vein lines, streaks at grazing
    # angles, hard landblock-edge seams, and a milky film under the translucent water -- observed
    # live at Holtburg with a zero settlement gate under forced snowfall, with VisualShell
    # measured exactly 0 (a binary step probe on the live material) while the veins persisted.
    # No downstream multiply can gate a NaN away (NaN * 0 == NaN), so replace the engine function
    # with a deterministic temporal dither that returns a hard 0/1: exactly 0 kills the pixel,
    # anything else passes stochastically per pixel per frame and the temporal accumulator blends
    # it like DitherTemporalAA did. The threshold noise must match the engine's recipe -- the
    # tiled high-frequency noise TEXTURE sampled at pixel-aligned UVs and scrolled per TAA sample
    # index. Both procedural stand-ins failed visibly in the snow-to-ground blend band: a
    # viewport-UV hash read as static (TSR cannot converge it), and interleaved-gradient noise
    # left a woven moire residue (its diagonal ramps never fully converge under TSR).
    dither = _expr(mat, unreal.MaterialExpressionCustom, 180, -20)
    dither.set_editor_property("description", "Deterministic temporal dither (NaN-safe)")
    dither.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    dither.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    dither_inputs = []
    for input_name in ("Opacity", "AbsXY"):
        item = unreal.CustomInput()
        item.set_editor_property("input_name", input_name)
        dither_inputs.append(item)
    dither.set_editor_property("inputs", dither_inputs)
    # NO stochastic dither at all. Every screen-space variant failed live in the shell's very
    # wide fractional-opacity band: temporal scrolls blink (the accumulator sees changing
    # content), screen-stationary patterns shower-door smear under camera motion (history
    # reprojects with the world while the pattern stays glued to the screen), and a uniform
    # world-anchored cell hash reads as full-field confetti. Instead the coverage cutoff
    # compares VisualShell against a STATIC multi-octave world-anchored threshold noise: the
    # border becomes a fractal ragged fringe (4 cm bites over ~20-70 cm clumps) that traces the
    # drift-field contours and moves rigidly with the terrain -- a flat cutoff constant made
    # every facet-aligned edge a razor line. The second output is a rim factor that darkens the
    # last stretch of snow before the edge so the fringe reads as thinning cover. The hard 0/1
    # mask keeps the zero-snow NaN fix.
    # Interpolated value noise, not cell hashes: floor()-cell thresholds resolve into obvious
    # axis-aligned squares wherever the camera gets close. The octave mix matters as much as
    # the smoothness -- with only sub-30 cm octaves the whole fringe band filled with
    # uniform-scale confetti blobs, and the cheap dot-product hash added a visible diagonal
    # correlation streak. A dominant ~1.8 m octave shapes the fringe into actual drift-scale
    # islands; the ~35 cm and ~9 cm octaves only roughen their borders. The lattice is taken at
    # large-world precision with an arithmetic hash (AcWorldValueNoise2, #3975): a float absolute
    # position holds the 4-9 cm octaves only to a tenth of a cell far from the origin, and a sin
    # hash on its cell index degrades into correlated patterns.
    # A bare drift contour still ended the snow at full thickness -- a hard vinyl-sticker edge.
    # Inside a narrow band along the contour, ramp coverage DENSITY from solid to nothing
    # against fine noise: the border becomes a ragged thinning lace margin, while the interior
    # stays untouched solid cover. Everything remains a static function of world position.
    dither.set_editor_property("include_file_paths", [precision_field.INCLUDE])
    dither.set_editor_property("code", """
float Noise[4];
float CellsCm[4] = { 181.8, 35.7, 9.09, 3.85 };
[unroll]
for (int I = 0; I < 4; ++I)
{
    Noise[I] = AcWorldValueNoise2(LWCAbsXY, CellsCm[I], I);
}
float Threshold = 0.02 + 0.11 * (0.66 * Noise[0] + 0.34 * Noise[1]);
float Edge = Opacity - Threshold;
float Density = saturate(Edge * 12.0);
float FineLace = 0.6 * Noise[2] + 0.4 * Noise[3];
float Mask = (Edge > 0.0 && Density > FineLace) ? 1.0 : 0.0;
float Rim = saturate(Edge * 5.0);
return float2(Mask, Rim);
""")
    if not (MEL.connect_material_expressions(opacity, "", dither, "Opacity") and
            MEL.connect_material_expressions(abs_xy, "", dither, "AbsXY")):
        raise RuntimeError("failed to connect the snow shell coverage cutoff inputs")
    coverage_mask = _expr(mat, unreal.MaterialExpressionComponentMask, 330, -40)
    coverage_mask.set_editor_property("r", True); coverage_mask.set_editor_property("g", False)
    coverage_mask.set_editor_property("b", False); coverage_mask.set_editor_property("a", False)
    rim_mask = _expr(mat, unreal.MaterialExpressionComponentMask, 330, 40)
    rim_mask.set_editor_property("r", False); rim_mask.set_editor_property("g", True)
    rim_mask.set_editor_property("b", False); rim_mask.set_editor_property("a", False)
    MEL.connect_material_expressions(dither, "", coverage_mask, "")
    MEL.connect_material_expressions(dither, "", rim_mask, "")
    dither = coverage_mask
    if not MEL.connect_material_property(dither, "", MP.MP_OPACITY_MASK):
        raise RuntimeError("failed to connect the snow shell opacity mask")
    color = _expr(mat, unreal.MaterialExpressionConstant3Vector, 360, -100)
    color.set_editor_property("constant", unreal.LinearColor(0.78, 0.83, 0.88, 1.0))
    # Thin the fringe visually: the rim factor darkens the last stretch of snow before the
    # ragged cutoff so partial cover reads as tapering depth instead of a stamped-on layer.
    rim_floor = _expr(mat, unreal.MaterialExpressionConstant, 360, -40)
    rim_floor.set_editor_property("r", 0.6)
    rim_one = _expr(mat, unreal.MaterialExpressionConstant, 360, 20)
    rim_one.set_editor_property("r", 1.0)
    rim_fade = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 470, -20)
    MEL.connect_material_expressions(rim_floor, "", rim_fade, "A")
    MEL.connect_material_expressions(rim_one, "", rim_fade, "B")
    MEL.connect_material_expressions(rim_mask, "", rim_fade, "Alpha")
    color_rimmed = _expr(mat, unreal.MaterialExpressionMultiply, 560, -80)
    MEL.connect_material_expressions(color, "", color_rimmed, "A")
    MEL.connect_material_expressions(rim_fade, "", color_rimmed, "B")
    MEL.connect_material_property(color_rimmed, "", MP.MP_BASE_COLOR)
    rough = _expr(mat, unreal.MaterialExpressionConstant, 360, 0)
    rough.set_editor_property("r", 0.84)
    MEL.connect_material_property(rough, "", MP.MP_ROUGHNESS)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built snow shell material -> {obj}")
    return obj
