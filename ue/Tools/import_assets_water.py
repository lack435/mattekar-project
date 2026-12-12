"""Water material builders for the AC->UE importer (domain module of import_assets.py).
Verbatim code motion out of import_assets.py; shares helpers/constants via
import_assets_materials."""
import os
import sys
_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import unreal
import precision_field
from import_assets_materials import (
    COASTAL_SURF_INCLUDE,
    RUNTIME_CONTENT_ROOT,
    WATER_BREEZE_FILM_HLSL,
    WATER_FOAM_COLOR,
    WATER_FRESH_BREEZE_HLSL,
    WATER_FRESH_DEEP_COLOR,
    WATER_FRESH_HORIZON_COLOR,
    WATER_FRESH_SHALLOW_COLOR,
    WATER_MARSH_DEEP_COLOR,
    WATER_MARSH_HORIZON_COLOR,
    WATER_MARSH_SHALLOW_COLOR,
    WATER_OCEAN_CHOP_HLSL,
    WATER_RAIN_SPLASH_HLSL,
    WATER_SEA_ABYSS_COLOR,
    WATER_SEA_CREST_SSS_COLOR,
    WATER_SEA_DEEP_COLOR,
    WATER_SEA_HORIZON_COLOR,
    WATER_SEA_SHALLOW_COLOR,
    WATER_SHORE_COVERAGE_HLSL,
    WATER_SHORE_COVERAGE_MARSH_HLSL,
    WATER_SHORE_FADE_TEXELS,
    WATER_SWAMP_FROTH_COLOR,
    WATER_SWAMP_MAT_HLSL,
    WATER_WAKE_CRUMBS,
    _coverage_default_texture,
    _expr,
    _fresh_material,
    _shore_default_texture,
    build_wading_wake_node,
)

WATER_FOAM_BLUR_TEXELS = 4.0

WATER_SHORE_RAISE_CM = 3.0

WATER_SHORE_KEEP_WATER_HLSL = """
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
float seaGate = smoothstep(0.32, 0.42, typeW);
// Choose a single visible surface before raising the ocean swell.
// Alternating pixels between two heights leaves a second set of bubbles.
return Coverage >= lerp(0.965, 0.735, seaGate) ? 1.0 : 0.0;
"""

# Issue #1118 wave-trough floor: the dedicated mesh is one vertex per cell of
# WATER_TEXELS_PER_CELL ownership texels (tools/water/reconstruction_v1.py: CONTROL_SIDE 128
# texels per CELL_SIDE 8 cells), and vertices sit on texel boundaries. The waves node scans
# +-1 cell with taps every 2 texels (WATER_TROUGH_TAPS_PER_CELL per cell), bilinear at texel
# boundaries, so every texel of the footprint lands in exactly one tap's 2x2 average and a single
# zero texel is seen. 17x17 = 289 vertex-stage taps per vertex on 81 vertices per tile.
WATER_TEXELS_PER_CELL = 16

WATER_TROUGH_TAPS_PER_CELL = WATER_TEXELS_PER_CELL // 2

WATER_TROUGH_INTERIOR_MIN = 0.999

# Issue #1581: path crumbs (imported from import_assets_materials; re-exported here for callers).

# ADR 0031 P5B reviewed underwater bodies. The underwater base-boundary pass (section 8) enables
# only over bodies listed here, reviewed bridge/building-free. P5B's live per-body art review
# provisioned dedicated water over production landblocks and reviewed the eligible surfaces; the
# Ocean/Lake/Pond reference bodies (the only classes the pass admits -- River/Wetland are
# class-disabled) were clear of overhead structures at the reviewed vantage, and the runtime
# overlap+ray gate is the per-frame backstop. Body ids are the P5A whole-world reconstruction
# FMattekarWaterBodyId digests, stable while the P5A classifier config is frozen; a classifier
# re-key regenerates these ids and this list must be regenerated with them.
WATER_UNDERWATER_REVIEWED_BODIES = (
    ("5a68f9933a9f22710cd0933a6f1297e284e048387002b152dbe96f5678aafc71",
     "Ocean/coastal (P5A component 0)"),
    ("9f7fb7524aaa0b0ca1fbc8637a5c5dc6ac550867b3efdca3da4a19401f858596",
     "Lake (P5A component 1)"),
    ("9336657439557b1c7c70885013cdcbd5265510e0a5d69139b5f54d8768d2b3ad",
     "Pond/pool (P5A component 5)"),
)

def build_water_surface_material(tools, world_mpc_obj, weather_mpc_obj,
                                 mat_path=f"{RUNTIME_CONTENT_ROOT}/Water",
                                 mat_name="M_AcWaterSurface"):
    """Build the dedicated water surface master.

    ACWT owns geometry/base height and ACWM owns the exact complementary visibility fraction.
    P3A adds body-class analytic waves (WorldPositionOffset + wave normal) driven by per-MID
    recipe params; the ownership transaction and the no-collision/no-gameplay contract are
    unchanged. Rain rings, wakes, and foam are later slices. The weather clock every wave and
    foam term advances on is read from MPC_AcWeather.WaterWeatherClock (issue #1268), so the
    runtime writes it once per frame rather than once per water MID.
    """
    if not weather_mpc_obj:
        raise RuntimeError("water surface material requires MPC_AcWeather (WaterWeatherClock)")
    mat, obj = _fresh_material(tools, mat_name, mat_path)
    if mat is None:
        raise RuntimeError(f"failed to create or refresh water material {obj}")
    mat.set_editor_property("max_world_position_offset_displacement", 200.0)
    mat.set_editor_property("has_pixel_animation", True)
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    from_asset = unreal.SamplerSourceMode.SSM_FROM_TEXTURE_ASSET

    wp = _expr(mat, unreal.MaterialExpressionWorldPosition, -900, -120)
    xy = _expr(mat, unreal.MaterialExpressionComponentMask, -760, -120)
    xy.set_editor_property("r", True); xy.set_editor_property("g", True)
    xy.set_editor_property("b", False); xy.set_editor_property("a", False)
    MEL.connect_material_expressions(wp, "", xy, "")
    # Large-world absolute XY: graph math on it stays exact; custom nodes read the float form for the
    # metre-scale wave phases and the exact LWCAbsXY for the foam and phase-bend noise (#3975).
    # Material and geometry share the rest position. Reading the displaced point in the
    # pixel shader would slide both the normals and the foam back off the overturned lip.
    def rest_position_node(cls, x, y):
        node = _expr(mat, cls, x, y)
        if cls == unreal.MaterialExpressionWorldPosition:
            node.set_editor_property("world_position_shader_offset",
                                     unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        return node

    absolute_pos = precision_field.add_world_position_cm(rest_position_node, world_mpc_obj, -760, -260)
    absolute_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -620, -120)
    absolute_xy.set_editor_property("r", True); absolute_xy.set_editor_property("g", True)
    absolute_xy.set_editor_property("b", False); absolute_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(absolute_pos, "", absolute_xy, "")

    xform = _expr(mat, unreal.MaterialExpressionVectorParameter, -620, 20)
    xform.set_editor_property("parameter_name", "WaterOwnershipScale")
    xform.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    offset_param = _expr(mat, unreal.MaterialExpressionVectorParameter, -620, 100)
    offset_param.set_editor_property("parameter_name", "WaterOwnershipOffset")
    offset_param.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    scale = _expr(mat, unreal.MaterialExpressionComponentMask, -460, 0)
    scale.set_editor_property("r", True); scale.set_editor_property("g", True)
    scale.set_editor_property("b", False); scale.set_editor_property("a", False)
    offset = _expr(mat, unreal.MaterialExpressionComponentMask, -460, 80)
    offset.set_editor_property("r", True); offset.set_editor_property("g", True)
    offset.set_editor_property("b", False); offset.set_editor_property("a", False)
    MEL.connect_material_expressions(xform, "", scale, "")
    MEL.connect_material_expressions(offset_param, "", offset, "")
    uv_mul = _expr(mat, unreal.MaterialExpressionMultiply, -300, -60)
    MEL.connect_material_expressions(absolute_xy, "", uv_mul, "A")
    MEL.connect_material_expressions(scale, "", uv_mul, "B")
    uv_add = _expr(mat, unreal.MaterialExpressionAdd, -160, -60)
    MEL.connect_material_expressions(uv_mul, "", uv_add, "A")
    MEL.connect_material_expressions(offset, "", uv_add, "B")
    uv = _expr(mat, unreal.MaterialExpressionClamp, -20, -60)
    MEL.connect_material_expressions(uv_add, "", uv, "")

    coverage = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 120, -80)
    coverage.set_editor_property("parameter_name", "WaterCoverageValidity")
    coverage.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    coverage.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    coverage.set_editor_property("sampler_source", from_asset)
    MEL.connect_material_expressions(uv, "", coverage, "UVs")
    boundary = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 120, 80)
    boundary.set_editor_property("parameter_name", "WaterRouteBoundary")
    boundary.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    boundary.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    boundary.set_editor_property("sampler_source", from_asset)
    MEL.connect_material_expressions(uv, "", boundary, "UVs")
    # ADR 0031 P4B: exact shore-distance plane in R (0 = shoreline, 1 = far; the vertex-stage
    # wave fade reads it). Issue #1119: G is the runtime shore-proximity plane
    # (UAcWorldStreamer::BuildWaterLandProximityPlane; 1 on the terrain waterline, 0 a cell and
    # a half away) that drives the shore foam below; the white default reads "waterline here" =
    # foam allowed, the pre-#1119 behaviour.
    shore = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 120, 200)
    shore.set_editor_property("parameter_name", "WaterShoreDistance")
    shore.set_editor_property("texture", unreal.load_asset(_shore_default_texture(tools)))
    shore.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    shore.set_editor_property("sampler_source", from_asset)
    MEL.connect_material_expressions(uv, "", shore, "UVs")
    shore_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 120, 260)
    shore_obj.set_editor_property("parameter_name", "WaterShoreDistance")
    shore_obj.set_editor_property("texture", unreal.load_asset(_shore_default_texture(tools)))
    valid_coverage = _expr(mat, unreal.MaterialExpressionMultiply, 300, -80)
    MEL.connect_material_expressions(coverage, "R", valid_coverage, "A")
    MEL.connect_material_expressions(coverage, "G", valid_coverage, "B")
    owner = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, -180)
    owner.set_editor_property("parameter_name", "WaterDedicatedOwner")
    owner.set_editor_property("default_value", 0.0)
    # Keep the water cut inside the terrain coverage overlap. Both surfaces
    # use the same four samples to place the last row of foam.
    fade_texels = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, -260)
    fade_texels.set_editor_property("parameter_name", "WaterShoreFadeTexels")
    fade_texels.set_editor_property("default_value", WATER_SHORE_FADE_TEXELS)
    cov_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 300, -340)
    cov_obj.set_editor_property("parameter_name", "WaterCoverageValidity")
    cov_obj.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    edge_cov = _expr(mat, unreal.MaterialExpressionCustom, 460, -120)
    edge_cov.set_editor_property("description", "Shoreline blurred coverage, marsh tint and flow (shared 1:1 with terrain)")
    edge_cov.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    edge_cov_outputs = []
    for out_name in ("MarshTint", "FlowMask"):
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        edge_cov_outputs.append(co)
    coast = unreal.CustomOutput()
    coast.set_editor_property("output_name", "Coast")
    coast.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    edge_cov.set_editor_property("additional_outputs", edge_cov_outputs + [coast])
    edge_cov_inputs = []
    for input_name in ("CovTex", "UV", "FadeTexels", "Owner"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        edge_cov_inputs.append(ci)
    edge_cov.set_editor_property("inputs", edge_cov_inputs)
    edge_cov.set_editor_property("code", WATER_SHORE_COVERAGE_MARSH_HLSL)
    if not (MEL.connect_material_expressions(cov_obj, "", edge_cov, "CovTex") and
            MEL.connect_material_expressions(uv, "", edge_cov, "UV") and
            MEL.connect_material_expressions(fade_texels, "", edge_cov, "FadeTexels") and
            MEL.connect_material_expressions(owner, "", edge_cov, "Owner")):
        raise RuntimeError("failed to connect dedicated water shoreline coverage")
    water_keep = _expr(mat, unreal.MaterialExpressionCustom, 620, -80)
    water_keep.set_editor_property("description", "Shoreline coverage (water keep)")
    water_keep.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    water_keep_inputs = []
    for input_name in ("Coverage", "TypeWeight", "TypeWeightEnabled"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        water_keep_inputs.append(ci)
    water_keep.set_editor_property("inputs", water_keep_inputs)
    water_keep.set_editor_property("code", WATER_SHORE_KEEP_WATER_HLSL)
    if not (MEL.connect_material_expressions(edge_cov, "", water_keep, "Coverage") and
            MEL.connect_material_expressions(shore, "B", water_keep, "TypeWeight")):
        raise RuntimeError("failed to connect dedicated water opacity")
    MEL.connect_material_property(water_keep, "", MP.MP_OPACITY_MASK)

    rendition = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 200)
    rendition.set_editor_property("parameter_name", "WaterEffectiveRendition")
    rendition.set_editor_property("default_value", 1.0)
    quality = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 260)
    quality.set_editor_property("parameter_name", "WaterQuality")
    quality.set_editor_property("default_value", 2.0)
    horizon_scale = _expr(mat, unreal.MaterialExpressionCollectionParameter, 360, 260)
    horizon_scale.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    horizon_scale.set_editor_property("parameter_name", "WaterHorizonTintScale")
    cam_vec = _expr(mat, unreal.MaterialExpressionCameraVectorWS, 500, 330)
    # Issue #7686 / #7739: body- and biome-aware water palette (ocean, clear freshwater, murky
    # marsh), organic surface-film roughness breakup, and clustered stagnant-swamp duckweed/algae
    # mats with wispy tan tannin froth and wading-wake parting. Uses the exact same CameraVectorWS
    # Fresnel and WATER_SWAMP_MAT_HLSL as M_AcTerrainSplat so sloped cells and mats match 1:1.
    water_palette = _expr(mat, unreal.MaterialExpressionCustom, 560, 180)
    water_palette.set_editor_property("description", "Issue #7686 / #7739 archetype water palette, swamp mats and froth")
    water_palette.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    film_rough_out = unreal.CustomOutput()
    film_rough_out.set_editor_property("output_name", "FilmRoughAdd")
    film_rough_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    marsh_out = unreal.CustomOutput()
    marsh_out.set_editor_property("output_name", "MarshOut")
    marsh_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    swamp_mat_out = unreal.CustomOutput()
    swamp_mat_out.set_editor_property("output_name", "SwampMatOut")
    swamp_mat_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    swamp_cover_out = unreal.CustomOutput()
    swamp_cover_out.set_editor_property("output_name", "SwampMatCover")
    swamp_cover_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    abyss_out = unreal.CustomOutput()
    abyss_out.set_editor_property("output_name", "AbyssOut")
    abyss_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    water_palette.set_editor_property(
        "additional_outputs", [film_rough_out, marsh_out, swamp_mat_out, swamp_cover_out, abyss_out])
    palette_inputs = []
    for input_name in ("Rendition", "TypeWeight", "TypeWeightEnabled", "ClassGate",
                       "ShoreProx", "MarshTint", "Flow", "Coverage", "HorizonScale",
                       "CamVec", "AbsXY", "Clock", "Reduced", "Wind", "Rain", "WakePush",
                       "Crest01", "SurfShadow", "DropOff"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        palette_inputs.append(ci)
    water_palette.set_editor_property("inputs", palette_inputs)
    water_palette.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
    water_palette.set_editor_property("code", f"""
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
// 8-bit UNORM quantizes 0.30 freshwater to 77/255 = 0.30196; start seaGate above 0.32 so
// inland rivers and lakes never leak ocean palette, swell, or surf foam.
float seaGate = smoothstep(0.32, 0.42, typeW) * smoothstep(0.75, 0.95, saturate(ClassGate));
float marsh = saturate(MarshTint) * (1.0 - seaGate);
float flow = saturate(Flow) * (1.0 - seaGate);
// Issue #7768: diegetic abyssal drop-off shelf packed in WaterShoreDistance.A (0 = passable,
// 0.5 = exact bWholeBlockWet impassable landblock boundary, 1.0 = deep abyss). Subtle ~1.2 m
// organic contour noise keeps the drop-off reading like a natural underwater shelf edge while
// staying truthful to the real physics wall.
float rawDrop = saturate(DropOff);
float dropWarp = (AcWorldValueNoise2(LWCAbsXY, 900.0, 53.0) * 0.65 + AcWorldValueNoise2(LWCAbsXY, 320.0, 54.0) * 0.35 - 0.5) * 0.18;
float dropField = rawDrop + dropWarp;
float abyssMask = smoothstep(0.32, 0.60, dropField) * saturate(TypeWeightEnabled);
float shelfEdge = smoothstep(0.34, 0.50, dropField) * (1.0 - smoothstep(0.50, 0.66, dropField)) * saturate(TypeWeightEnabled);
float shallow = smoothstep(0.30, 0.96, saturate(ShoreProx));
float shallowSeaType = 1.0 - smoothstep(0.55, 0.94, typeW);
float motion = lerp(1.0, 0.35, saturate(Reduced));
float T = Clock * motion;
float3 seaDeep = float3({WATER_SEA_DEEP_COLOR[0]}, {WATER_SEA_DEEP_COLOR[1]}, {WATER_SEA_DEEP_COLOR[2]});
float3 seaShallow = float3({WATER_SEA_SHALLOW_COLOR[0]}, {WATER_SEA_SHALLOW_COLOR[1]}, {WATER_SEA_SHALLOW_COLOR[2]});
float3 seaHoriz = float3({WATER_SEA_HORIZON_COLOR[0]}, {WATER_SEA_HORIZON_COLOR[1]}, {WATER_SEA_HORIZON_COLOR[2]});
float3 seaAbyss = float3({WATER_SEA_ABYSS_COLOR[0]}, {WATER_SEA_ABYSS_COLOR[1]}, {WATER_SEA_ABYSS_COLOR[2]});
float3 seaCrestSss = float3({WATER_SEA_CREST_SSS_COLOR[0]}, {WATER_SEA_CREST_SSS_COLOR[1]}, {WATER_SEA_CREST_SSS_COLOR[2]});
float3 freshDeep = float3({WATER_FRESH_DEEP_COLOR[0]}, {WATER_FRESH_DEEP_COLOR[1]}, {WATER_FRESH_DEEP_COLOR[2]});
float3 freshShallow = float3({WATER_FRESH_SHALLOW_COLOR[0]}, {WATER_FRESH_SHALLOW_COLOR[1]}, {WATER_FRESH_SHALLOW_COLOR[2]});
float3 freshHoriz = float3({WATER_FRESH_HORIZON_COLOR[0]}, {WATER_FRESH_HORIZON_COLOR[1]}, {WATER_FRESH_HORIZON_COLOR[2]});
float3 marshDeep = float3({WATER_MARSH_DEEP_COLOR[0]}, {WATER_MARSH_DEEP_COLOR[1]}, {WATER_MARSH_DEEP_COLOR[2]});
float3 marshShallow = float3({WATER_MARSH_SHALLOW_COLOR[0]}, {WATER_MARSH_SHALLOW_COLOR[1]}, {WATER_MARSH_SHALLOW_COLOR[2]});
float3 marshHoriz = float3({WATER_MARSH_HORIZON_COLOR[0]}, {WATER_MARSH_HORIZON_COLOR[1]}, {WATER_MARSH_HORIZON_COLOR[2]});
float3 frothCol = float3({WATER_SWAMP_FROTH_COLOR[0]}, {WATER_SWAMP_FROTH_COLOR[1]}, {WATER_SWAMP_FROTH_COLOR[2]});
float3 deepCol = lerp(lerp(freshDeep, marshDeep, marsh), seaDeep, seaGate);
float3 shallowCol = lerp(lerp(freshShallow, marshShallow, marsh), seaShallow, seaGate);
float3 horizCol = lerp(lerp(freshHoriz, marshHoriz, marsh), seaHoriz, seaGate);
// On inland freshwater (clear and marsh) M_AcTerrainSplat owns the shallow Beer-Lambert fringe
// while M_AcWaterSurface owns the deep interior (Coverage >= 0.965); keep seaGate == 0 pure deep
// here so the two owners match identically with zero tint step across the handoff.
float shallowShare = saturate(max(shallow * 0.85, shallowSeaType * 0.42)) * seaGate * (1.0 - abyssMask * 0.92);
float3 bodyCol = lerp(deepCol, shallowCol, shallowShare);
// Issue #7768: sculptural trough shading, steep front-curl shadow, and backlit crest SSS.
float obliqueView = 1.0 - smoothstep(0.28, 0.78, saturate(abs(CamVec.z)));
float crestGlow = smoothstep(0.56, 0.96, saturate(Crest01)) * lerp(0.35, 1.0, obliqueView) * seaGate * (1.0 - abyssMask * 0.78);
float troughShade = smoothstep(0.46, 0.06, saturate(Crest01)) * seaGate;
bodyCol *= lerp(1.0, 0.70, troughShade);
float bedDepth = lerp(AcBeachDistance(Coverage), 36.0 * (1.0 - ShoreProx), smoothstep(0.76, 0.91, Coverage));
bodyCol = AcShoalColor(bodyCol, LWCAbsXY, bedDepth, seaGate, T, CamVec.z, HorizonScale);
bodyCol *= lerp(1.0, 0.68, saturate(SurfShadow) * seaGate);
bodyCol += seaCrestSss * crestGlow * (0.40 + 0.60 * saturate(HorizonScale));
// Darken impassable all-water landblocks sharply into abyssal midnight-indigo trench water.
float3 abyssCol = lerp(float3(0.0012, 0.0032, 0.0075), seaAbyss, seaGate);
bodyCol = lerp(bodyCol, abyssCol, abyssMask * 0.95);
float windSpeed = saturate(length(Wind.xy));
float2 windDrift = Wind.zw;
float rainLevel = saturate(Rain);
""" + WATER_BREEZE_FILM_HLSL + """
bodyCol = lerp(bodyCol, marshShallow * 1.15, filmPatch * marsh * 0.32);
float fresnel = lerp(0.03, 1.0, pow(1.0 - saturate(abs(CamVec.z)), 3.5)) * lerp(1.0, 0.72, marsh) * lerp(1.0, 0.46, abyssMask);
float3 col = lerp(bodyCol, horizCol * saturate(HorizonScale), fresnel);
float4 wakePush = WakePush;
""" + WATER_SWAMP_MAT_HLSL + """
col = lerp(col, swampMatCol, swampMatMask);
col = lerp(col, frothCol, swampFrothMask);
FilmRoughAdd = saturate(breezeRough + shelfEdge * 0.055);
MarshOut = marsh;
SwampMatOut = saturate(swampMatMask + swampFrothMask * 0.85);
SwampMatCover = swampMatMask;
AbyssOut = abyssMask;
return col;
""")
    # Base color is driven by the P3B foam lerp below (water_palette -> foam_color -> MP_BASE_COLOR).
    # ADR 0031 P4B: tiered scene-environment reflection RESPONSE (no SceneCapture/planar, no render
    # target). WaterQuality sets per-tier roughness + specular so environment reflections (reflection
    # captures + SSR/Lumen) get sharper Low -> Ultra, with Ultra distinct from High (the prior
    # monotonic lerp did not single out Ultra). The route-boundary roughness (rougher near a source
    # seam) is composed via max so a seam stays rough regardless of tier.
    reflection = _expr(mat, unreal.MaterialExpressionCustom, 660, 340)
    reflection.set_editor_property("description", "ADR 0031 P4B per-tier reflection response")
    reflection.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    refl_spec_out = unreal.CustomOutput()
    refl_spec_out.set_editor_property("output_name", "Specular")
    refl_spec_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    reflection.set_editor_property("additional_outputs", [refl_spec_out])
    # ADR 0041 s5 remaster overrides (issue #1009 water-under-the-remaster): the tier values below
    # are RASTER-tuned -- near-zero specular because the raster flat SkyLight white-out (see the
    # comment in the code string) leaves albedo as the only safe read. Under Lumen the remaster
    # profile supplies REAL scene reflections, and the read should come from them instead: the
    # overrides (driven by ac.water.SpecularOverride / ac.water.RoughnessOverride through the
    # dedicated-surface MIDs) replace the tier response wholesale. -1 (default) = raster tiers,
    # byte-identical. The roughness override keeps the route-boundary seam roughening (a seam
    # stays rough regardless).
    spec_override = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 320)
    spec_override.set_editor_property("parameter_name", "WaterSpecularOverride")
    spec_override.set_editor_property("default_value", -1.0)
    rough_override = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 380)
    rough_override.set_editor_property("parameter_name", "WaterRoughnessOverride")
    rough_override.set_editor_property("default_value", -1.0)
    refl_inputs = []
    for input_name in ("Quality", "BoundaryRough", "SpecOverride", "RoughOverride", "FilmRoughAdd", "Marsh", "SwampMat", "ShoreFoam", "Abyss"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        refl_inputs.append(ci)
    reflection.set_editor_property("inputs", refl_inputs)
    reflection.set_editor_property("code",
        "float q = clamp(Quality, 0.0, 3.0);\n"
        "float tierRough = (q < 0.5) ? 0.55 : (q < 1.5) ? 0.40 : (q < 2.5) ? 0.26 : 0.14;\n"
        "float marsh = saturate(Marsh);\n"
        "float swampMat = saturate(SwampMat);\n"
        "float foamR = saturate(ShoreFoam);\n"
        "float abyss = saturate(Abyss);\n"
        "float baseSpec = (SpecOverride >= 0.0) ? lerp(clamp(SpecOverride, 0.0, 1.0), 0.16, marsh)\n"
        "    : ((q < 2.5) ? 0.01 : 0.015);\n"
        "baseSpec = lerp(baseSpec, baseSpec * 0.65, abyss);\n"
        "Specular = lerp(lerp(baseSpec, 0.10, foamR), 0.06, swampMat);\n"
        "float seam = saturate(BoundaryRough);\n"
        "float film = saturate(FilmRoughAdd);\n"
        "float baseRough = (RoughOverride >= 0.0)\n"
        "    ? clamp(max(clamp(RoughOverride, 0.0, 1.0) + film, 0.48 * seam), 0.0, 0.95)\n"
        "    : clamp(max(tierRough + film, lerp(0.22, 0.48, seam)), 0.0, 0.95);\n"
        "baseRough = lerp(baseRough, 0.72, foamR);\n"
        "return lerp(baseRough, 0.86, swampMat);")
    MEL.connect_material_expressions(quality, "", reflection, "Quality")
    MEL.connect_material_expressions(boundary, "R", reflection, "BoundaryRough")
    MEL.connect_material_expressions(spec_override, "", reflection, "SpecOverride")
    MEL.connect_material_expressions(rough_override, "", reflection, "RoughOverride")
    MEL.connect_material_expressions(water_palette, "FilmRoughAdd", reflection, "FilmRoughAdd")
    MEL.connect_material_expressions(water_palette, "MarshOut", reflection, "Marsh")
    MEL.connect_material_expressions(water_palette, "SwampMatOut", reflection, "SwampMat")
    MEL.connect_material_expressions(water_palette, "AbyssOut", reflection, "Abyss")
    MEL.connect_material_property(reflection, "", MP.MP_ROUGHNESS)
    MEL.connect_material_property(reflection, "Specular", MP.MP_SPECULAR)

    # --- ADR 0031 P3A: body-class analytic waves -------------------------------------------
    # One Custom HLSL node turns the per-MID recipe (fixed 3 chop bands + the issue #1632 swell),
    # the environment clock/wind, and the per-body phase seed into a zero-mean vertical
    # WorldPositionOffset plus a wave normal. The chop drives only the normal; the swell alone
    # displaces the 24 m vertex grid (see the node). Phase is a pure function of absolute world
    # XY (already reconstructed above at large-world precision), so camera motion, frame
    # rate, and world-origin rebase never slide the pattern, and all tiles of one body (same
    # seed) stay coherent. Displacement is
    # crest/trough clamped, faded to zero toward land by coverage, and tapered to zero toward a
    # region edge whose runtime neighbor is Classic (the corresponding WaterNeighborNegX/PosX/
    # NegY/PosY scalar is 0) so a mixed route
    # leaves no vertical step while two Dedicated tiles keep the shared plane. Reduced motion caps
    # amplitude, phase velocity, and normal strength together.
    def _wave_scalar(name, default, y):
        node = _expr(mat, unreal.MaterialExpressionScalarParameter, -300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", default)
        return node

    def _wave_vector(name, y):
        node = _expr(mat, unreal.MaterialExpressionVectorParameter, -300, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        return node

    # Issue #1268 follow-up: the surface wind is one global value that the weather domain
    # interpolates every frame, so as a per-MID parameter it forced a write to every water
    # region every frame. It lives in MPC_AcWeather, written once per frame by UAcWaterDomain.
    wind_param = _expr(mat, unreal.MaterialExpressionCollectionParameter, -300, 520)
    wind_param.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    wind_param.set_editor_property("parameter_name", "WaterSurfaceWind")
    band0 = _wave_vector("WaterWaveBand0", 580)
    band1 = _wave_vector("WaterWaveBand1", 640)
    band2 = _wave_vector("WaterWaveBand2", 700)
    # Issue #1632: (amplitude cm, wavelength cm, direction rad) of the geometric swell.
    swell = _wave_vector("WaterWaveSwell", 760)
    # UE lowers a material VectorParameter to float3 when RGB is the only graph-visible value, so
    # masking its alpha fails packaged SM5/SM6 compilation. Keep the four runtime owner bits as
    # actual scalar parameters all the way into the Custom expression.
    neighbor_neg_x = _wave_scalar("WaterNeighborNegX", 0.0, 720)
    neighbor_pos_x = _wave_scalar("WaterNeighborPosX", 0.0, 750)
    neighbor_neg_y = _wave_scalar("WaterNeighborNegY", 0.0, 780)
    neighbor_pos_y = _wave_scalar("WaterNeighborPosY", 0.0, 810)
    # Issue #1268: the clock is one global value, so it lives in MPC_AcWeather (written once per
    # frame by UAcWaterDomain) instead of a per-MID scalar parameter written per region per frame.
    clock = _expr(mat, unreal.MaterialExpressionCollectionParameter, -300, 820)
    clock.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    clock.set_editor_property("parameter_name", "WaterWeatherClock")
    seed = _wave_scalar("WaterBodyPhaseSeed", 0.0, 860)
    crest = _wave_scalar("WaterWaveCrestTroughCm", 0.0, 900)
    phase_vel = _wave_scalar("WaterWavePhaseVelocity", 0.0, 940)
    normal_strength = _wave_scalar("WaterWaveNormalStrength", 0.0, 980)
    shore_fade = _wave_scalar("WaterWaveShoreFade01", 0.5, 1020)
    reduced_motion = _wave_scalar("WaterReducedMotion", 0.0, 1060)
    # Issue #1118: the runtime enables the trough-floor interior scan only on the shipped
    # ownership grid (UAcWorldStreamer::IsWaterTroughScanCompatible); default 0 floors every
    # vertex, which is always safe.
    trough_scan_valid = _wave_scalar("WaterTroughScanValid", 0.0, 1100)
    # Issue #1164: the runtime enables the per-texel TYPE WEIGHT (shore texture B: deep sea 1.0,
    # shallows / standing fresh scaled down, bilinear across a type boundary) on every dedicated
    # MID; ACWM texels carry B = 255 so the offline bodies are unchanged. Default 0 keeps the asset
    # byte-identical when the shore texture is the grayscale default (whose B reads 0).
    type_weight_enabled = _wave_scalar("WaterTypeWeightEnabled", 0.0, 1120)
    rain_intensity = _wave_scalar("WaterRainIntensity", 0.0, 1150)
    mesh_subdiv = _wave_scalar("WaterMeshSubdiv", 1.0, 1170)

    # Vertex-safe coverage read (explicit mip 0) so the WPO stage can sample the water fraction.
    cov_mip = _expr(mat, unreal.MaterialExpressionConstant, -300, 1140)
    cov_mip.set_editor_property("r", 0.0)
    cov_vertex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -140, 1140)
    cov_vertex.set_editor_property("parameter_name", "WaterCoverageValidity")
    cov_vertex.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    cov_vertex.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    cov_vertex.set_editor_property("sampler_source", from_asset)
    cov_vertex.set_editor_property(
        "mip_value_mode", unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
    MEL.connect_material_expressions(uv, "", cov_vertex, "UVs")
    MEL.connect_material_expressions(cov_mip, "", cov_vertex, "MipValue")
    # ADR 0031 P4C: vertex-safe shore-band read (explicit mip 0) so the WPO stage fades waves by the
    # exact P4B shore band (0 = shoreline, 255 = far/land) instead of the coverage approximation.
    # Separate node from the fragment-stage `shore` (foam); a land/255 sample is zeroed by the land
    # gate below, so open water (coverage high) keeps full waves while land does not.
    shore_vertex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -140, 1200)
    shore_vertex.set_editor_property("parameter_name", "WaterShoreDistance")
    shore_vertex.set_editor_property("texture", unreal.load_asset(_shore_default_texture(tools)))
    shore_vertex.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    shore_vertex.set_editor_property("sampler_source", from_asset)
    shore_vertex.set_editor_property(
        "mip_value_mode", unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
    MEL.connect_material_expressions(uv, "", shore_vertex, "UVs")
    MEL.connect_material_expressions(cov_mip, "", shore_vertex, "MipValue")
    # Issue #7727: vertex/pixel-safe RGBA8 flowmap read (WaterRouteBoundary.gba = UE DirX/DirY/Speed01).
    boundary_vertex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -140, 1260)
    boundary_vertex.set_editor_property("parameter_name", "WaterRouteBoundary")
    boundary_vertex.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    boundary_vertex.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    boundary_vertex.set_editor_property("sampler_source", from_asset)
    boundary_vertex.set_editor_property(
        "mip_value_mode", unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
    MEL.connect_material_expressions(uv, "", boundary_vertex, "UVs")
    MEL.connect_material_expressions(cov_mip, "", boundary_vertex, "MipValue")
    # Issue #1118 (wave troughs pierce the fringe terrain): the terrain splat only cuts the ground
    # under this surface where the blurred coverage C exceeds WATER_SHORE_CORE_CUT AND the face is
    # flat; in the #1102 fade fringe -- every edge of the dedicated mesh, including a tile edge
    # that ends inside a body -- the terrain stays, WaterShoreRaiseCm below the plane. The raw
    # Coverage land gate above does not know that (raw coverage is 1 well before blurred C reaches
    # the cut), so a trough deeper than the raise put the flat terrain plane through the water.
    # The waves node floors the trough per vertex unless the vertex is conservatively interior
    # (see the transaction comment at the top of the file); it taps the ownership texture itself,
    # two texels apart from the texture's own dimensions. Mean height is untouched: no lift, so
    # the waterline on a wading character stays the recipe's.
    # Overlapping sea geometry needs room for troughs. The waves node
    # tapers both the displacement and the clearance at the shallow cut.
    raise_cm = _expr(mat, unreal.MaterialExpressionScalarParameter, 200, 1000)
    raise_cm.set_editor_property("parameter_name", "WaterShoreRaiseCm")
    raise_cm.set_editor_property("default_value", WATER_SHORE_RAISE_CM)

    waves = _expr(mat, unreal.MaterialExpressionCustom, 200, 760)
    waves.set_editor_property("description", "ADR 0031 P3A body-class waves")
    waves.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    wave_normal_out = unreal.CustomOutput()
    wave_normal_out.set_editor_property("output_name", "WaveNormal")
    wave_normal_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    wave_atten_out = unreal.CustomOutput()
    wave_atten_out.set_editor_property("output_name", "Atten")
    wave_atten_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    # ADR 0031 P4B: route/neighbor taper WITHOUT the coverage shore fade, so shore foam (which peaks
    # at the shoreline where the coverage shore fade is zero) can gate on it without being suppressed.
    wave_route_out = unreal.CustomOutput()
    wave_route_out.set_editor_property("output_name", "RouteTaper")
    wave_route_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    # Open-sea caps use crest height. Breaking surf exports the impact and runout separately.
    wave_crest_out = unreal.CustomOutput()
    wave_crest_out.set_editor_property("output_name", "Crest01")
    wave_crest_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    wave_surf_shadow_out = unreal.CustomOutput()
    wave_surf_shadow_out.set_editor_property("output_name", "SurfShadow")
    wave_surf_shadow_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    wash_out = unreal.CustomOutput()
    wash_out.set_editor_property("output_name", "BreakerWash")
    wash_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    waves.set_editor_property(
        "additional_outputs",
        [wave_normal_out, wave_atten_out, wave_route_out, wave_crest_out, wave_surf_shadow_out, wash_out])
    wave_input_names = [
        "AbsXY", "UV", "Wind", "Band0", "Band1", "Band2", "Swell",
        "NeighborNegX", "NeighborPosX", "NeighborNegY", "NeighborPosY",
        "Clock", "Seed", "Crest", "PhaseVel", "NormalStrength", "ShoreFade01", "Reduced",
        "Coverage", "ShoreNorm", "ShoreProx", "ShoreTex", "Validity",
        "CovTex", "RaiseCm", "ScanValid", "MeshSubdiv",
        "TypeWeight", "TypeWeightEnabled", "MarshTint", "Flow", "FlowField", "FlowOwner", "Rain", "DropOff", "Coast",
    ]
    wave_inputs = []
    for input_name in wave_input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wave_inputs.append(ci)
    waves.set_editor_property("inputs", wave_inputs)
    waves.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
    waves.set_editor_property("code",
        "float motion = lerp(1.0, 0.35, saturate(Reduced));\n"
        "float velScale = lerp(1.0, 0.4, saturate(Reduced));\n"
        "float2 wdir = dot(Wind.xy, Wind.xy) > 1e-4 ? normalize(Wind.xy) : float2(1.0, 0.0);\n"
        "float ph = Seed * 6.2831853;\n"
        "float3 bands[3] = { Band0.xyz, Band1.xyz, Band2.xyz };\n"
        "// Lattice breaker (#1009 night water recert): a sum of straight sine bands reads as a\n"
        "// moving cross-hatch. Two octaves of world-anchored value noise (~9 m and ~3 m), drifting\n"
        "// slowly with the clock, modulate each band's amplitude and ADD a bounded phase offset so\n"
        "// crests bend and the interference pattern never repeats on screen. World-anchored +\n"
        "// same-body clock keeps tile seams exact (section 6); drift is capped by reduced motion.\n"
        "// Do NOT wobble the band DIRECTION with this noise: the phase is dot(AbsXY, d) * k with\n"
        "// AbsXY tens of km from the origin, so a 0.35 rad rotation swings the phase by ~1e4 rad\n"
        "// and a smooth noise becomes a chaotic per-pixel phase that TSR resolves to flat mush\n"
        "// (bisected live, variants A-D in the recert log).\n"
        "// The noise lattice is taken exactly from LWCAbsXY with an arithmetic hash (#3975).\n"
        "float N1 = AcWorldValueNoise2(LWCAbsXY, 909.09, Clock * velScale * float2(0.013, -0.009), 4.0);\n"
        "float N2 = AcWorldValueNoise2(LWCAbsXY, 322.58,\n"
        "    float2(17.3, 5.1) + Clock * velScale * float2(-0.02, 0.015), 5.0);\n"
        "// Issue #1164: per-texel depth / body-kind weight (shore texture B). Deep sea keeps the\n"
        "// full recipe amplitude; shallows and standing water scale it down, and the bilinear\n"
        "// vertex blend turns a type edge into a ramp instead of a recipe switch. Scales the\n"
        "// slope (dhx/dhy) with the height, so the normal detail follows. 1.0 wherever the\n"
        "// runtime has not enabled it or the texel is an offline (ACWM) one.\n"
        "float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));\n"
        "float seaGate = smoothstep(0.32, 0.42, typeW);\n"
        "float marsh = saturate(MarshTint) * (1.0 - seaGate);\n"
        "float flow = saturate(Flow) * (1.0 - seaGate);\n"
        "float T = Clock * velScale;\n"
        "float windBoost = smoothstep(0.35, 1.0, saturate(length(Wind.xy)));\n"
        "float seaWindScale = lerp(0.85, 2.20, windBoost);\n"
        "float h = 0.0; float dhx = 0.0; float dhy = 0.0;\n"
        "for (int i = 0; i < 3; i++) {\n"
        "  float amp = bands[i].x * typeW * seaGate * seaWindScale; float wl = max(bands[i].y, 1.0); float dir = bands[i].z;\n"
        "  float nb = lerp(N2, N1, 0.5 * (float)i);\n"
        "  amp *= lerp(0.55, 1.45, nb);\n"
        "  float2 d = float2(cos(dir), sin(dir));\n"
        "  d = normalize(lerp(d, wdir, 0.25));\n"
        "  float k = 6.2831853 / wl;\n"
        "  float phase = dot(AbsXY, d) * k + Clock * velScale * (k * PhaseVel) + ph\n"
        "              + (N1 - 0.5) * 6.5 + (N2 - 0.5) * (2.5 + 1.5 * (float)i);\n"
        "  h += amp * sin(phase);\n"
        "  dhx += amp * cos(phase) * k * d.x;\n"
        "  dhy += amp * cos(phase) * k * d.y;\n"
        "}\n"
        "h *= motion;\n"
        "float halfCT = 0.5 * Crest;\n"
        "h = clamp(h, -halfCT, halfCT);\n"
        "Crest01 = saturate(0.5 + 0.5 * h / max(halfCT, 1.0));\n"
        "// Issue #1632 / #7686 / #7768: geometric swell + subdivided medium open-sea Gerstner swells.\n"
        "float sAmp = Swell.x * typeW * seaGate * lerp(0.90, 1.85, windBoost);\n"
        "float sK = 6.2831853 / max(Swell.y, 1.0);\n"
        "float2 sD = float2(cos(Swell.z), sin(Swell.z));\n"
        "float sPhase = dot(AbsXY, sD) * sK + Clock * velScale * sqrt(981.0 * sK);\n"
        "float geo = clamp(sAmp * sin(sPhase) * motion, -halfCT, halfCT);\n"
        "float2 geoXY = float2(0.0, 0.0);\n"
        "dhx += sAmp * cos(sPhase) * sK * sD.x;\n"
        "dhy += sAmp * cos(sPhase) * sK * sD.y;\n"
        "float isSubdiv = step(1.5, MeshSubdiv);\n"
        "float gProx = saturate(ShoreProx);\n"
        "float swellWeight = smoothstep(0.76, 0.91, Coast.x);\n"
        "float openSeaMask = seaGate * isSubdiv * smoothstep(0.62, 0.08, gProx);\n"
        "[branch] if (openSeaMask > 0.01)\n"
        "{\n"
        "  float2 gD0 = normalize(lerp(float2(cos(Swell.z + 0.42), sin(Swell.z + 0.42)), wdir, 0.35));\n"
        "  float2 gD1 = normalize(lerp(float2(cos(Swell.z - 0.58), sin(Swell.z - 0.58)), wdir, 0.30));\n"
        "  float gK0 = 6.2831853 / 3400.0; float gK1 = 6.2831853 / 2100.0;\n"
        "  float gA0 = lerp(16.0, 52.0, windBoost) * typeW * openSeaMask * motion;\n"
        "  float gA1 = lerp(10.0, 34.0, windBoost) * typeW * openSeaMask * motion;\n"
        "  float gP0 = dot(AbsXY, gD0) * gK0 + Clock * velScale * sqrt(981.0 * gK0) + ph * 0.7;\n"
        "  float gP1 = dot(AbsXY, gD1) * gK1 + Clock * velScale * sqrt(981.0 * gK1) + ph * 1.3 + 1.9;\n"
        "  geo += gA0 * sin(gP0) + gA1 * sin(gP1);\n"
        "  geoXY += -gD0 * (0.42 * gA0 * cos(gP0)) - gD1 * (0.42 * gA1 * cos(gP1));\n"
        "  dhx += gA0 * cos(gP0) * gK0 * gD0.x + gA1 * cos(gP1) * gK1 * gD1.x;\n"
        "  dhy += gA0 * cos(gP0) * gK0 * gD0.y + gA1 * cos(gP1) * gK1 * gD1.y;\n"
        "}\n"
        "// ADR 0031 P4C: exact shore-band fade (0 at the shoreline, 1 in open water) + a vertex-safe\n"
        "// land gate so a land/255-shore vertex gets zero displacement while open water keeps waves.\n"
        "// The gate is a SMOOTH product, not step(): the ownership texture is bilinear-filtered\n"
        "// (0/255 validity), so a step cut a razor on/off line through the wave field along the\n"
        "// 0.5 contour -- the 'hard lines between water sections' artifact.\n"
        "float shore = saturate(ShoreNorm / max(ShoreFade01, 1e-3));\n"
        "float landGate = saturate(Coverage) * saturate(Validity);\n"
        "float edgeBand = 0.12;\n"
        "float taper = 1.0;\n"
        "taper *= (NeighborNegX < 0.5) ? saturate(UV.x / edgeBand) : 1.0;\n"
        "taper *= (NeighborPosX < 0.5) ? saturate((1.0 - UV.x) / edgeBand) : 1.0;\n"
        "taper *= (NeighborNegY < 0.5) ? saturate(UV.y / edgeBand) : 1.0;\n"
        "taper *= (NeighborPosY < 0.5) ? saturate((1.0 - UV.y) / edgeBand) : 1.0;\n"
        "float atten = shore * taper * landGate;\n"
        "Atten = atten;\n"
        "RouteTaper = taper;\n"
        "geo *= atten;\n"
        "geoXY *= atten;\n"
        "BreakerWash = float4(0.0, 0.0, 0.0, 0.0);\n"
        "float surfZ = 0.0; float2 surfXY = float2(0.0, 0.0); float2 surfSlope = float2(0.0, 0.0);\n"
        "float surfCrest = 0.0; float surfShadow = 0.0;\n"
        "[branch] if (seaGate > 0.01 && gProx > 0.05 && gProx < 0.98)\n"
        "{\n"
        "  uint SW, SH;\n"
        "  ShoreTex.GetDimensions(SW, SH);\n"
        "  float2 sStep = 2.0 / float2(max(SW, 1u), max(SH, 1u));\n"
        "  float gPx = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, saturate(UV + float2(sStep.x, 0.0)), 0).g;\n"
        "  float gNx = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, saturate(UV - float2(sStep.x, 0.0)), 0).g;\n"
        "  float gPy = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, saturate(UV + float2(0.0, sStep.y)), 0).g;\n"
        "  float gNy = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, saturate(UV - float2(0.0, sStep.y)), 0).g;\n"
        "  float2 gradShoreUE = float2(gPx - gNx, -(gPy - gNy));\n"
        "  float gradLen = length(gradShoreUE);\n"
        "  float2 shoreDir = (gradLen > 1e-4) ? (gradShoreUE / gradLen) : float2(1.0, 0.0);\n"
        "  // At the cut, sample the very same ray and phase as the terrain.\n"
        "  float2 bankDir = Coast.yz * rsqrt(max(0.0004, dot(Coast.yz, Coast.yz)));\n"
        "  shoreDir = lerp(bankDir, shoreDir, swellWeight);\n"
        "  float surfProx = lerp(1.0 - AcBeachDistance(Coast.x) / 36.0, gProx, swellWeight);\n"
        "  FAcBreaker breaker = AcCoastalBreaker(LWCAbsXY, surfProx, shoreDir, Clock * motion, windBoost);\n"
        "  surfZ = breaker.OffsetCm.z;\n"
        "  surfXY = breaker.OffsetCm.xy;\n"
        "  surfSlope = breaker.Slope;\n"
        "  surfCrest = breaker.Backlight;\n"
        "  surfShadow = breaker.Shadow;\n"
        "  BreakerWash = float4(breaker.Wash, Clock * motion);\n"
        "  float surfGeomGate = seaGate * taper * smoothstep(0.45, 0.92, Coverage) * saturate(Validity) * motion * isSubdiv;\n"
        "  surfZ *= surfGeomGate;\n"
        "  surfXY *= surfGeomGate;\n"
        "  surfSlope *= seaGate * taper * smoothstep(0.25, 0.80, Coverage) * motion;\n"
        "  Crest01 = max(Crest01, surfCrest * seaGate * smoothstep(0.30, 0.85, Coverage));\n"
        "  surfShadow *= seaGate * smoothstep(0.30, 0.85, Coverage);\n"
        "}\n"
        "SurfShadow = surfShadow;\n"
        "// Issue #1118: terrain survives under this surface in the #1102 fade fringe (and on any\n"
        "// steep texel), RaiseCm below the plane. Floor the trough at -0.8 * RaiseCm unless this\n"
        "// vertex is CONSERVATIVELY interior. Subdivided sea meshes (3 m spacing) only span +-1\n"
        "// two-texel tap per triangle instead of +-8 taps on the 24 m grid.\n"
        "float floorCm = -0.8 * RaiseCm;\n"
        "[branch] if (geo < floorCm)\n"
        "{\n"
        "  uint CW, CH;\n"
        "  CovTex.GetDimensions(CW, CH);\n"
        "  float2 tapUV = 2.0 / float2(max(CW, 1u), max(CH, 1u));\n"
        "  float minOwn = 1.0;\n"
        f"  int tapRad = (MeshSubdiv >= 4.0) ? 1 : {WATER_TROUGH_TAPS_PER_CELL};\n"
        "  [loop] for (int ty = -tapRad; ty <= tapRad; ++ty)\n"
        "  {\n"
        "    [loop] for (int tx = -tapRad; tx <= tapRad; ++tx)\n"
        "    {\n"
        "      float2 S = Texture2DSampleLevel(CovTex, CovTexSampler,\n"
        "                                      saturate(UV + float2(tx, ty) * tapUV), 0).rg;\n"
        "      minOwn = min(minOwn, S.r * S.g);\n"
        "    }\n"
        "  }\n"
        f"  float interior = (minOwn >= {WATER_TROUGH_INTERIOR_MIN}) ? saturate(ScanValid) : 0.0;\n"
        "  float troughLimit = max(halfCT, 120.0 * isSubdiv);\n"
        "  geo = max(geo, lerp(floorCm, -troughLimit, interior));\n"
        "}\n"
        "float ns = NormalStrength * motion * atten;\n"
        "float seaAbyss = smoothstep(0.32, 0.60, saturate(DropOff)) * saturate(TypeWeightEnabled);\n"
        "float2 seaSlope = float2(-dhx * ns, -dhy * ns) * (1.0 + 0.18 * seaAbyss);\n"
        "float3 flowField = FlowField.gba;\n"
        "float flowOwner = saturate(FlowOwner);\n"
        + WATER_FRESH_BREEZE_HLSL
        + WATER_OCEAN_CHOP_HLSL +
        "float rainLevel = saturate(Rain);\n"
        + WATER_RAIN_SPLASH_HLSL +
        "float2 freshTan = float2(-freshSlope.x, -freshSlope.y) * motion;\n"
        "float2 seaChopTan = float2(-seaChopSlope.x, -seaChopSlope.y) * motion;\n"
        "float2 rainTan = float2(-rainSlope.x, -rainSlope.y) * motion;\n"
        "// Issue #7768: layer 3D breaking surf slope + multi-scale ocean chop + wind wavelets.\n"
        "float2 oceanTan = (seaSlope + surfSlope) * swellWeight + freshTan * 0.72 + seaChopTan * lerp(0.35, 1.0, swellWeight);\n"
        "float2 finalSlope = lerp(freshTan, oceanTan, seaGate) + rainTan * lerp(1.0, 0.65, seaGate);\n"
        "WaveNormal = normalize(float3(finalSlope.x, finalSlope.y, 1.0));\n"
        "// Level the last row of sea vertices with the terrain. Keep a small\n"
        "// positive clearance even at the lowest permitted wave trough.\n"
        "float lift = lerp(0.15, RaiseCm, seaGate * swellWeight);\n"
        "return float3(geoXY + surfXY, geo + surfZ) * swellWeight + float3(0.0, 0.0, lift);")
    MEL.connect_material_expressions(absolute_xy, "", waves, "AbsXY")
    MEL.connect_material_expressions(uv, "", waves, "UV")
    MEL.connect_material_expressions(wind_param, "", waves, "Wind")
    MEL.connect_material_expressions(band0, "", waves, "Band0")
    MEL.connect_material_expressions(band1, "", waves, "Band1")
    MEL.connect_material_expressions(band2, "", waves, "Band2")
    MEL.connect_material_expressions(swell, "", waves, "Swell")
    MEL.connect_material_expressions(neighbor_neg_x, "", waves, "NeighborNegX")
    MEL.connect_material_expressions(neighbor_pos_x, "", waves, "NeighborPosX")
    MEL.connect_material_expressions(neighbor_neg_y, "", waves, "NeighborNegY")
    MEL.connect_material_expressions(neighbor_pos_y, "", waves, "NeighborPosY")
    MEL.connect_material_expressions(clock, "", waves, "Clock")
    MEL.connect_material_expressions(seed, "", waves, "Seed")
    MEL.connect_material_expressions(crest, "", waves, "Crest")
    MEL.connect_material_expressions(phase_vel, "", waves, "PhaseVel")
    MEL.connect_material_expressions(normal_strength, "", waves, "NormalStrength")
    MEL.connect_material_expressions(shore_fade, "", waves, "ShoreFade01")
    MEL.connect_material_expressions(reduced_motion, "", waves, "Reduced")
    MEL.connect_material_expressions(cov_vertex, "R", waves, "Coverage")
    if not MEL.connect_material_expressions(edge_cov, "Coast", waves, "Coast"):
        raise RuntimeError("failed to connect shared shoreline coordinates")
    MEL.connect_material_expressions(shore_vertex, "R", waves, "ShoreNorm")
    MEL.connect_material_expressions(shore_vertex, "G", waves, "ShoreProx")
    MEL.connect_material_expressions(shore_obj, "", waves, "ShoreTex")
    MEL.connect_material_expressions(cov_vertex, "G", waves, "Validity")
    MEL.connect_material_expressions(cov_obj, "", waves, "CovTex")
    MEL.connect_material_expressions(raise_cm, "", waves, "RaiseCm")
    MEL.connect_material_expressions(trough_scan_valid, "", waves, "ScanValid")
    MEL.connect_material_expressions(mesh_subdiv, "", waves, "MeshSubdiv")
    MEL.connect_material_expressions(shore_vertex, "B", waves, "TypeWeight")
    MEL.connect_material_expressions(type_weight_enabled, "", waves, "TypeWeightEnabled")
    MEL.connect_material_expressions(cov_vertex, "B", waves, "MarshTint")
    MEL.connect_material_expressions(cov_vertex, "A", waves, "Flow")
    MEL.connect_material_expressions(boundary_vertex, "RGBA", waves, "FlowField")
    MEL.connect_material_expressions(owner, "", waves, "FlowOwner")
    MEL.connect_material_expressions(rain_intensity, "", waves, "Rain")
    MEL.connect_material_expressions(shore_vertex, "A", waves, "DropOff")
    if not MEL.connect_material_property(waves, "", MP.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError("failed to connect dedicated water world-position offset")

    # --- ADR 0031 P3B: interaction field (rain rings, wakes, shore foam) -------------------
    # A second Custom node folds the bounded per-body stamps into the wave normal and produces a
    # foam term. Stamp positions arrive world-origin-relative (matching WorldPosition), so the
    # frag distance is precise and rebase is a no-op. Wake/ring contributions are gated by
    # WaterWakeGate/WaterRingGate (immediate mask on a feature toggle) and by the wave node's
    # shore/route Atten so nothing renders past a Classic seam or onto land.
    wake_gate = _wave_scalar("WaterWakeGate", 0.0, 1180)
    ring_gate = _wave_scalar("WaterRingGate", 0.0, 1220)
    stamp_count = _wave_scalar("WaterStampCount", 0.0, 1260)
    # ADR 0031 P4B: 1 for shoreline-supporting classes (Ocean/Lake/River/Pond), 0 otherwise.
    foam_class_gate = _wave_scalar("WaterFoamClassGate", 1.0, 1160)
    stamp_nodes = []
    for stamp_index in range(6):
        pos = _wave_vector(f"WaterStamp{stamp_index}_PosRadius", 1300 + stamp_index * 40)
        radius = _wave_scalar(f"WaterStamp{stamp_index}_Radius", 0.0,
                              1300 + stamp_index * 40 + 10)
        dirk = _wave_vector(f"WaterStamp{stamp_index}_DirKind", 1300 + stamp_index * 40 + 20)
        kind = _wave_scalar(f"WaterStamp{stamp_index}_Kind", 0.0,
                            1300 + stamp_index * 40 + 30)
        stamp_nodes.append((pos, radius, dirk, kind))
    fields = _expr(mat, unreal.MaterialExpressionCustom, 460, 760)
    fields.set_editor_property("description", "ADR 0031 P3B water interaction field")
    fields.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    foam_out = unreal.CustomOutput()
    foam_out.set_editor_property("output_name", "Foam")
    foam_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    fields.set_editor_property("additional_outputs", [foam_out])
    field_input_names = ["FragXY", "WaveNormal", "Atten", "Coverage", "WakeGate", "RingGate",
                         "Count", "ShoreNorm", "RouteTaper", "LandGate", "FoamClassGate",
                         "Quality", "Clock", "Reduced"]
    for stamp_index in range(6):
        field_input_names.append(f"P{stamp_index}")
        field_input_names.append(f"R{stamp_index}")
        field_input_names.append(f"D{stamp_index}")
        field_input_names.append(f"K{stamp_index}")
    field_inputs = []
    for input_name in field_input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        field_inputs.append(ci)
    fields.set_editor_property("inputs", field_inputs)
    fields.set_editor_property("code",
        "float3 N = WaveNormal;\n"
        "float foam = 0.0;\n"
        "float atten = saturate(Atten);\n"
        "float3 PR[6] = { P0, P1, P2, P3, P4, P5 };\n"
        "float RR[6] = { R0, R1, R2, R3, R4, R5 };\n"
        "float3 DK[6] = { D0, D1, D2, D3, D4, D5 };\n"
        "float KK[6] = { K0, K1, K2, K3, K4, K5 };\n"
        "for (int i = 0; i < 6; i++) {\n"
        "  if (i >= (int)Count) break;\n"
        "  float2 c = PR[i].xy; float rad = RR[i];\n"
        "  float strength = DK[i].z; float kind = KK[i];\n"
        "  float gate = kind > 0.5 ? WakeGate : RingGate;\n"
        "  if (gate < 0.5 || rad <= 1.0) continue;\n"
        "  float d = distance(FragXY, c);\n"
        "  if (d > rad) continue;\n"
        "  float t = d / rad;\n"
        "  float2 radial = normalize(FragXY - c + float2(1e-4, 0.0));\n"
        "  if (kind > 0.5) {\n"
        "    float2 dir = DK[i].xy;\n"
        "    float ripple = sin((1.0 - t) * 10.0) * strength * (1.0 - t);\n"
        "    N.xy += dir * ripple * 0.30 * atten;\n"
        "    foam += saturate(strength * (1.0 - t)) * saturate(dot(radial, dir)) * 0.5;\n"
        "  } else {\n"
        "    // Procedural raindrop impacts (WATER_RAIN_SPLASH_HLSL) handle fine rain rings;\n"
        "    // keep only a subtle ripple pulse on coarse interaction stamps and never white foam.\n"
        "    float front = 1.0 - strength;\n"
        "    float ringPos = t - front;\n"
        "    float ring = exp(-ringPos * ringPos * 80.0) * strength;\n"
        "    N.xy += radial * sin(ringPos * 20.0) * ring * 0.06 * atten;\n"
        "  }\n"
        "}\n"
        "// ADR 0031 P4B exact shore foam: peaks at the shoreline (ShoreNorm 0), fades over the\n"
        "// foam band, quality-tiered, class-gated, and composed with the land gate + route taper\n"
        "// (NOT the coverage shore fade, which is zero at the shoreline).\n"
        "float shoreFoam = saturate(1.0 - ShoreNorm / 0.6) * FoamClassGate;\n"
        "float pulse = 0.94 + 0.06 * sin(dot(FragXY, float2(0.01, 0.013)) + Clock * 2.0);\n"
        "pulse = lerp(1.0, pulse, smoothstep(0.78, 0.96, Coverage) * (1.0 - saturate(Reduced)));\n"
        "float policy = (Quality < 0.5) ? 0.0 : ((Quality < 1.5) ? 1.0 : 2.0);\n"
        "shoreFoam *= (policy >= 1.5) ? pulse : ((policy >= 0.5) ? 1.0 : 0.0);\n"
        "float landGate = saturate(LandGate);\n"
        "float routeTaper = saturate(RouteTaper);\n"
        "// The ownership mask already rejects land. Fading surf by coverage\n"
        "// a second time would darken only the water side of the join.\n"
        "foam = saturate(max(foam * landGate, shoreFoam) * routeTaper);\n"
        "Foam = foam;\n"
        "return normalize(N);")
    MEL.connect_material_expressions(xy, "", fields, "FragXY")
    MEL.connect_material_expressions(waves, "WaveNormal", fields, "WaveNormal")
    MEL.connect_material_expressions(waves, "Atten", fields, "Atten")
    MEL.connect_material_expressions(coverage, "R", fields, "Coverage")
    MEL.connect_material_expressions(wake_gate, "", fields, "WakeGate")
    MEL.connect_material_expressions(ring_gate, "", fields, "RingGate")
    MEL.connect_material_expressions(stamp_count, "", fields, "Count")
    # ADR 0031 P4B shore-foam inputs.
    # Issue #1102: the shore foam shape used to follow the ShoreBand plane, whose distances are
    # texel-quantised (and read 255 on land), so the foam ended in hard axis-aligned blocks that
    # the soft shoreline now exposed. Drive it from a WIDER blur of the same coverage instead
    # (WaterFoamBlurTexels, default 4 = +-2 texels): FoamNorm is 0 on the tile edge and reaches
    # 1 where the wide blur saturates, i.e. a smooth ~5 m band matching the old 0.6 x 8 m reach.
    foam_blur = _expr(mat, unreal.MaterialExpressionScalarParameter, 120, 300)
    foam_blur.set_editor_property("parameter_name", "WaterFoamBlurTexels")
    foam_blur.set_editor_property("default_value", WATER_FOAM_BLUR_TEXELS)
    foam_cov = _expr(mat, unreal.MaterialExpressionCustom, 300, 320)
    foam_cov.set_editor_property("description", "Shore foam blurred coverage")
    foam_cov.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    foam_cov_inputs = []
    for input_name in ("CovTex", "UV", "FadeTexels", "Owner"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        foam_cov_inputs.append(ci)
    foam_cov.set_editor_property("inputs", foam_cov_inputs)
    foam_cov.set_editor_property("code", WATER_SHORE_COVERAGE_HLSL)
    if not (MEL.connect_material_expressions(cov_obj, "", foam_cov, "CovTex") and
            MEL.connect_material_expressions(uv, "", foam_cov, "UV") and
            MEL.connect_material_expressions(foam_blur, "", foam_cov, "FadeTexels") and
            MEL.connect_material_expressions(owner, "", foam_cov, "Owner")):
        raise RuntimeError("failed to connect shore foam coverage")
    foam_norm = _expr(mat, unreal.MaterialExpressionCustom, 460, 320)
    foam_norm.set_editor_property("description", "Shore foam distance proxy from coverage")
    foam_norm.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    foam_norm_inputs = []
    for input_name in ("Coverage", "AbsXY", "ShoreProx", "BreakerWash", "Crest01",
                       "TypeWeight", "TypeWeightEnabled", "ClassGate", "Wind"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        foam_norm_inputs.append(ci)
    foam_norm.set_editor_property("inputs", foam_norm_inputs)
    foam_norm.set_editor_property("include_file_paths", [precision_field.INCLUDE])
    # The wave node supplies drift (xy, cm) and surviving whitewater (z). Keep the
    # expensive bubble patterns pixel-only and out of the vertex displacement path.
    foam_norm.set_editor_property("code", """
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
float seaGate = smoothstep(0.32, 0.42, typeW);
[branch] if (seaGate <= 1e-4 || ClassGate <= 0.0)
{
    return 0.6;
}
float wLen = length(Wind.xy);
float wSpd = saturate(wLen);
float wBoost = smoothstep(0.28, 1.0, wSpd);
float wGale = smoothstep(0.62, 1.0, wSpd);
float core = smoothstep(0.84, 0.97, Coverage);
float surfFoam = 0.0;
[branch] if (BreakerWash.z > 0.01)
{
    FWSVector2 washXY = WSAdd(LWCAbsXY, WSPromote(BreakerWash.xy));
    // Coverage already selects the surface. Keep the foam continuous across the cut.
    surfFoam = AcSeaFoamSheet(washXY, BreakerWash.z, 0.0, BreakerWash.w) * seaGate;
}

// Wind-scaled open-sea whitecaps + gale spindrift advected along live wind drift.
float capGate = smoothstep(0.85, 1.0, saturate(ClassGate)) * smoothstep(0.48, 0.95, typeW)
    * (1.0 - smoothstep(0.08, 0.40, ShoreProx));
float capFoam = 0.0;
[branch] if (capGate > 0.01)
{
    FWSVector2 windPos = WSAdd(LWCAbsXY, WSPromote(-Wind.zw * 36.0));
    float capNoise = AcWorldValueNoise2(windPos, 320.0, float2(0.0, 0.0), 31.0);
    float capThresh = lerp(0.75, 0.52, wBoost);
    float capDens = capGate * core * smoothstep(capThresh, 0.96, saturate(Crest01))
        * smoothstep(0.34, 0.80, capNoise) * lerp(0.55, 1.35, wBoost);
    float spindrift = 0.0;
    [branch] if (wGale > 0.01)
    {
        float2 wDir = (wLen > 1e-4) ? (Wind.xy / wLen) : float2(1.0, 0.0);
        float2 sBase = -Wind.zw * 0.16;
        float lane = (AcWorldValueNoise2(LWCAbsXY, 140.0, sBase - wDir * 0.45, 28.0)
            + AcWorldValueNoise2(LWCAbsXY, 140.0, sBase, 28.0)
            + AcWorldValueNoise2(LWCAbsXY, 140.0, sBase + wDir * 0.45, 28.0)) * (1.0 / 3.0);
        spindrift = capGate * core * wGale * smoothstep(0.58, 0.86, lane) * smoothstep(0.42, 0.82, capNoise) * 0.48;
    }
    capFoam = AcSeaFoamSheet(windPos, saturate(max(capDens, spindrift)), 20.0);
}
float W = max(surfFoam * 1.12, capFoam * 0.92);
return 0.6 * (1.0 - saturate(W));
""")
    # --- Issue #1581 / #7739: shared player wading wake (MPC_AcWeather) -------------------
    # Read from MPC_AcWeather (written once per frame by UAcWaterDomain) so M_AcWaterSurface and
    # M_AcTerrainSplat evaluate the exact same ripples, churn foam, and swamp duckweed parting
    # continuously across the ownership handoff.
    wading_wake = build_wading_wake_node(
        mat, unreal.load_asset(weather_mpc_obj), wp, absolute_xy, clock, 460, 1560)
    for src, pin, dst in (
            (rendition, "", "Rendition"),
            (shore, "B", "TypeWeight"),
            (type_weight_enabled, "", "TypeWeightEnabled"),
            (foam_class_gate, "", "ClassGate"),
            (shore, "G", "ShoreProx"),
            (edge_cov, "MarshTint", "MarshTint"),
            (edge_cov, "FlowMask", "Flow"),
            (edge_cov, "", "Coverage"),
            (horizon_scale, "", "HorizonScale"),
            (cam_vec, "", "CamVec"),
            (absolute_xy, "", "AbsXY"),
            (clock, "", "Clock"),
            (reduced_motion, "", "Reduced"),
            (wind_param, "", "Wind"),
            (rain_intensity, "", "Rain"),
            (wading_wake, "WakePush", "WakePush"),
            (waves, "Crest01", "Crest01"),
            (waves, "SurfShadow", "SurfShadow"),
            (shore, "A", "DropOff")):
        if not MEL.connect_material_expressions(src, pin, water_palette, dst):
            raise RuntimeError(f"failed to connect water palette input {dst}")
    if not MEL.connect_material_expressions(type_weight_enabled, "", water_keep, "TypeWeightEnabled"):
        raise RuntimeError("failed to connect dedicated water opacity type weight")
    MEL.connect_material_expressions(foam_cov, "", foam_norm, "Coverage")
    MEL.connect_material_expressions(absolute_xy, "", foam_norm, "AbsXY")
    MEL.connect_material_expressions(shore, "G", foam_norm, "ShoreProx")
    if not MEL.connect_material_expressions(waves, "BreakerWash", foam_norm, "BreakerWash"):
        raise RuntimeError("failed to connect breaking wave wash")
    MEL.connect_material_expressions(waves, "Crest01", foam_norm, "Crest01")
    MEL.connect_material_expressions(shore, "B", foam_norm, "TypeWeight")
    MEL.connect_material_expressions(type_weight_enabled, "", foam_norm, "TypeWeightEnabled")
    MEL.connect_material_expressions(foam_class_gate, "", foam_norm, "ClassGate")
    MEL.connect_material_expressions(wind_param, "", foam_norm, "Wind")
    MEL.connect_material_expressions(foam_norm, "", fields, "ShoreNorm")
    MEL.connect_material_expressions(waves, "RouteTaper", fields, "RouteTaper")
    MEL.connect_material_expressions(valid_coverage, "", fields, "LandGate")
    MEL.connect_material_expressions(foam_class_gate, "", fields, "FoamClassGate")
    MEL.connect_material_expressions(quality, "", fields, "Quality")
    MEL.connect_material_expressions(clock, "", fields, "Clock")
    MEL.connect_material_expressions(reduced_motion, "", fields, "Reduced")
    MEL.connect_material_expressions(fields, "Foam", reflection, "ShoreFoam")
    for stamp_index, (pos, radius, dirk, kind) in enumerate(stamp_nodes):
        MEL.connect_material_expressions(pos, "", fields, f"P{stamp_index}")
        MEL.connect_material_expressions(radius, "", fields, f"R{stamp_index}")
        MEL.connect_material_expressions(dirk, "", fields, f"D{stamp_index}")
        MEL.connect_material_expressions(kind, "", fields, f"K{stamp_index}")
    wake = _expr(mat, unreal.MaterialExpressionCustom, 640, 760)
    wake.set_editor_property("description", "Issue #1581 / #7739 wading wake and swamp mat normal compose")
    wake.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    wake_foam_out = unreal.CustomOutput()
    wake_foam_out.set_editor_property("output_name", "WakeFoam")
    wake_foam_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    wake.set_editor_property("additional_outputs", [wake_foam_out])
    wake_inputs = []
    for input_name in ("N", "WakeGrad", "WakeFoamIn", "SwampMatCover", "LandGate", "RouteTaper"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wake_inputs.append(ci)
    wake.set_editor_property("inputs", wake_inputs)
    wake.set_editor_property("code",
        "float Gate = saturate(LandGate) * saturate(RouteTaper);\n"
        "float matCover = saturate(SwampMatCover);\n"
        "float2 finalXY = N.xy * (1.0 - matCover * 0.78) - WakeGrad * Gate;\n"
        "WakeFoam = saturate(WakeFoamIn * Gate);\n"
        "return normalize(float3(finalXY.x, finalXY.y, N.z));")
    for source, output, input_name in (
            (fields, "", "N"),
            (wading_wake, "", "WakeGrad"),
            (wading_wake, "Foam", "WakeFoamIn"),
            (water_palette, "SwampMatCover", "SwampMatCover"),
            (valid_coverage, "", "LandGate"),
            (waves, "RouteTaper", "RouteTaper")):
        if not MEL.connect_material_expressions(source, output, wake, input_name):
            raise RuntimeError(f"failed to connect wading wake compose input {input_name}")
    # The combined normal is a TANGENT-SPACE perturbation: with no waves/stamps it is (0,0,1),
    # the identity that preserves the mesh's own interpolated normal for still classes.
    if not MEL.connect_material_property(wake, "", MP.MP_NORMAL):
        raise RuntimeError("failed to connect dedicated water interaction normal")
    # Coastal swash/whitecaps stay crisp white; wading churn in stagnant marshes tints warm tan.
    foam_color = _expr(mat, unreal.MaterialExpressionCustom, 820, 180)
    foam_color.set_editor_property("description", "Shore and biome-tinted wading wake foam color")
    foam_color.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    fc_inputs = []
    for input_name in ("BaseCol", "ShoreFoam", "WakeFoam", "Marsh"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        fc_inputs.append(ci)
    foam_color.set_editor_property("inputs", fc_inputs)
    foam_color.set_editor_property("code", f"""
float3 whiteFoam = float3({WATER_FOAM_COLOR[0]}, {WATER_FOAM_COLOR[1]}, {WATER_FOAM_COLOR[2]});
float3 swampFroth = float3({WATER_SWAMP_FROTH_COLOR[0]}, {WATER_SWAMP_FROTH_COLOR[1]}, {WATER_SWAMP_FROTH_COLOR[2]});
float3 wakeCol = lerp(whiteFoam, swampFroth, saturate(Marsh) * 0.78);
float f = saturate(ShoreFoam);
float3 aquaFroth = lerp(BaseCol, float3(0.24, 0.46, 0.48), 0.72);
float3 aeratedCol = lerp(aquaFroth, whiteFoam, smoothstep(0.22, 0.86, f));
float fCurve = f * f * (0.42 + 0.58 * f);
float3 col = lerp(BaseCol, aeratedCol, saturate(f * 0.42 + fCurve * 0.58));
return lerp(col, wakeCol, saturate(WakeFoam));
""")
    for source, output, input_name in (
            (water_palette, "", "BaseCol"),
            (fields, "Foam", "ShoreFoam"),
            (wake, "WakeFoam", "WakeFoam"),
            (water_palette, "MarshOut", "Marsh")):
        if not MEL.connect_material_expressions(source, output, foam_color, input_name):
            raise RuntimeError(f"failed to connect water foam color input {input_name}")
    MEL.connect_material_property(foam_color, "", MP.MP_BASE_COLOR)
    # --------------------------------------------------------------------------------------

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", 0.333)
    mat.set_editor_property("two_sided", True)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built water ownership surface -> {obj}")
    for rendition in ("Restored", "Remastered"):
        route_name = f"DA_AcWaterRoute_{rendition}"
        route_obj = f"{mat_path}/{route_name}.{route_name}"
        if unreal.EditorAssetLibrary.does_asset_exist(route_obj):
            unreal.EditorAssetLibrary.delete_asset(route_obj)
        factory = unreal.DataAssetFactory()
        factory.set_editor_property("data_asset_class", unreal.AcWaterRouteDefinition)
        route = tools.create_asset(
            route_name, mat_path, unreal.AcWaterRouteDefinition, factory)
        if route is None:
            # Warm re-run guard (the _fresh_material / MF pattern): the just-deleted package can
            # linger loaded, making create_asset return None. Reuse the loaded object -- WITHOUT
            # this the delete above has already removed the route from disk and the abort left
            # the water rendition unable to resolve its route DataAssets.
            route = unreal.load_asset(route_obj)
        if route is None:
            raise RuntimeError(f"water route data asset creation failed: {route_obj}")
        route.set_editor_property("rendition", 1 if rendition == "Restored" else 2)
        unreal.EditorAssetLibrary.save_asset(route_obj)
    build_breaker_spray_material(tools, world_mpc_obj, weather_mpc_obj, mat_path)
    return obj


def build_breaker_spray_material(tools, world_mpc_obj, weather_mpc_obj,
                                 mat_path=f"{RUNTIME_CONTENT_ROOT}/Water"):
    """Shoreline mesh section 1 carries the spray's rest positions and quad corners."""
    mat, obj = _fresh_material(tools, "M_AcBreakerSpray", mat_path)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("translucency_lighting_mode",
                            unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
    mat.set_editor_property("has_pixel_animation", True)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("max_world_position_offset_displacement", 1000.0)
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    output = unreal.CustomMaterialOutputType
    weather = unreal.load_asset(weather_mpc_obj)

    def connect(source, pin, dest, name):
        if not MEL.connect_material_expressions(source, pin, dest, name):
            raise RuntimeError(f"Cannot connect breaker spray {pin} to {name}")

    def create(cls, x, y):
        node = _expr(mat, cls, x, y)
        if cls == unreal.MaterialExpressionWorldPosition:
            node.set_editor_property("world_position_shader_offset",
                                     unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        return node

    def coord(index):
        node = create(unreal.MaterialExpressionTextureCoordinate, -780, index * 140)
        node.set_editor_property("coordinate_index", index)
        return node

    def collection(name, y):
        node = create(unreal.MaterialExpressionCollectionParameter, -780, y)
        node.set_editor_property("collection", weather)
        node.set_editor_property("parameter_name", name)
        return node

    def texture(name, path, y):
        node = create(unreal.MaterialExpressionTextureObjectParameter, -780, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", unreal.load_asset(path))
        return node

    def custom(description, inputs, code, kind, x, y, extra=None):
        node = create(unreal.MaterialExpressionCustom, x, y)
        node.set_editor_property("description", description)
        node.set_editor_property("output_type", kind)
        node.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcBreakerSpray.ush"])
        if extra:
            parcel = unreal.CustomOutput()
            parcel.set_editor_property("output_name", extra)
            parcel.set_editor_property("output_type", output.CMOT_FLOAT4)
            node.set_editor_property("additional_outputs", [parcel])
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        node.set_editor_property("code", code)
        for name, source in inputs.items():
            connect(source, "", node, name)
        return node

    position = precision_field.add_world_position_cm(create, world_mpc_obj, -1000, -360)
    xy = create(unreal.MaterialExpressionComponentMask, -780, -160)
    for channel in "rgba":
        xy.set_editor_property(channel, channel in "rg")
    connect(position, "", xy, "")
    corner = coord(0)
    launch = custom("Break and release", {
        "AbsXY": xy, "Corner": corner, "SiteUV": coord(1), "Inward": coord(2),
        "Clock": collection("WaterWeatherClock", 420),
        "Wind": collection("WaterSurfaceWind", 560),
        "Reduced": collection("BiomeReducedMotion", 700),
        "ShoreTex": texture("WaterShoreDistance", _shore_default_texture(tools), 840),
        "CovTex": texture("WaterCoverageValidity", _coverage_default_texture(tools), 1080),
    }, """
float3 Shore = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, SiteUV, 0).rgb;
float2 Coverage = Texture2DSampleLevel(CovTex, CovTexSampler, SiteUV, 0).rg;
float Gate = smoothstep(0.32, 0.42, Shore.b) * smoothstep(0.75, 0.95, Coverage.r * Coverage.g);
float3 FromCamera = GetTranslatedWorldPosition(Parameters) - ResolvedView.TranslatedWorldCameraOrigin;
return AcBreakerSpray(LWCAbsXY, SiteUV, Corner, Inward, Shore.g, Gate * (1.0 - saturate(Reduced)),
    Clock, Wind.xy, FromCamera, Parcel);
""", output.CMOT_FLOAT3, -470, 250, extra="Parcel")
    parcel = create(unreal.MaterialExpressionVertexInterpolator, -230, 0)
    connect(launch, "Parcel", parcel, "")
    opacity = custom("Spray and mist", {"Corner": corner, "Parcel": parcel},
                     "return AcSprayOpacity(Corner, Parcel);", output.CMOT_FLOAT1, 0, 30)
    soft = create(unreal.MaterialExpressionDepthFade, 230, 30)
    soft.set_editor_property("fade_distance_default", 9.0)
    connect(opacity, "", soft, "Opacity")
    tint = create(unreal.MaterialExpressionConstant3Vector, 0, -220)
    tint.set_editor_property("constant", unreal.LinearColor(0.90, 0.96, 1.0, 1.0))
    for node, prop in ((launch, MP.MP_WORLD_POSITION_OFFSET), (soft, MP.MP_OPACITY),
                       (tint, MP.MP_BASE_COLOR)):
        if not MEL.connect_material_property(node, "", prop):
            raise RuntimeError(f"Cannot connect spray material property {prop}")
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    return obj


def build_water_underwater_material(tools, mat_path=f"{RUNTIME_CONTENT_ROOT}/Water",
                                    mat_name="M_AcWaterUnderwater"):
    """Build the ADR 0031 P4A underwater post-process material (section 8).

    A bounded MD_PostProcess material the Water domain drives as a weighted blendable on a
    Water-owned unbound PostProcessVolume. It tints the scene toward a body-class water colour by
    depth-driven absorption, adds a mild desaturation, and a slow caustic-like luminance ripple
    (capped by WaterUnderwaterReduced). It changes fog/colour/caustic presentation only and never
    moves the camera, alters input, or drives gameplay/HUD/audio state. The blend weight (0..1) is
    the volume's per-blendable weight, set each frame by the domain; WaterUnderwaterDepth scales
    absorption within that.
    """
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        unreal.EditorAssetLibrary.delete_asset(obj)
    mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    mat.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)

    def _scalar(name, default, y):
        node = _expr(mat, unreal.MaterialExpressionScalarParameter, -420, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", default)
        return node

    depth = _scalar("WaterUnderwaterDepth", 0.0, -120)
    quality = _scalar("WaterUnderwaterQuality", 2.0, -60)
    reduced = _scalar("WaterUnderwaterReduced", 0.0, 0)

    scene = _expr(mat, unreal.MaterialExpressionSceneTexture, -420, 120)
    scene.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)

    tint = _expr(mat, unreal.MaterialExpressionCustom, 40, 0)
    tint.set_editor_property("description", "ADR 0031 P4A underwater absorption tint")
    tint.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    tint_inputs = []
    for input_name in ("Scene", "Depth", "Quality", "Reduced", "Time"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        tint_inputs.append(ci)
    tint.set_editor_property("inputs", tint_inputs)
    tint.set_editor_property("code",
        "float3 water = Quality >= 2.5 ? float3(0.02,0.11,0.16) : float3(0.05,0.16,0.20);\n"
        "float absorb = saturate(Depth);\n"
        "float3 col = lerp(Scene, water, absorb * 0.85);\n"
        "float lum = dot(col, float3(0.299,0.587,0.114));\n"
        "col = lerp(col, lum.xxx, absorb * 0.35);\n"
        "float caustic = sin(Time * lerp(1.2, 0.35, saturate(Reduced))) * 0.5 + 0.5;\n"
        "col *= 1.0 + caustic * absorb * lerp(0.06, 0.0, saturate(Reduced));\n"
        "return col;")
    MEL.connect_material_expressions(scene, "", tint, "Scene")
    MEL.connect_material_expressions(depth, "", tint, "Depth")
    MEL.connect_material_expressions(quality, "", tint, "Quality")
    MEL.connect_material_expressions(reduced, "", tint, "Reduced")
    time_node = _expr(mat, unreal.MaterialExpressionTime, -420, 200)
    MEL.connect_material_expressions(time_node, "", tint, "Time")
    MEL.connect_material_property(tint, "", MP.MP_EMISSIVE_COLOR)

    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built underwater post-process -> {obj}")
    return obj

def build_water_underwater_reviewed_bodies(tools, mat_path=f"{RUNTIME_CONTENT_ROOT}/Water",
                                           asset_name="DA_AcWaterUnderwaterReviewedBodies"):
    """Author the ADR 0031 underwater reviewed-body allowlist data asset (fail-closed).

    The underwater pass enables only over bodies listed here (reviewed bridge/building-free,
    section 8). ADR 0031 P5B's live per-body art review seeds the Ocean/Lake/Pond reference bodies
    (WATER_UNDERWATER_REVIEWED_BODIES); River/Wetland are class-disabled and never listed. An
    absent asset or an unexposed class keeps the allowlist empty (the pass never enables).
    """
    obj = f"{mat_path}/{asset_name}.{asset_name}"
    # Delete any prior generation FIRST, before the class guard, so the allowlist is never left in
    # a stale populated state: if the reflected class is unavailable in a later build we must end
    # with the asset ABSENT (fail-closed -> pass never enables), not with an old list on disk.
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        if not unreal.EditorAssetLibrary.delete_asset(obj):
            raise RuntimeError(
                f"[import_assets] could not delete stale underwater allowlist {obj}; "
                "refusing to leave a possibly stale list on disk")
    reviewed_class = getattr(unreal, "AcWaterUnderwaterReviewed", None)
    row_class = getattr(unreal, "AcWaterUnderwaterReviewedBody", None)
    if reviewed_class is None or row_class is None:
        # Fail-closed: the asset is now absent, so the underwater pass never enables.
        unreal.log_warning(
            "[import_assets] AcWaterUnderwaterReviewed not exposed; underwater allowlist left absent")
        return None
    factory = unreal.DataAssetFactory()
    factory.set_editor_property("data_asset_class", reviewed_class)
    asset = tools.create_asset(asset_name, mat_path, reviewed_class, factory)
    if asset is None:
        asset = unreal.load_asset(obj)
    reviewed = []
    for body_id_hex, label in WATER_UNDERWATER_REVIEWED_BODIES:
        row = row_class()
        row.set_editor_property("body_id_hex", body_id_hex)
        row.set_editor_property("reviewer", "ADR 0031 P5B live per-body art review")
        row.set_editor_property(
            "reason",
            f"{label}: clear of overhead structures at the reviewed vantage; "
            "runtime overlap+ray gate is the per-frame backstop")
        row.set_editor_property("revision", "p5b-v1")
        reviewed.append(row)
    asset.set_editor_property("reviewed_bodies", reviewed)
    if not unreal.EditorAssetLibrary.save_asset(obj):
        raise RuntimeError(f"[import_assets] failed to save underwater allowlist {obj}")
    # Reload and validate the persisted rows so a silent empty/partial save fails the build rather
    # than shipping a wrong allowlist.
    saved = unreal.load_asset(obj)
    saved_rows = saved.get_editor_property("reviewed_bodies") if saved is not None else None
    saved_ids = {r.get_editor_property("body_id_hex") for r in saved_rows} if saved_rows else set()
    expected_ids = {body_id_hex for body_id_hex, _ in WATER_UNDERWATER_REVIEWED_BODIES}
    if saved_ids != expected_ids:
        raise RuntimeError(
            f"[import_assets] underwater allowlist persisted {sorted(saved_ids)}, "
            f"expected {sorted(expected_ids)}")
    unreal.log(
        f"[import_assets] authored underwater reviewed-body allowlist "
        f"({len(reviewed)} bodies) -> {obj}")
    return obj
