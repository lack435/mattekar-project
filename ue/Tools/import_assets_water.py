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
    build_sea_exposure,
    build_wading_wake_node,
)
from import_assets_water_effects import (
    WATER_UNDERWATER_REVIEWED_BODIES,
    build_breaker_spray_material,
    build_water_underwater_material,
    build_water_underwater_reviewed_bodies,
)
from import_assets_water_hlsl import (
    WATER_FOAM_COLOR_HLSL,
    WATER_FOAM_NORMAL_HLSL,
    WATER_PALETTE_HLSL,
    WATER_REFLECTION_HLSL,
    WATER_SHORE_KEEP_WATER_HLSL,
    WATER_SURFACE_FIELDS_HLSL,
    WATER_TEXELS_PER_CELL,
    WATER_TROUGH_INTERIOR_MIN,
    WATER_TROUGH_TAPS_PER_CELL,
    WATER_WAVES_HLSL,
)

WATER_FOAM_BLUR_TEXELS = 4.0

WATER_SHORE_RAISE_CM = 3.0
SHORE_ICE_INCLUDE = "/Plugin/AcBridge/Private/AcShoreIce.ush"
SEASON_COVER_INCLUDE = "/Plugin/AcBridge/Private/AcSeasonCover.ush"

# Issue #1581: path crumbs (imported from import_assets_materials; re-exported here for callers).

def _ice_node(mat, name, x, y, kind, inputs, code, outputs=()):
    node = _expr(mat, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("description", name)
    node.set_editor_property("output_type", kind)
    node.set_editor_property("include_file_paths", [SHORE_ICE_INCLUDE, SEASON_COVER_INCLUDE])
    pins = []
    for pin, _, _ in inputs:
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", pin)
        pins.append(entry)
    node.set_editor_property("inputs", pins)
    extra = []
    for pin, output_type in outputs:
        entry = unreal.CustomOutput()
        entry.set_editor_property("output_name", pin)
        entry.set_editor_property("output_type", output_type)
        extra.append(entry)
    node.set_editor_property("additional_outputs", extra)
    node.set_editor_property("code", code)
    for pin, source, channel in inputs:
        if not unreal.MaterialEditingLibrary.connect_material_expressions(source, channel, node, pin):
            raise RuntimeError(f"failed to wire {name} input {pin}")
    return node


def build_water_surface_master(tools, world_mpc_obj, weather_mpc_obj,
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

    rest_wp = rest_position_node(unreal.MaterialExpressionWorldPosition, -900, 180)
    cam_pos = _expr(mat, unreal.MaterialExpressionCameraPositionWS, -900, 260)
    cam_dist = _expr(mat, unreal.MaterialExpressionDistance, -720, 220)
    MEL.connect_material_expressions(rest_wp, "", cam_dist, "A")
    MEL.connect_material_expressions(cam_pos, "", cam_dist, "B")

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
    for input_name in ("Coverage", "TypeWeight", "TypeWeightEnabled", "Ice"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        water_keep_inputs.append(ci)
    water_keep.set_editor_property("inputs", water_keep_inputs)
    water_keep.set_editor_property("include_file_paths", [SHORE_ICE_INCLUDE, SEASON_COVER_INCLUDE])
    water_keep.set_editor_property("code", WATER_SHORE_KEEP_WATER_HLSL)
    if not (MEL.connect_material_expressions(edge_cov, "", water_keep, "Coverage") and
            MEL.connect_material_expressions(shore, "B", water_keep, "TypeWeight")):
        raise RuntimeError("failed to connect dedicated water opacity")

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
                       "Crest01", "SurfShadow", "DropOff", "Winter", "CamDist"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        palette_inputs.append(ci)
    water_palette.set_editor_property("inputs", palette_inputs)
    water_palette.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
    water_palette.set_editor_property("code", WATER_PALETTE_HLSL)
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
    for input_name in ("Quality", "BoundaryRough", "SpecOverride", "RoughOverride", "FilmRoughAdd", "Marsh", "SwampMat", "ShoreFoam", "Abyss", "CamDist"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        refl_inputs.append(ci)
    reflection.set_editor_property("inputs", refl_inputs)
    reflection.set_editor_property("code", WATER_REFLECTION_HLSL)
    MEL.connect_material_expressions(quality, "", reflection, "Quality")
    MEL.connect_material_expressions(boundary, "R", reflection, "BoundaryRough")
    MEL.connect_material_expressions(spec_override, "", reflection, "SpecOverride")
    MEL.connect_material_expressions(rough_override, "", reflection, "RoughOverride")
    MEL.connect_material_expressions(water_palette, "FilmRoughAdd", reflection, "FilmRoughAdd")
    MEL.connect_material_expressions(water_palette, "MarshOut", reflection, "Marsh")
    MEL.connect_material_expressions(water_palette, "SwampMatOut", reflection, "SwampMat")
    MEL.connect_material_expressions(water_palette, "AbyssOut", reflection, "Abyss")
    MEL.connect_material_expressions(cam_dist, "", reflection, "CamDist")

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
    far_sea_range = _expr(mat, unreal.MaterialExpressionCollectionParameter, -300, 550)
    far_sea_range.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    far_sea_range.set_editor_property("parameter_name", "WaterFarSeaRangeCm")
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
    exposure = build_sea_exposure(mat, absolute_xy, shore.get_editor_property("texture"), -560, 2580)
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
        "Coverage", "ShoreNorm", "ShoreProx", "ShoreTex", "Validity", "SeaExposure",
        "CovTex", "RaiseCm", "ScanValid", "MeshSubdiv",
        "TypeWeight", "TypeWeightEnabled", "MarshTint", "Flow", "FlowField", "FlowOwner", "Rain", "DropOff", "Coast",
        "WpoEnabled", "CamDist", "FarSeaRange",
    ]
    wave_inputs = []
    for input_name in wave_input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wave_inputs.append(ci)
    waves.set_editor_property("inputs", wave_inputs)
    waves.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
    waves.set_editor_property("code", WATER_WAVES_HLSL)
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
    MEL.connect_material_expressions(exposure, "R", waves, "SeaExposure")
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
    # Issue #8567: static switch lets MI_AcWaterSurface_Far compile with zero WPO (so Static
    # ProceduralMeshComponents skip both WPO vertex work and RenderVelocities completely) while
    # keeping normal-map chop/swell sparkle, color, and reflections in the pixel shader.
    wpo_one = _expr(mat, unreal.MaterialExpressionConstant, -160, 1340)
    wpo_one.set_editor_property("r", 1.0)
    wpo_zero = _expr(mat, unreal.MaterialExpressionConstant, -160, 1400)
    wpo_zero.set_editor_property("r", 0.0)
    wpo_flag_switch = _expr(mat, unreal.MaterialExpressionStaticSwitchParameter, 20, 1360)
    wpo_flag_switch.set_editor_property("parameter_name", "WaterWaveWpoEnabled")
    wpo_flag_switch.set_editor_property("default_value", True)
    MEL.connect_material_expressions(wpo_one, "", wpo_flag_switch, "True")
    MEL.connect_material_expressions(wpo_zero, "", wpo_flag_switch, "False")
    MEL.connect_material_expressions(wpo_flag_switch, "", waves, "WpoEnabled")
    MEL.connect_material_expressions(cam_dist, "", waves, "CamDist")
    MEL.connect_material_expressions(far_sea_range, "", waves, "FarSeaRange")
    zero_wpo_vec = _expr(mat, unreal.MaterialExpressionConstant3Vector, 260, 960)
    zero_wpo_vec.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
    wpo_output_switch = _expr(mat, unreal.MaterialExpressionStaticSwitchParameter, 420, 920)
    wpo_output_switch.set_editor_property("parameter_name", "WaterWaveWpoEnabled")
    wpo_output_switch.set_editor_property("default_value", True)
    MEL.connect_material_expressions(waves, "", wpo_output_switch, "True")
    MEL.connect_material_expressions(zero_wpo_vec, "", wpo_output_switch, "False")
    if not MEL.connect_material_property(wpo_output_switch, "", MP.MP_WORLD_POSITION_OFFSET):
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
    fields.set_editor_property("code", WATER_SURFACE_FIELDS_HLSL)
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
                       "TypeWeight", "TypeWeightEnabled", "ClassGate", "Wind", "SeaExposure"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        foam_norm_inputs.append(ci)
    foam_norm.set_editor_property("inputs", foam_norm_inputs)
    foam_norm.set_editor_property("include_file_paths", [precision_field.INCLUDE])
    # The wave node supplies drift (xy, cm) and surviving whitewater (z). Keep the
    # expensive bubble patterns pixel-only and out of the vertex displacement path.
    foam_norm.set_editor_property("code", WATER_FOAM_NORMAL_HLSL)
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
            (shore, "A", "DropOff"),
            (cam_dist, "", "CamDist")):
        if not MEL.connect_material_expressions(src, pin, water_palette, dst):
            raise RuntimeError(f"failed to connect water palette input {dst}")
    if not MEL.connect_material_expressions(type_weight_enabled, "", water_keep, "TypeWeightEnabled"):
        raise RuntimeError("failed to connect dedicated water opacity type weight")
    MEL.connect_material_expressions(foam_cov, "", foam_norm, "Coverage")
    MEL.connect_material_expressions(absolute_xy, "", foam_norm, "AbsXY")
    MEL.connect_material_expressions(exposure, "R", foam_norm, "SeaExposure")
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
    for input_name in ("N", "WakeGrad", "WakeFoamIn", "SwampMatCover", "LandGate", "RouteTaper", "CamVec"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wake_inputs.append(ci)
    wake.set_editor_property("inputs", wake_inputs)
    wake.set_editor_property("code",
        "float Gate = saturate(LandGate) * saturate(RouteTaper);\n"
        "float matCover = saturate(SwampMatCover);\n"
        "float2 finalXY = N.xy * (1.0 - matCover * 0.78) - WakeGrad * Gate;\n"
        "WakeFoam = saturate(WakeFoamIn * Gate);\n"
        "return AcLevelWaterReflection(normalize(float3(finalXY.x, finalXY.y, N.z)), CamVec);")
    wake.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
    for source, output, input_name in (
            (fields, "", "N"),
            (wading_wake, "", "WakeGrad"),
            (wading_wake, "Foam", "WakeFoamIn"),
            (water_palette, "SwampMatCover", "SwampMatCover"),
            (valid_coverage, "", "LandGate"),
            (waves, "RouteTaper", "RouteTaper"),
            (cam_vec, "", "CamVec")):
        if not MEL.connect_material_expressions(source, output, wake, input_name):
            raise RuntimeError(f"failed to connect wading wake compose input {input_name}")
    # The combined normal is a TANGENT-SPACE perturbation: with no waves/stamps it is (0,0,1),
    # the identity that preserves the mesh's own interpolated normal for still classes.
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
    foam_color.set_editor_property("code", WATER_FOAM_COLOR_HLSL)
    for source, output, input_name in (
            (water_palette, "", "BaseCol"),
            (fields, "Foam", "ShoreFoam"),
            (wake, "WakeFoam", "WakeFoam"),
            (water_palette, "MarshOut", "Marsh")):
        if not MEL.connect_material_expressions(source, output, foam_color, input_name):
            raise RuntimeError(f"failed to connect water foam color input {input_name}")
    season = _expr(mat, unreal.MaterialExpressionCollectionParameter, 300, -640)
    season.set_editor_property("collection", unreal.load_asset(world_mpc_obj))
    season.set_editor_property("parameter_name", "SeasonWinter")
    # #8155: the body's Winter shelter (UAcWaterDomain binds it per MID; unbound 0): a pond in a warm region grows no
    # shore ice and keeps its duckweed, as its banks keep their plants.
    shelter = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, -560)
    shelter.set_editor_property("parameter_name", "WaterWinterShelter")
    shelter.set_editor_property("default_value", 0.0)
    open_winter = _expr(mat, unreal.MaterialExpressionOneMinus, 400, -560)
    winter = _expr(mat, unreal.MaterialExpressionMultiply, 500, -600)
    if not (MEL.connect_material_expressions(shelter, "", open_winter, "")
            and MEL.connect_material_expressions(season, "", winter, "A")
            and MEL.connect_material_expressions(open_winter, "", winter, "B")):
        raise RuntimeError("failed to connect the sheltered Winter weight")
    if not MEL.connect_material_expressions(winter, "", water_palette, "Winter"):
        raise RuntimeError("failed to connect duckweed dormancy")
    kinds = unreal.CustomMaterialOutputType
    ice = _ice_node(mat, "Freshwater ice fringe", 750, -580, kinds.CMOT_FLOAT4, (
        ("AbsXY", absolute_xy, ""), ("Winter", winter, ""), ("Coverage", edge_cov, ""),
        ("TypeWeight", shore, "B"), ("Enabled", type_weight_enabled, ""),
        ("ClassGate", foam_class_gate, ""), ("Marsh", edge_cov, "MarshTint"),
        ("Speed", boundary, "A"), ("Distance01", shore, "R")),
        "return AcShoreIceBandForSheet(LWCAbsXY, saturate(Winter) * Enabled, Coverage, TypeWeight, "
        "ClassGate, Marsh, Speed, Distance01);")
    if not MEL.connect_material_expressions(ice, "", water_keep, "Ice"):
        raise RuntimeError("failed to connect seasonal shore coverage")
    if not MEL.connect_material_property(water_keep, "", MP.MP_OPACITY_MASK):
        raise RuntimeError("failed to connect dedicated water opacity mask")
    surface = _ice_node(mat, "Snow dust and cracked ice", 1160, 80, kinds.CMOT_FLOAT3, (
        ("AbsXY", absolute_xy, ""), ("Ice", ice, ""), ("Water", foam_color, ""),
        ("WaterNormal", wake, ""), ("WaterRough", reflection, ""), ("WaterSpec", reflection, "Specular")),
        "return AcShoreIceSurfaceSheet(LWCAbsXY, Ice, Water, WaterNormal, WaterRough, WaterSpec, "
        "SurfaceNormal, Rough, Spec);",
        (("SurfaceNormal", kinds.CMOT_FLOAT3), ("Rough", kinds.CMOT_FLOAT1), ("Spec", kinds.CMOT_FLOAT1)))
    for pin, prop in (("", MP.MP_BASE_COLOR), ("SurfaceNormal", MP.MP_NORMAL),
                      ("Rough", MP.MP_ROUGHNESS), ("Spec", MP.MP_SPECULAR)):
        if not MEL.connect_material_property(surface, pin, prop):
            raise RuntimeError(f"failed to connect winter water {prop}")
    # --------------------------------------------------------------------------------------

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", 0.333)
    mat.set_editor_property("two_sided", True)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built water ownership surface -> {obj}")
    return obj


def build_far_sea_water_instance(tools, master_obj,
                                 mat_path=f"{RUNTIME_CONTENT_ROOT}/Water",
                                 inst_name="MI_AcWaterSurface_Far"):
    """Build the wave-free far-sea MaterialInstanceConstant (#8567).

    Disables WaterWaveWpoEnabled so UE strips WorldPositionOffset and omits far sea tiles from
    RenderVelocities while keeping normal-map chop/swell sparkle, reflections, and color.
    """
    parent = unreal.load_asset(master_obj)
    if parent is None:
        raise RuntimeError(f"failed to load water surface master {master_obj}")
    inst_obj = f"{mat_path}/{inst_name}.{inst_name}"
    inst = unreal.load_asset(inst_obj) if unreal.EditorAssetLibrary.does_asset_exist(inst_obj) else None
    if inst is None:
        inst = tools.create_asset(
            inst_name, mat_path, unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew())
    if not isinstance(inst, unreal.MaterialInstanceConstant):
        raise RuntimeError(f"failed to create far sea water material instance {inst_obj}")
    mel = unreal.MaterialEditingLibrary
    mel.set_material_instance_parent(inst, parent)
    mel.set_material_instance_static_switch_parameter_value(inst, "WaterWaveWpoEnabled", False)
    mel.update_material_instance(inst)
    if mel.get_material_instance_static_switch_parameter_value(inst, "WaterWaveWpoEnabled"):
        raise RuntimeError(f"failed to disable WaterWaveWpoEnabled on {inst_obj}")
    if not unreal.EditorAssetLibrary.save_loaded_asset(inst):
        raise RuntimeError(f"failed to save far sea water material instance {inst_obj}")
    unreal.log(f"[import_assets] built wave-free far sea water instance -> {inst_obj}")
    return inst_obj


def build_water_surface_material(tools, world_mpc_obj, weather_mpc_obj,
                                 mat_path=f"{RUNTIME_CONTENT_ROOT}/Water",
                                 mat_name="M_AcWaterSurface"):
    obj = build_water_surface_master(tools, world_mpc_obj, weather_mpc_obj, mat_path, mat_name)
    build_far_sea_water_instance(tools, obj, mat_path)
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
