"""Classic-water stage of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): the authored water terrain-type masks,
wet capillary bank rim, Beer-Lambert shallow-water see-through, archetype-matched water palette,
and the ADR 0031 visible-owner cut against the dedicated water surface."""
import unreal
from import_assets_materials import (
    COASTAL_SURF_INCLUDE,
    RUNTIME_CONTENT_ROOT,
    WATER_BREEZE_FILM_HLSL,
    WATER_FRESH_BREEZE_HLSL,
    WATER_FRESH_DEEP_COLOR,
    WATER_FRESH_HORIZON_COLOR,
    WATER_FRESH_SHALLOW_COLOR,
    WATER_MARSH_DEEP_COLOR,
    WATER_MARSH_HORIZON_COLOR,
    WATER_MARSH_SHALLOW_COLOR,
    WATER_MF_DEEP_COLOR_FACTOR,
    WATER_OCEAN_CHOP_HLSL,
    WATER_RAIN_SPLASH_HLSL,
    WATER_SEA_DEEP_COLOR,
    WATER_SEA_HORIZON_COLOR,
    WATER_SEA_SHALLOW_COLOR,
    WATER_SHORE_COVERAGE_MARSH_HLSL,
    WATER_SHORE_FADE_TEXELS,
    WATER_SWAMP_FROTH_COLOR,
    WATER_SWAMP_MAT_HLSL,
    _coverage_default_texture,
    _shore_default_texture,
    _expr,
    build_wading_wake_node,
)

WATER_SHORE_CORE_CUT = 0.97
SHORE_ICE_INCLUDE = "/Plugin/AcBridge/Private/AcShoreIce.ush"
# The shallows' inputs from the sea surface's shore texture, and the channel each one reads (#9475).
SHORE_PLANE_PINS = {"ShoreType": "B", "ShoreProx": "G"}

# Terrain types used by the generated splat response (match TerrainBaker). The authored water
# types are the contiguous range 0x10 WaterRunning .. 0x14 WaterDeepSea (issue #1118) plus 0x16
# FauxWaterRunning below (issue #1164); the splat's classic-water mask covers that whole set and
# nothing else (0x15 forestfloor, 0x17 SeaSlime are not water).
TerrainBaker_WaterType = 0x10

TerrainBaker_WaterTypeLast = 0x14

# 0x16 FauxWaterRunning (98 vertices world-wide): waterfall pools, water in every visible sense
# (issue #1164 live inspection at 0xEA74). Not contiguous with the range above -- 0x15 is
# forestfloor -- so the splat ORs it in separately. 0x17 SeaSlime is a rock texture and stays out.
TerrainBaker_FauxWaterType = 0x16

# Default freshwater deep albedo (also kept as the WaterClassicPalette parameter default).
WATER_CLASSIC_PALETTE = WATER_FRESH_DEEP_COLOR


def type_range_mask(mat, slice_expr, first_type, last_type, y):
    MEL = unreal.MaterialEditingLibrary
    # 1 - saturate(max(first - t, t - last)): exactly 1 for integer t in [first, last], 0 outside.
    first_c = _expr(mat, unreal.MaterialExpressionConstant, 500, y + 50)
    first_c.set_editor_property("r", float(first_type))
    below = _expr(mat, unreal.MaterialExpressionSubtract, 500, y)
    MEL.connect_material_expressions(first_c, "", below, "A")
    MEL.connect_material_expressions(slice_expr, "", below, "B")
    last_c = _expr(mat, unreal.MaterialExpressionConstant, 600, y + 50)
    last_c.set_editor_property("r", float(last_type))
    above = _expr(mat, unreal.MaterialExpressionSubtract, 600, y)
    MEL.connect_material_expressions(slice_expr, "", above, "A")
    MEL.connect_material_expressions(last_c, "", above, "B")
    distance = _expr(mat, unreal.MaterialExpressionMax, 700, y)
    MEL.connect_material_expressions(below, "", distance, "A")
    MEL.connect_material_expressions(above, "", distance, "B")
    bounded = _expr(mat, unreal.MaterialExpressionClamp, 800, y)
    MEL.connect_material_expressions(distance, "", bounded, "")
    mask = _expr(mat, unreal.MaterialExpressionOneMinus, 900, y)
    MEL.connect_material_expressions(bounded, "", mask, "")
    return mask


# Issue #1164 follow-up: 0x16 FauxWaterRunning joins the water set. Inspected live at the
# 0xEA74 waterfall pool: it is the pool at the foot of a fall, authored as "faux" (no swim
# flag) beside 0x10 running water, and drew the retail tile as the one bright patch in a
# dark pool. Not contiguous with 0x10..0x14 (0x15 is forestfloor), so it is OR'd in as a
# one-type range. 0x17 SeaSlime was inspected the same day and is a mossy rock texture: out.
def water_type_mask(mat, slice_expr, y):
    MEL = unreal.MaterialEditingLibrary
    in_range = type_range_mask(mat, slice_expr, TerrainBaker_WaterType, TerrainBaker_WaterTypeLast, y)
    faux = type_range_mask(mat, slice_expr, TerrainBaker_FauxWaterType, TerrainBaker_FauxWaterType, y + 25)
    either = _expr(mat, unreal.MaterialExpressionMax, 950, y)
    MEL.connect_material_expressions(in_range, "", either, "A")
    MEL.connect_material_expressions(faux, "", either, "B")
    return either


def build_classic_water(mat, tools, wmask, base_idx, over_idx, wt_r, wt_g, base_s, over_s, final, skyopen):
    """Add the classic-water response, shallow-water see-through, wet bank rim, and ownership cut.
    Returns (final, final_weather, water_mask, dedicated_fraction, sea_mask, marsh_tint,
    wet_bank_rim, film_rough_add, water_clock, water_wind, water_rain, water_reduced)."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty

    # Use raw bilinear wt_r (NOT contrast_weight over_w) and raw road coverage wt_g (NOT
    # un-normalized contrast_weight road_w, which goes non-zero on bright retail water highlights
    # even when wt_g == 0 and punched bright cyan speckles through water).
    base_water = water_type_mask(mat, base_idx, 940)
    over_water = water_type_mask(mat, over_idx, 1040)
    ground_water = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 920, 980)
    MEL.connect_material_expressions(base_water, "", ground_water, "A")
    MEL.connect_material_expressions(over_water, "", ground_water, "B")
    MEL.connect_material_expressions(wt_r, "", ground_water, "Alpha")

    base_sea = type_range_mask(mat, base_idx, 0x12, TerrainBaker_WaterTypeLast, 1140)
    over_sea = type_range_mask(mat, over_idx, 0x12, TerrainBaker_WaterTypeLast, 1240)
    sea_mask = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 920, 1180)
    MEL.connect_material_expressions(base_sea, "", sea_mask, "A")
    MEL.connect_material_expressions(over_sea, "", sea_mask, "B")
    MEL.connect_material_expressions(wt_r, "", sea_mask, "Alpha")

    # ADR 0031 P2 visible-owner cut + Issue #7686 shared MarshTint from WaterCoverageValidity.B.
    # Evaluated before the shallow-water blend so both the terrain fringe and M_AcWaterSurface
    # read the exact same 3x3-continuous marsh tint with zero extra texture slots.
    water_owner = _expr(mat, unreal.MaterialExpressionScalarParameter, 1280, 1180)
    water_owner.set_editor_property("parameter_name", "WaterDedicatedOwner")
    water_owner.set_editor_property("default_value", 0.0)
    # Issue #7727: separate validity flag for the WaterRouteBoundary RGBA8 flowmap so classic
    # terrain-owned rivers (WaterDedicatedOwner = 0) still use the generated downstream field.
    water_flow_valid = _expr(mat, unreal.MaterialExpressionScalarParameter, 1280, 1220)
    water_flow_valid.set_editor_property("parameter_name", "WaterFlowMapValid")
    water_flow_valid.set_editor_property("default_value", 0.0)
    water_xform = _expr(mat, unreal.MaterialExpressionVectorParameter, 1280, 1260)
    water_xform.set_editor_property("parameter_name", "WaterOwnershipScale")
    water_xform.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    water_offset_param = _expr(mat, unreal.MaterialExpressionVectorParameter, 1280, 1340)
    water_offset_param.set_editor_property("parameter_name", "WaterOwnershipOffset")
    water_offset_param.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    water_scale = _expr(mat, unreal.MaterialExpressionComponentMask, 1440, 1240)
    water_scale.set_editor_property("r", True); water_scale.set_editor_property("g", True)
    water_scale.set_editor_property("b", False); water_scale.set_editor_property("a", False)
    water_offset = _expr(mat, unreal.MaterialExpressionComponentMask, 1440, 1320)
    water_offset.set_editor_property("r", True); water_offset.set_editor_property("g", True)
    water_offset.set_editor_property("b", False); water_offset.set_editor_property("a", False)
    MEL.connect_material_expressions(water_xform, "", water_scale, "")
    MEL.connect_material_expressions(water_offset_param, "", water_offset, "")
    water_uv_mul = _expr(mat, unreal.MaterialExpressionMultiply, 1600, 1240)
    MEL.connect_material_expressions(wmask, "", water_uv_mul, "A")
    MEL.connect_material_expressions(water_scale, "", water_uv_mul, "B")
    water_uv = _expr(mat, unreal.MaterialExpressionAdd, 1760, 1240)
    MEL.connect_material_expressions(water_uv_mul, "", water_uv, "A")
    MEL.connect_material_expressions(water_offset, "", water_uv, "B")
    water_uv_clamp = _expr(mat, unreal.MaterialExpressionClamp, 1900, 1240)
    MEL.connect_material_expressions(water_uv, "", water_uv_clamp, "")

    water_cov_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 2040, 1240)
    water_cov_obj.set_editor_property("parameter_name", "WaterCoverageValidity")
    water_cov_obj.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    # Issue #7727: shared directional river flowmap packed into WaterRouteBoundary.G/B/A
    # (already bound on every terrain MID by WriteWaterOwnershipMaterialState; Shared: Clamp
    # consumes zero extra sampler states and matches M_AcWaterSurface bit-for-bit).
    water_boundary = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 2040, 1400)
    water_boundary.set_editor_property("parameter_name", "WaterRouteBoundary")
    water_boundary.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    water_boundary.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    water_boundary.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
    MEL.connect_material_expressions(water_uv_clamp, "", water_boundary, "UVs")
    # The two local terrain slices can both be sand partway up an ocean bank.
    # Read the dedicated sheet's water type there, reusing its texture and UVs.
    water_shore = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 2040, 1560)
    water_shore.set_editor_property("parameter_name", "WaterShoreDistance")
    water_shore.set_editor_property("texture", unreal.load_asset(_shore_default_texture(tools)))
    water_shore.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    water_shore.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
    if not MEL.connect_material_expressions(water_uv_clamp, "", water_shore, "UVs"):
        raise RuntimeError("failed to connect terrain shore type UVs")
    water_fade_texels = _expr(mat, unreal.MaterialExpressionScalarParameter, 2040, 1320)
    water_fade_texels.set_editor_property("parameter_name", "WaterShoreFadeTexels")
    water_fade_texels.set_editor_property("default_value", WATER_SHORE_FADE_TEXELS)
    dedicated_fraction = _expr(mat, unreal.MaterialExpressionCustom, 2340, 1240)
    dedicated_fraction.set_editor_property("description", "Shoreline blurred coverage and marsh tint (shared with water surface)")
    dedicated_fraction.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    cov_marsh_out = unreal.CustomOutput()
    cov_marsh_out.set_editor_property("output_name", "MarshTint")
    cov_marsh_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    cov_flow_out = unreal.CustomOutput()
    cov_flow_out.set_editor_property("output_name", "FlowMask")
    cov_flow_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    coast_out = unreal.CustomOutput()
    coast_out.set_editor_property("output_name", "Coast")
    coast_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    dedicated_fraction.set_editor_property("additional_outputs", [cov_marsh_out, cov_flow_out, coast_out])
    dedicated_fraction_inputs = []
    for input_name in ("CovTex", "UV", "FadeTexels", "Owner"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        dedicated_fraction_inputs.append(ci)
    dedicated_fraction.set_editor_property("inputs", dedicated_fraction_inputs)
    dedicated_fraction.set_editor_property("code", WATER_SHORE_COVERAGE_MARSH_HLSL)
    if not (MEL.connect_material_expressions(water_cov_obj, "", dedicated_fraction, "CovTex") and
            MEL.connect_material_expressions(water_uv_clamp, "", dedicated_fraction, "UV") and
            MEL.connect_material_expressions(water_fade_texels, "", dedicated_fraction, "FadeTexels") and
            MEL.connect_material_expressions(water_owner, "", dedicated_fraction, "Owner")):
        raise RuntimeError("failed to connect terrain shoreline coverage")

    # Issue #7686: Wet capillary bank rim + Beer-Lambert shallow-water see-through + archetype
    # palette matching M_AcWaterSurface. WaterClassicPalette / WaterClassicPaletteStrength stay
    # wired so A/B toggling to the retail water tile (strength 0) still works.
    classic_palette = _expr(mat, unreal.MaterialExpressionVectorParameter, 1200, 1260)
    classic_palette.set_editor_property("parameter_name", "WaterClassicPalette")
    classic_palette.set_editor_property("default_value", unreal.LinearColor(*WATER_CLASSIC_PALETTE, 1.0))
    classic_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 1200, 1340)
    classic_strength.set_editor_property("parameter_name", "WaterClassicPaletteStrength")
    classic_strength.set_editor_property("default_value", 1.0)
    weather_mpc = unreal.load_asset(f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather")
    horizon_scale = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1200, 1420)
    horizon_scale.set_editor_property("collection", weather_mpc)
    horizon_scale.set_editor_property("parameter_name", "WaterHorizonTintScale")
    water_clock = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1200, 1460)
    water_clock.set_editor_property("collection", weather_mpc)
    water_clock.set_editor_property("parameter_name", "WaterWeatherClock")
    water_wind = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1200, 1500)
    water_wind.set_editor_property("collection", weather_mpc)
    water_wind.set_editor_property("parameter_name", "WaterSurfaceWind")
    rain_mpc = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1200, 1540)
    rain_mpc.set_editor_property("collection", weather_mpc)
    rain_mpc.set_editor_property("parameter_name", "RainIntensity")
    water_rain = _expr(mat, unreal.MaterialExpressionMultiply, 1320, 1540)
    MEL.connect_material_expressions(rain_mpc, "", water_rain, "A")
    MEL.connect_material_expressions(skyopen, "", water_rain, "B")
    water_reduced = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1200, 1560)
    water_reduced.set_editor_property("collection", weather_mpc)
    water_reduced.set_editor_property("parameter_name", "BiomeReducedMotion")
    cam_vec = _expr(mat, unreal.MaterialExpressionCameraVectorWS, 1200, 1580)
    wake_world_pos = _expr(mat, unreal.MaterialExpressionWorldPosition, 1020, 1660)
    wading_wake = build_wading_wake_node(
        mat, weather_mpc, wake_world_pos, wmask, water_clock, 1240, 1660, gate_node=ground_water)

    shallow_blend = _expr(mat, unreal.MaterialExpressionCustom, 1440, 1080)
    shallow_blend.set_editor_property("description", "Issue #7686 / #7739 wet bank rim, Beer-Lambert shallows and swamp mats")
    shallow_blend.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    sb_outputs = []
    for out_name, out_type in (
            ("WeatherColor", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ("WaterSurfaceMask", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("WetBankRim", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("MarshOut", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("FlowOut", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("FilmRoughAdd", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("SwampMatOut", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("SwampMatCover", unreal.CustomMaterialOutputType.CMOT_FLOAT1)):
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", out_type)
        sb_outputs.append(co)
    shallow_blend.set_editor_property("additional_outputs", sb_outputs)
    sb_inputs = []
    for input_name in ("A", "BaseCol", "OverCol", "BaseIsWater", "OverIsWater",
                       "GroundWater", "WtR", "RoadCov", "SeaMask", "BaseType", "OverType",
                       "CovMarsh", "Flow", "WaterOwner", "AbsXY", "ClassicPalette", "ClassicStrength",
                       "HorizonScale", "WaterClock", "WaterWind", "WaterRain", "Reduced", "CamVec",
                       "WakePush", "Coverage", *SHORE_PLANE_PINS):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        sb_inputs.append(ci)
    shallow_blend.set_editor_property("inputs", sb_inputs)
    shallow_blend.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE, SHORE_ICE_INCLUDE])
    shallow_blend.set_editor_property("code", shallow_water_code())
    for src, pin, dst in (
            (final, "", "A"),
            (base_s, "RGB", "BaseCol"),
            (over_s, "RGB", "OverCol"),
            (base_water, "", "BaseIsWater"),
            (over_water, "", "OverIsWater"),
            (ground_water, "", "GroundWater"),
            (wt_r, "", "WtR"),
            (wt_g, "", "RoadCov"),
            (sea_mask, "", "SeaMask"),
            (base_idx, "", "BaseType"),
            (over_idx, "", "OverType"),
            (dedicated_fraction, "MarshTint", "CovMarsh"),
            (dedicated_fraction, "FlowMask", "Flow"),
            (water_owner, "", "WaterOwner"),
            (wmask, "", "AbsXY"),
            (classic_palette, "RGB", "ClassicPalette"),
            (classic_strength, "", "ClassicStrength"),
            (horizon_scale, "", "HorizonScale"),
            (water_clock, "", "WaterClock"),
            (water_wind, "", "WaterWind"),
            (water_rain, "", "WaterRain"),
            (water_reduced, "", "Reduced"),
            (cam_vec, "", "CamVec"),
            (wading_wake, "WakePush", "WakePush"),
            (dedicated_fraction, "", "Coverage"),
            *((water_shore, channel, pin) for pin, channel in SHORE_PLANE_PINS.items())):
        if not MEL.connect_material_expressions(src, pin, shallow_blend, dst):
            raise RuntimeError(f"failed to connect terrain shallow water input {dst}")

    # Flatness-gated core-only ownership cut (ADR 0041 s5, the 0x1CBB canyon holes).
    terrain_cut_worldpos = _expr(mat, unreal.MaterialExpressionWorldPosition, 2440, 1320)
    terrain_owner = _expr(mat, unreal.MaterialExpressionCustom, 2580, 1240)
    terrain_owner.set_editor_property("description", "Flatness-gated core-only ownership cut (terrain keep)")
    terrain_owner.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    terrain_owner_inputs = []
    for input_name in ("Coverage", "WorldPos"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        terrain_owner_inputs.append(ci)
    terrain_owner.set_editor_property("inputs", terrain_owner_inputs)
    terrain_owner.set_editor_property(
        "code",
        "float3 FaceN = normalize(cross(ddy(WorldPos), ddx(WorldPos)));\n"
        "float Flat = smoothstep(0.85, 0.97, abs(FaceN.z));\n"
        "float Fraction = Coverage * Flat;\n"
        f"return Fraction > {WATER_SHORE_CORE_CUT} ? 0.0 : 1.0;")
    if not (MEL.connect_material_expressions(dedicated_fraction, "", terrain_owner, "Coverage") and
            MEL.connect_material_expressions(terrain_cut_worldpos, "", terrain_owner, "WorldPos")):
        raise RuntimeError("failed to connect water terrain-owner cut")
    MEL.connect_material_property(terrain_owner, "", MP.MP_OPACITY_MASK)
    return (
        shallow_blend,
        (shallow_blend, "WeatherColor"),
        (shallow_blend, "WaterSurfaceMask"),
        dedicated_fraction,
        sea_mask,
        (shallow_blend, "MarshOut"),
        (shallow_blend, "FlowOut"),
        (shallow_blend, "WetBankRim"),
        (shallow_blend, "FilmRoughAdd"),
        (shallow_blend, "SwampMatOut"),
        (shallow_blend, "SwampMatCover"),
        wading_wake,
        water_boundary,
        water_shore,
        water_flow_valid,
        water_clock,
        water_wind,
        water_rain,
        water_reduced,
    )


# Terrain water's normal: the sea surface's ripples levelled toward world up. apply_settled_snow refreshes it on every
# terrain master, so a change here needs no regional rebuild.
WATER_NORMAL_INCLUDES = [COASTAL_SURF_INCLUDE]
WATER_NORMAL_HLSL = """
float w = saturate(WaterMask);
[branch] if (w <= 1e-4) { return NormalIn; }
float motion = lerp(1.0, 0.35, saturate(Reduced));
float velScale = lerp(1.0, 0.4, saturate(Reduced));
float T = Clock * velScale;
float seaGate = saturate(SeaMask);
float seaAbyss = 0.0;
float marsh = saturate(MarshTint) * (1.0 - seaGate);
float flow = saturate(Flow) * (1.0 - seaGate);
float3 flowField = FlowField.gba;
float flowOwner = saturate(FlowOwner);
""" + WATER_FRESH_BREEZE_HLSL + WATER_OCEAN_CHOP_HLSL + """
float rainLevel = saturate(Rain);
""" + WATER_RAIN_SPLASH_HLSL + """
float matCover = saturate(SwampMatCover);
float2 baseWaterSlope = lerp(freshSlope, freshSlope * 0.72 + seaChopSlope, seaGate);
float2 totalSlope = (baseWaterSlope + rainSlope * lerp(1.0, 0.65, seaGate)) * motion * (1.0 - matCover * 0.78) + WakeGrad;
float3 r0 = Parameters.TangentToWorld[0];
float3 r1 = Parameters.TangentToWorld[1];
float3 r2 = Parameters.TangentToWorld[2];
float3 meshN = normalize(r2);
float levelGate = smoothstep(0.88, 0.96, saturate(meshN.z));
float3 worldWaterN = AcLevelWaterReflection(normalize(float3(-totalSlope.x, -totalSlope.y, 1.0)), Parameters.CameraVector);
// Exact 3x3 adjugate inverse of mul(T, TangentToWorld) = W so interpolated tangent bases
// always reconstruct the exact world-up ripple normal with zero seam across cell edges.
float3 c0 = cross(r1, r2);
float3 c1 = cross(r2, r0);
float3 c2 = cross(r0, r1);
float det = dot(r0, c0);
float3 tanUpN = (abs(det) > 1e-5)
    ? normalize(float3(dot(worldWaterN, c0), dot(worldWaterN, c1), dot(worldWaterN, c2)) * (det < 0.0 ? -1.0 : 1.0))
    : normalize(float3(dot(worldWaterN, r0), dot(worldWaterN, r1), dot(worldWaterN, meshN)));
float3 tanSlopeN = normalize(float3(-totalSlope.x, -totalSlope.y, 1.0));
float3 waterN = normalize(lerp(tanSlopeN, tanUpN, levelGate));
return normalize(lerp(NormalIn, waterN, w));
"""


def shallow_water_code(winter="0.0"):
    """The base splat compiles before apply_settled_snow binds the season collection."""
    return f"""
float bt = round(BaseType);
float ot = round(OverType);
float bm = (bt == 4.0 || bt == 24.0) ? 1.0 : (bt == 5.0 ? 0.72 : (bt == 23.0 ? 0.65 : 0.0));
float om = (ot == 4.0 || ot == 24.0) ? 1.0 : (ot == 5.0 ? 0.72 : (ot == 23.0 ? 0.65 : 0.0));
float sea = saturate(SeaMask);
float seaGate = sea;
// Use the smooth 3x3-continuous CovMarsh plane whenever a dedicated water ownership texture is
// bound so M_AcTerrainSplat / M_WetlandMarsh match M_AcWaterSurface with zero hard cell-grid
// jumps; fall back to bilinearly weighted BaseType/OverType only on classic-only landblocks.
float localMarsh = lerp(bm, om, saturate(WtR));
float marsh = lerp(localMarsh, saturate(CovMarsh), saturate(WaterOwner)) * (1.0 - sea);
float bf = (bt == 16.0 || bt == 22.0) ? 1.0 : 0.0;
float of = (ot == 16.0 || ot == 22.0) ? 1.0 : 0.0;
float localFlow = (BaseIsWater < 0.5 && OverIsWater > 0.5) ? of
    : ((OverIsWater < 0.5 && BaseIsWater > 0.5) ? bf : lerp(bf, of, saturate(WtR)));
float flow = lerp(localFlow, saturate(Flow), saturate(WaterOwner)) * (1.0 - sea);
MarshOut = marsh;
FlowOut = flow;
// The sea surface takes over from these shallows at a hard cut. Move from the local splat types to the planes
// it reads before that cut, so the two agree there (#9475). Classic-only tiles have no such planes.
float coastWeight = lerp(sea, saturate(Coverage), saturate(WaterOwner));
float sharedPlanes = saturate(WaterOwner) * smoothstep(0.30, 0.50, saturate(Coverage));
float seaShare = AcSeaShare(ShoreType, saturate(Flow), saturate(Coverage));
float seaTint = lerp(sea, seaShare, sharedPlanes);
float roadCut = 1.0 - smoothstep(0.02, 0.25, saturate(RoadCov));
float rawW = saturate(GroundWater) * roadCut;
float n1 = AcWorldValueNoise2(LWCAbsXY, 240.0, 0.0);
float n2 = AcWorldValueNoise2(LWCAbsXY, 85.0, 1.0);
float n = n1 * 0.6 + n2 * 0.4;
float wRaw = saturate(rawW + (n - 0.5) * 0.07 * smoothstep(0.0, 0.14, rawW) * (1.0 - smoothstep(0.78, 1.0, rawW)));
// Capillary wet-bank discoloration rim right above the waterline (wider wave-washed wet swash
// sand strip on ocean beaches, compact capillary rim on inland rivers/ponds).
float wetRimFresh = smoothstep(0.012, 0.13, wRaw) * (1.0 - smoothstep(0.24, 0.42, wRaw));
float wetRimSea = smoothstep(0.004, 0.08, wRaw) * (1.0 - smoothstep(0.26, 0.46, wRaw));
float wetRim = lerp(wetRimFresh, wetRimSea, sea) * saturate(ClassicStrength);
WetBankRim = wetRim;
// Water surface boundary starts cleanly after the wet bank rim.
float waterSurf = smoothstep(0.18, 0.34, wRaw);
WaterSurfaceMask = waterSurf;
float3 dryToWetBank = A * lerp(1.0, lerp(0.44, 0.48, sea), wetRim);
FilmRoughAdd = 0.0;
SwampMatOut = 0.0;
SwampMatCover = 0.0;
// Skip all water palette, breeze film, swamp mat, and bank froth ALU on dry land pixels
// (including dry Sawato swamp dirt where marsh == 1.0 but waterSurf == 0.0).
[branch] if (waterSurf <= 1e-4)
{{
    WeatherColor = dryToWetBank;
    return dryToWetBank;
}}
// Beer-Lambert shallow transmittance: use pure non-water bank slice once inside the water so
// bright cyan retail water pixels never bleed into the submerged bed, while staying continuous
// with authored bank materials (Holtburg turf, marsh clay, desert sand) right at the waterline.
float bothWater = step(0.5, BaseIsWater) * step(0.5, OverIsWater);
float3 pureBankSlice = (BaseIsWater < 0.5 && OverIsWater > 0.5) ? BaseCol : ((OverIsWater < 0.5 && BaseIsWater > 0.5) ? OverCol : A);
float3 bedSrc = lerp(A, pureBankSlice, smoothstep(0.14, 0.40, wRaw));
float depth01 = saturate((wRaw - 0.18) / 0.76);
float extinction = lerp(lerp(2.8, 7.0, marsh), 1.38, sea);
float transmittance = exp(-depth01 * extinction) * (1.0 - smoothstep(0.86, 0.99, depth01)) * (1.0 - bothWater);
// The sea surface is opaque: let the last of the bed go before its cut at 0.735 coverage.
transmittance *= 1.0 - sharedPlanes * seaShare * smoothstep(0.50, 0.72, coastWeight);
float3 bedTint = lerp(lerp(float3(0.86, 0.96, 0.92), float3(0.70, 0.66, 0.40), marsh), float3(0.78, 0.98, 0.92), sea);
float3 bedCol = bedSrc * lerp(lerp(0.54, 0.72, sea), lerp(0.34, 0.46, sea), depth01) * bedTint;
float motion = lerp(1.0, 0.35, saturate(Reduced));
float T = WaterClock * motion;
float windSpeed = saturate(length(WaterWind.xy));
float2 windDrift = WaterWind.zw;
float rainLevel = saturate(WaterRain);
float3 seaDeep = float3({WATER_SEA_DEEP_COLOR[0]}, {WATER_SEA_DEEP_COLOR[1]}, {WATER_SEA_DEEP_COLOR[2]});
float3 seaShallow = float3({WATER_SEA_SHALLOW_COLOR[0]}, {WATER_SEA_SHALLOW_COLOR[1]}, {WATER_SEA_SHALLOW_COLOR[2]});
float3 seaHoriz = float3({WATER_SEA_HORIZON_COLOR[0]}, {WATER_SEA_HORIZON_COLOR[1]}, {WATER_SEA_HORIZON_COLOR[2]});
float3 freshDeep = ClassicPalette;
float3 freshShallow = float3({WATER_FRESH_SHALLOW_COLOR[0]}, {WATER_FRESH_SHALLOW_COLOR[1]}, {WATER_FRESH_SHALLOW_COLOR[2]});
float3 freshHoriz = float3({WATER_FRESH_HORIZON_COLOR[0]}, {WATER_FRESH_HORIZON_COLOR[1]}, {WATER_FRESH_HORIZON_COLOR[2]});
float3 marshDeep = float3({WATER_MARSH_DEEP_COLOR[0]}, {WATER_MARSH_DEEP_COLOR[1]}, {WATER_MARSH_DEEP_COLOR[2]});
float3 marshShallow = float3({WATER_MARSH_SHALLOW_COLOR[0]}, {WATER_MARSH_SHALLOW_COLOR[1]}, {WATER_MARSH_SHALLOW_COLOR[2]});
float3 marshHoriz = float3({WATER_MARSH_HORIZON_COLOR[0]}, {WATER_MARSH_HORIZON_COLOR[1]}, {WATER_MARSH_HORIZON_COLOR[2]});
float3 frothCol = float3({WATER_SWAMP_FROTH_COLOR[0]}, {WATER_SWAMP_FROTH_COLOR[1]}, {WATER_SWAMP_FROTH_COLOR[2]});
float3 deepCol = lerp(lerp(freshDeep, marshDeep, marsh), seaDeep, seaTint);
float3 shallowCol = lerp(lerp(freshShallow, marshShallow, marsh), seaShallow, seaTint);
float3 horizCol = lerp(lerp(freshHoriz, marshHoriz, marsh), seaHoriz, seaTint);
float3 waterCol = lerp(deepCol, shallowCol, lerp((1.0 - depth01) * lerp(0.50, 0.88, marsh), lerp(0.68, 0.96, 1.0 - depth01), seaTint));
""" + WATER_BREEZE_FILM_HLSL + """
waterCol = lerp(waterCol, marshShallow * 1.15, filmPatch * marsh * 0.32);
float shoalDistance = lerp(AcBeachDistance(coastWeight), AcShoalDistance(coastWeight, ShoreProx), saturate(WaterOwner));
waterCol = AcShoalColor(waterCol, LWCAbsXY, shoalDistance,
    lerp(smoothstep(0.10, 0.42, sea), seaShare, sharedPlanes) * (1.0 - smoothstep(0.97, 1.0, coastWeight)), T, CamVec.z, HorizonScale);
FilmRoughAdd = breezeRough;
float fresnel = lerp(0.03, 1.0, pow(1.0 - saturate(abs(CamVec.z)), 3.5)) * lerp(1.0, 0.72, marsh);
waterCol = lerp(waterCol, horizCol * saturate(HorizonScale), fresnel);
float3 submergedMix = lerp(waterCol, bedCol, transmittance);
float4 wakePush = WakePush;
""" + WATER_SWAMP_MAT_HLSL + f"""
// Tight organic tannin froth/scum ribbon tucked along stagnant marsh clay banks (strictly inside
// the shallow terrain shore band, well outside the Coverage == 0.97 cut).
float bankFrothBand = smoothstep(0.21, 0.31, wRaw) * (1.0 - smoothstep(0.34, 0.47, wRaw));
float bankFroth = 0.0;
[branch] if (bankFrothBand > 0.005 && marsh > 0.38)
{{
    float2 bankDriftCm = -windDrift * 2.0;
    float bankFrothPocket = smoothstep(0.48, 0.78, AcWorldValueNoise2(LWCAbsXY, 200.0, (bankDriftCm - wakePush.xy) / 200.0, 41.0));
    float bankFrothLace = smoothstep(0.46, 0.78, AcWorldValueNoise2(LWCAbsXY, 16.0, bankDriftCm / 16.0, 42.0) * 0.55 + AcWorldValueNoise2(LWCAbsXY, 8.0, bankDriftCm / 8.0, 44.0) * 0.45);
    bankFroth = bankFrothBand * bankFrothPocket * bankFrothLace * smoothstep(0.40, 0.78, marsh) * (1.0 - smoothstep(0.15, 0.70, flow)) * (1.0 - saturate(wakePush.w) * 0.90) * 0.48;
}}
float totalFroth = saturate(max(swampFrothMask, bankFroth));
// Classic terrain can own both banks of a channel without a dedicated lake surface.
// Fade its copy of the duckweed too. Use the pond ice right at the Classic waterline.
float dormancy = saturate({winter}) * (1.0 - sea);
[branch] if (dormancy > 0.0 && marsh > 0.0)
{{
    swampMatMask *= 1.0 - dormancy;
    totalFroth *= 1.0 - dormancy;
    float channel = smoothstep(0.28, 0.52, marsh);
    [branch] if (channel > 0.0 && flow < 0.60 && wRaw < 0.62)
    {{
        // Here water starts at 0.18, reaching full strength at 0.34. Map its
        // midpoint onto the pond bank and fade the ice with the water itself.
        // Use the derived freshwater class (77/255) for these inland shallows.
        float4 ice = AcShoreIceBand(LWCAbsXY, dormancy, max(0.48, wRaw + 0.195),
            0.30, 0.0, marsh, flow, 0.0);
        float3 iceNormal;
        float iceRough, iceSpec;
        float3 glass = AcShoreIceSurface(LWCAbsXY, ice, submergedMix, float3(0, 0, 1),
            0.0, 0.0, iceNormal, iceRough, iceSpec);
        float iceMask = ice.x * channel;
        submergedMix = lerp(submergedMix, glass, iceMask);
        // The fringe optics node adds the 0.075 water base after this film offset.
        FilmRoughAdd = lerp(FilmRoughAdd, iceRough - 0.075, iceMask);
    }}
}}
submergedMix = lerp(submergedMix, swampMatCol, swampMatMask);
submergedMix = lerp(submergedMix, frothCol, totalFroth);
SwampMatOut = saturate(swampMatMask + totalFroth * 0.85) * waterSurf;
SwampMatCover = swampMatMask;
float blendAlpha = waterSurf * saturate(ClassicStrength);
float3 outCol = lerp(dryToWetBank, submergedMix, blendAlpha);
WeatherColor = lerp(dryToWetBank, submergedMix * {1.0 / WATER_MF_DEEP_COLOR_FACTOR}, blendAlpha);
return outCol;
"""
