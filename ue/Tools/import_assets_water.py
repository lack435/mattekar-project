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
    RUNTIME_CONTENT_ROOT,
    WATER_FOAM_BUBBLE_HLSL,
    WATER_FOAM_COLOR,
    WATER_FOAM_NOISE_HLSL,
    WATER_SHORE_COVERAGE_HLSL,
    WATER_SHORE_FADE_TEXELS,
    _coverage_default_texture,
    _expr,
    _fresh_material,
    _shore_default_texture,
)

WATER_FOAM_BLUR_TEXELS = 4.0

# Issue #1119 round 2 (user verdict on the static patches: "white splotches riding vertically
# with the waves, not foam coming in from the wave breaks"): foam is a WASH FRONT. Pulses are born
# seaward and travel toward the waterline (S decreasing) with a sharp leading edge and a decaying
# tail, the way a broken wave's foam runs up a beach; the shared noise then breaks each front into
# patches. Expects `S` (0 at the waterline, growing seaward), `T` (seconds, already motion-scaled)
# and `WashCycles` (pulses per unit S) in scope; leaves `Wash` in [0, 1]. Both owners use it.
# Issue #1119 round 6 (user: "the foam that the waves would bring in, that would move from the
# water towards the shoreline"). Foam is no longer a rim ON the waterline -- it is INCOMING SWASH:
# broken fronts that form across the near-shore water and ride shoreward, tied to the wave crests,
# handing off to a moving band the terrain owner carries the last few metres to the waterline. The
# dedicated fronts and the terrain band each build their wash inline (they ride different distance
# axes -- the dedicated the shore-proximity plane, the terrain the water blend weight), so there is
# no shared wash snippet.
# The dedicated foam is let into the near-opaque OUTER fringe (Coverage > WATER_FOAM_CORE_GATE,
# relaxed from WATER_SHORE_CORE_CUT 0.97) so the incoming fronts reach close to the waterline;
# verified night + motion that the golden-ratio dither + bubble breakup do not relattice there.
# This reopens the #1102 fringe the review had tightened -- flagged in the PR and the RESUME/ADR.
WATER_FOAM_CORE_GATE = 0.90

WATER_FOAM_DEDICATED_GAIN = 4.0

# Issue #1164 open-sea WHITECAPS: foam born on the highest swell crests out on open water (no
# shore proximity needed), gated to the full-foam classes (Ocean / the terrain-derived sea) and to
# the deep-sea end of the type weight, broken by the shared noise + bubble lace. Modest gain: the
# encoded foam alpha on a cap peaks at about this value.
WATER_FOAM_WHITECAP_GAIN = 0.45

WATER_SHORE_RAISE_CM = 3.0

WATER_SHORE_KEEP_WATER_HLSL = """
float Opacity = smoothstep(0.5, 0.95, Coverage);
// Golden-ratio temporal sequence: per pixel the thresholds over successive frames form a
// low-discrepancy (Weyl) set whose running mean is the opacity, so TAA/TSR converge to a true
// mix. The 8-phase gradient-noise shift alone left pixels that were always kept or always
// dropped at a given opacity -- a static lattice no resolver could average.
float Base = InterleavedGradientNoise(Parameters.SvPosition.xy, 0.0);
float R = frac(Base + 0.61803398875 * (float)(View.StateFrameIndex % 64u));
return Opacity > R ? 1.0 : 0.0;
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

# Issue #1581: path crumbs the wading wake binds per MID (WaterWakeCrumb0..N-1). Must match
# FAcWaterWadingWakeV1::CrumbCount and AC_WATER_WAKE_CRUMBS in AcWaterWake.ush.
WATER_WAKE_CRUMBS = 12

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
    absolute_pos = precision_field.add_world_position_cm(
        lambda cls, ex, ey: _expr(mat, cls, ex, ey), world_mpc_obj, -760, -260)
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
    valid_coverage = _expr(mat, unreal.MaterialExpressionMultiply, 300, -80)
    MEL.connect_material_expressions(coverage, "R", valid_coverage, "A")
    MEL.connect_material_expressions(coverage, "G", valid_coverage, "B")
    owner = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, -180)
    owner.set_editor_property("parameter_name", "WaterDedicatedOwner")
    owner.set_editor_property("default_value", 0.0)
    # Issue #1102 shoreline fade (see the WATER_SHORE_* block comment at the top of the file).
    # The keep mask is smoothstep(0.5, 0.95, C) of the BLURRED validity-gated coverage, resolved
    # by a temporal dither: zero exactly on the tile edge (the bilinear half-way contour), one
    # well inside, and the surface sits WaterShoreRaiseCm above the classic plane (WPO below) so
    # the uncut fringe terrain reads through the thinning water. The terrain splat evaluates the
    # identical blurred coverage and only cuts where C > WATER_SHORE_CORE_CUT -- strictly inside
    # this mask's fully opaque region. Opacity 0 always discards / 1 always keeps (NaN-safe, the
    # #1048 contract); the previously phantom overhanging beach tiles stay discarded.
    fade_texels = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, -260)
    fade_texels.set_editor_property("parameter_name", "WaterShoreFadeTexels")
    fade_texels.set_editor_property("default_value", WATER_SHORE_FADE_TEXELS)
    cov_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 300, -340)
    cov_obj.set_editor_property("parameter_name", "WaterCoverageValidity")
    cov_obj.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    edge_cov = _expr(mat, unreal.MaterialExpressionCustom, 460, -120)
    edge_cov.set_editor_property("description", "Shoreline blurred coverage (shared with the terrain cut)")
    edge_cov.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    edge_cov_inputs = []
    for input_name in ("CovTex", "UV", "FadeTexels", "Owner"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        edge_cov_inputs.append(ci)
    edge_cov.set_editor_property("inputs", edge_cov_inputs)
    edge_cov.set_editor_property("code", WATER_SHORE_COVERAGE_HLSL)
    if not (MEL.connect_material_expressions(cov_obj, "", edge_cov, "CovTex") and
            MEL.connect_material_expressions(uv, "", edge_cov, "UV") and
            MEL.connect_material_expressions(fade_texels, "", edge_cov, "FadeTexels") and
            MEL.connect_material_expressions(owner, "", edge_cov, "Owner")):
        raise RuntimeError("failed to connect dedicated water shoreline coverage")
    owner_dither = _expr(mat, unreal.MaterialExpressionCustom, 620, -80)
    owner_dither.set_editor_property("description", "Shoreline fade (temporal dither, water keep)")
    owner_dither.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    owner_dither_input = unreal.CustomInput()
    owner_dither_input.set_editor_property("input_name", "Coverage")
    owner_dither.set_editor_property("inputs", [owner_dither_input])
    owner_dither.set_editor_property("code", WATER_SHORE_KEEP_WATER_HLSL)
    if not MEL.connect_material_expressions(edge_cov, "", owner_dither, "Coverage"):
        raise RuntimeError("failed to connect dedicated water opacity")
    MEL.connect_material_property(owner_dither, "", MP.MP_OPACITY_MASK)

    rendition = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 200)
    rendition.set_editor_property("parameter_name", "WaterEffectiveRendition")
    rendition.set_editor_property("default_value", 1.0)
    quality = _expr(mat, unreal.MaterialExpressionScalarParameter, 300, 260)
    quality.set_editor_property("parameter_name", "WaterQuality")
    quality.set_editor_property("default_value", 2.0)
    color = _expr(mat, unreal.MaterialExpressionCustom, 500, 180)
    color.set_editor_property("description", "Conservative P2 water rendition palette")
    color.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    rendition_input = unreal.CustomInput(); rendition_input.set_editor_property("input_name", "Rendition")
    color.set_editor_property("inputs", [rendition_input])
    # Deep-water albedo, calibrated against AC's overbright flat SkyLight (the #1009 audit):
    # real water is dark at steep view angles -- light enters and does not come back -- and the
    # prior palette (0.16-band green) rendered as a milky ice-like slab under the raster ambient.
    # Grazing angles still pale toward the sky through Fresnel, which is what sells it as water.
    color.set_editor_property("code",
        "return Rendition >= 2.5 ? float3(0.006,0.028,0.042) : float3(0.008,0.035,0.050);")
    MEL.connect_material_expressions(rendition, "", color, "Rendition")
    # Fresnel horizon tint (the #1009 audit): at eye-level grazing angles the surface is
    # dominated by its environment response, and under the raster profile that environment is a
    # featureless overbright flat SkyLight -- faithful Fresnel renders it as a white ice-like
    # sheet. Blend the DEEP albedo toward a chosen muted horizon-water tone instead, so grazing
    # reads as overcast lake water; true specular stays tiny (F0 0.004-0.006), so under Lumen the
    # real scene reflections still take over at grazing.
    horizon = _expr(mat, unreal.MaterialExpressionConstant3Vector, 500, 260)
    horizon.set_editor_property("constant", unreal.LinearColor(0.035, 0.065, 0.09, 1.0))
    # ADR 0041 s5 (issue #1009 water-under-the-remaster): the horizon tint above is DAYTIME-tuned
    # (a muted overcast-lake pale). At night it reads as a milky sheen that no darkness can kill,
    # because the tint is an unlit albedo blend, not a lighting response. The runtime scales it by
    # this parameter (day 1; blended toward ac.water.HorizonTintScaleNight by the night blend), so
    # night water goes dark and the raised remaster specular can carry the read via real Lumen
    # reflections. Default 1 = authored day tint everywhere = raster byte-identical.
    # Issue #1268 follow-up: one global value (the night blend moves it every frame through dusk
    # and dawn), so it is a MPC_AcWeather parameter written once per frame by UAcWaterDomain,
    # not a per-MID scalar written per region per frame. Collection default 1 keeps day tint.
    horizon_scale = _expr(mat, unreal.MaterialExpressionCollectionParameter, 360, 260)
    horizon_scale.set_editor_property("collection", unreal.load_asset(weather_mpc_obj))
    horizon_scale.set_editor_property("parameter_name", "WaterHorizonTintScale")
    horizon_scaled = _expr(mat, unreal.MaterialExpressionMultiply, 590, 265)
    MEL.connect_material_expressions(horizon, "", horizon_scaled, "A")
    MEL.connect_material_expressions(horizon_scale, "", horizon_scaled, "B")
    grazing = _expr(mat, unreal.MaterialExpressionFresnel, 500, 330)
    grazing.set_editor_property("exponent", 3.5)
    grazing.set_editor_property("base_reflect_fraction", 0.03)
    depth_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 640, 200)
    MEL.connect_material_expressions(color, "", depth_color, "A")
    MEL.connect_material_expressions(horizon_scaled, "", depth_color, "B")
    MEL.connect_material_expressions(grazing, "", depth_color, "Alpha")
    # Base color is driven by the P3B foam lerp below (color -> foam_color -> MP_BASE_COLOR).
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
    for input_name in ("Quality", "BoundaryRough", "SpecOverride", "RoughOverride"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        refl_inputs.append(ci)
    reflection.set_editor_property("inputs", refl_inputs)
    reflection.set_editor_property("code",
        "float q = clamp(Quality, 0.0, 3.0);\n"
        "float tierRough = (q < 0.5) ? 0.55 : (q < 1.5) ? 0.40 : (q < 2.5) ? 0.26 : 0.14;\n"
        # Specular here is UE F0 scale (F0 = 0.08 * Specular), and grazing reflectance is the
        # engine's F90 = saturate(50 * F0). AC's raster rig runs a very bright flat SkyLight
        # (ac.WorldAmbientScale) whose specular-IBL term is albedo-independent, so at eye-level
        # grazing angles even a few percent F90 mirrors that featureless sky and washes the whole
        # surface into a milky ice-like sheet (the #1009 white-water finding -- only visible once
        # the validity fix let the surface render at full opacity). 0.01/0.015 keeps F90 at
        # ~0.04/0.06 so the raster read is carried by the deep albedo + Fresnel horizon tint;
        # the ADR 0041 remaster profile raises it via WaterSpecularOverride when Lumen provides
        # real reflections.
        "Specular = (SpecOverride >= 0.0) ? clamp(SpecOverride, 0.0, 1.0)\n"
        "    : ((q < 2.5) ? 0.01 : 0.015);\n"
        "float seam = saturate(BoundaryRough);\n"
        "if (RoughOverride >= 0.0)\n"
        "    return max(clamp(RoughOverride, 0.0, 1.0), 0.48 * seam);\n"
        "float boundaryRough = lerp(0.22, 0.48, seam);\n"
        "return max(tierRough, boundaryRough);")
    MEL.connect_material_expressions(quality, "", reflection, "Quality")
    MEL.connect_material_expressions(boundary, "R", reflection, "BoundaryRough")
    MEL.connect_material_expressions(spec_override, "", reflection, "SpecOverride")
    MEL.connect_material_expressions(rough_override, "", reflection, "RoughOverride")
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
    # Issue #1102: the whole surface is lifted WaterShoreRaiseCm above the classic water plane so
    # the fringe terrain (no longer cut there) sits strictly below the thinning water instead of
    # z-fighting it; a uniform few-cm lift is invisible everywhere else. The waves node needs the
    # same value for the trough floor.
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
    # Issue #1119: the unattenuated wave phase (0 trough .. 1 crest) so the shore foam can be born
    # on the crests that break near the shore instead of sitting on a fixed world pattern.
    wave_crest_out = unreal.CustomOutput()
    wave_crest_out.set_editor_property("output_name", "Crest01")
    wave_crest_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    waves.set_editor_property(
        "additional_outputs", [wave_normal_out, wave_atten_out, wave_route_out, wave_crest_out])
    wave_input_names = [
        "AbsXY", "UV", "Wind", "Band0", "Band1", "Band2", "Swell",
        "NeighborNegX", "NeighborPosX", "NeighborNegY", "NeighborPosY",
        "Clock", "Seed", "Crest", "PhaseVel", "NormalStrength", "ShoreFade01", "Reduced",
        "Coverage", "ShoreNorm", "Validity",
        "CovTex", "RaiseCm", "ScanValid",
        "TypeWeight", "TypeWeightEnabled",
    ]
    wave_inputs = []
    for input_name in wave_input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wave_inputs.append(ci)
    waves.set_editor_property("inputs", wave_inputs)
    waves.set_editor_property("include_file_paths", [precision_field.INCLUDE])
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
        "float h = 0.0; float dhx = 0.0; float dhy = 0.0;\n"
        "for (int i = 0; i < 3; i++) {\n"
        "  float amp = bands[i].x * typeW; float wl = max(bands[i].y, 1.0); float dir = bands[i].z;\n"
        "  float nb = lerp(N2, N1, 0.5 * (float)i);\n"
        "  amp *= lerp(0.6, 1.4, nb);\n"
        "  float2 d = float2(cos(dir), sin(dir));\n"
        "  d = normalize(lerp(d, wdir, 0.25));\n"
        "  float k = 6.2831853 / wl;\n"
        "  // Phase speed is k * c: PhaseVel is the recipe phase velocity in cm/s and k is rad/cm,\n"
        "  // so the product is rad/s against the seconds clock. P3A shipped an extra 0.01 here,\n"
        "  // which put a 5 m band at one cycle per ~13 min -- every recipe read as static until\n"
        "  // the #1009 night water recert caught it.\n"
        "  float phase = dot(AbsXY, d) * k + Clock * velScale * (k * PhaseVel) + ph\n"
        "              + (N1 - 0.5) * 5.0 + (N2 - 0.5) * 2.0 * (float)i;\n"
        "  h += amp * sin(phase);\n"
        "  dhx += amp * cos(phase) * k * d.x;\n"
        "  dhy += amp * cos(phase) * k * d.y;\n"
        "}\n"
        "h *= motion;\n"
        "float halfCT = 0.5 * Crest;\n"
        "h = clamp(h, -halfCT, halfCT);\n"
        "Crest01 = saturate(0.5 + 0.5 * h / max(halfCT, 1.0));\n"
        "// Issue #1632: the chop above is the per-pixel normal and crest phase ONLY. The mesh has\n"
        "// one vertex per 24 m cell, so displacing by bands this short (and by the ~9 m / ~3 m\n"
        "// noise in their phase) sampled the sum every 24 m: heaving facets that matched neither\n"
        "// the normals nor the flat waterline a wader stands at. Geometry is the swell alone: one\n"
        "// clean sine at least four cells long (AcWaterDomainInternal::MinimumGeometricWavelengthCm)\n"
        "// with no body seed, wind blend or noise, so every open-water body shares one continuous\n"
        "// field and a wind shift cannot swing a phase of tens of km of AbsXY times k. It advances\n"
        "// at the deep-water rate omega = sqrt(g k), g = 981 cm/s^2 (~10 s at 160 m).\n"
        "float sAmp = Swell.x * typeW;\n"
        "float sK = 6.2831853 / max(Swell.y, 1.0);\n"
        "float2 sD = float2(cos(Swell.z), sin(Swell.z));\n"
        "float sPhase = dot(AbsXY, sD) * sK + Clock * velScale * sqrt(981.0 * sK);\n"
        "float geo = clamp(sAmp * sin(sPhase) * motion, -halfCT, halfCT);\n"
        "dhx += sAmp * cos(sPhase) * sK * sD.x;\n"
        "dhy += sAmp * cos(sPhase) * sK * sD.y;\n"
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
        "// Issue #1118: terrain survives under this surface in the #1102 fade fringe (and on any\n"
        "// steep texel), RaiseCm below the plane. Floor the trough at -0.8 * RaiseCm unless this\n"
        "// vertex is CONSERVATIVELY interior: every ownership texel across +-1 mesh cell -- the\n"
        "// footprint of every triangle touching it -- is fully owned and valid. Vertices sit on\n"
        "// texel boundaries, so bilinear taps two texels apart each average one 2x2 block and\n"
        "// tile the footprint exactly. The texture's neighbour gutter is one cell + 1, so a\n"
        "// border vertex reads real neighbour texels and both tiles agree on it. WPO\n"
        "// interpolates linearly, so a floored vertex bounds its fragments, and an interior\n"
        "// vertex's triangles lie entirely over cut terrain. No lift: the mean height (the\n"
        "// waterline on a wading character) is the recipe's. A vertex at or above the floor keeps\n"
        "// its height whatever the scan says, so only a deeper trough pays for the 289 taps.\n"
        "float floorCm = -0.8 * RaiseCm;\n"
        "[branch] if (geo < floorCm)\n"
        "{\n"
        "  uint CW, CH;\n"
        "  CovTex.GetDimensions(CW, CH);\n"
        "  float2 tapUV = 2.0 / float2(max(CW, 1u), max(CH, 1u));\n"
        "  float minOwn = 1.0;\n"
        f"  [loop] for (int ty = -{WATER_TROUGH_TAPS_PER_CELL}; ty <= {WATER_TROUGH_TAPS_PER_CELL}; ++ty)\n"
        "  {\n"
        f"    [loop] for (int tx = -{WATER_TROUGH_TAPS_PER_CELL}; tx <= {WATER_TROUGH_TAPS_PER_CELL}; ++tx)\n"
        "    {\n"
        "      float2 S = Texture2DSampleLevel(CovTex, CovTexSampler,\n"
        "                                      saturate(UV + float2(tx, ty) * tapUV), 0).rg;\n"
        "      minOwn = min(minOwn, S.r * S.g);\n"
        "    }\n"
        "  }\n"
        f"  float interior = (minOwn >= {WATER_TROUGH_INTERIOR_MIN}) ? saturate(ScanValid) : 0.0;\n"
        "  geo = max(geo, lerp(floorCm, -halfCT, interior));\n"
        "}\n"
        "float ns = NormalStrength * motion * atten;\n"
        "WaveNormal = normalize(float3(-dhx * ns, -dhy * ns, 1.0));\n"
        "return float3(0.0, 0.0, geo);")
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
    MEL.connect_material_expressions(shore_vertex, "R", waves, "ShoreNorm")
    MEL.connect_material_expressions(cov_vertex, "G", waves, "Validity")
    MEL.connect_material_expressions(cov_obj, "", waves, "CovTex")
    MEL.connect_material_expressions(raise_cm, "", waves, "RaiseCm")
    MEL.connect_material_expressions(trough_scan_valid, "", waves, "ScanValid")
    MEL.connect_material_expressions(shore_vertex, "B", waves, "TypeWeight")
    MEL.connect_material_expressions(type_weight_enabled, "", waves, "TypeWeightEnabled")
    raise_xy = _expr(mat, unreal.MaterialExpressionConstant2Vector, 200, 1060)
    raise_xy.set_editor_property("r", 0.0); raise_xy.set_editor_property("g", 0.0)
    raise_vec = _expr(mat, unreal.MaterialExpressionAppendVector, 340, 1000)
    MEL.connect_material_expressions(raise_xy, "", raise_vec, "A")
    MEL.connect_material_expressions(raise_cm, "", raise_vec, "B")
    wpo_raised = _expr(mat, unreal.MaterialExpressionAdd, 480, 960)
    MEL.connect_material_expressions(waves, "", wpo_raised, "A")
    MEL.connect_material_expressions(raise_vec, "", wpo_raised, "B")
    if not MEL.connect_material_property(wpo_raised, "", MP.MP_WORLD_POSITION_OFFSET):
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
        "    float front = 1.0 - strength;\n"
        "    float ringPos = t - front;\n"
        "    float ring = exp(-ringPos * ringPos * 40.0) * strength;\n"
        "    N.xy += radial * ring * 0.40 * atten;\n"
        "    foam += ring * 0.40;\n"
        "  }\n"
        "}\n"
        "// ADR 0031 P4B exact shore foam: peaks at the shoreline (ShoreNorm 0), fades over the\n"
        "// foam band, quality-tiered, class-gated, and composed with the land gate + route taper\n"
        "// (NOT the coverage shore fade, which is zero at the shoreline).\n"
        "float shoreFoam = saturate(1.0 - ShoreNorm / 0.6) * FoamClassGate;\n"
        "float pulse = 0.6 + 0.4 * sin(dot(FragXY, float2(0.01, 0.013)) + Clock * 2.0);\n"
        "pulse = lerp(pulse, 1.0, saturate(Reduced));\n"
        "float policy = (Quality < 0.5) ? 0.0 : ((Quality < 1.5) ? 1.0 : 2.0);\n"
        "shoreFoam *= (policy >= 1.5) ? pulse : ((policy >= 0.5) ? 1.0 : 0.0);\n"
        "float landGate = saturate(LandGate);\n"
        "float routeTaper = saturate(RouteTaper);\n"
        "foam = saturate(max(foam, shoreFoam) * landGate * routeTaper);\n"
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
    for input_name in ("Coverage", "AbsXY", "ShoreProx", "Clock", "Reduced", "Crest01",
                       "TypeWeight", "TypeWeightEnabled", "ClassGate"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        foam_norm_inputs.append(ci)
    foam_norm.set_editor_property("inputs", foam_norm_inputs)
    foam_norm.set_editor_property("include_file_paths", [precision_field.INCLUDE])
    # Issue #1119 incoming SWASH foam (round 6). Foam forms across the near-shore water in broken
    # fronts (`front`) that ride shoreward along the runtime shore-proximity plane
    # (WaterShoreDistance.G: 1 on the terrain waterline, 0 a cell and a half = 36 m out), tied to
    # the wave crests (Crest01) and broken into patches by the shared noise + bubble lace, so it
    # reads as wave foam coming in, not a static rim. `band`/`shore` fade it in from ~36 m out and
    # pile it up toward the waterline. The Coverage gate `core` lets the fronts into the near-opaque
    # OUTER fringe (WATER_FOAM_CORE_GATE, relaxed from the #1102 core cut -- verified night+motion
    # that it does not relattice) so they reach close to the waterline; the terrain foam owner
    # carries the last strip to the exact shoreline. Encoded as the ShoreNorm the fields node
    # expects (foam = 1 - ShoreNorm / 0.6).
    # Issue #1164: (a) the incoming swash scales with the per-texel type weight (a deep-sea beach
    # gets the full wash, standing fresh water a fraction); (b) open-sea WHITECAPS -- foam born on
    # the highest crests anywhere on the water, no shore proximity required, gated to the full-foam
    # classes (ClassGate ~1: Ocean and the terrain-derived sea) and the deep end of the type weight,
    # sparse through the crest threshold and the noise patches, laced like the swash.
    foam_norm.set_editor_property("code", f"""
float g = saturate(ShoreProx);
float core = smoothstep({WATER_FOAM_CORE_GATE}, 0.96, Coverage);
float T = Clock * lerp(1.0, 0.35, saturate(Reduced));
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
""" + WATER_FOAM_NOISE_HLSL + WATER_FOAM_BUBBLE_HLSL + f"""
float band = smoothstep(0.05, 0.30, g);
float shore = smoothstep(0.30, 0.95, g);
float S = (1.0 - g) + (Noise - 0.5) * 0.08;
float washW = frac(S * 3.5 + T * 0.16);
float front = smoothstep(0.0, 0.05, washW) * (1.0 - smoothstep(0.07, 0.38, washW));
float crest = lerp(0.6, 1.0, saturate(Crest01));
float patch = lerp(0.12, 1.0, smoothstep(0.34, 0.70, Noise));
float presence = core * band * front * crest * patch * (0.6 + 0.7 * shore) * lerp(0.4, 1.0, typeW);
float capGate = smoothstep(0.9, 1.0, saturate(ClassGate)) * smoothstep(0.55, 1.0, typeW);
float cap = capGate * core * smoothstep(0.84, 0.98, saturate(Crest01)) * smoothstep(0.45, 0.80, Noise);
float W = max({WATER_FOAM_DEDICATED_GAIN} * presence, {WATER_FOAM_WHITECAP_GAIN} * cap) * Lace;
return 0.6 * (1.0 - saturate(W));
""")
    MEL.connect_material_expressions(foam_cov, "", foam_norm, "Coverage")
    MEL.connect_material_expressions(absolute_xy, "", foam_norm, "AbsXY")
    MEL.connect_material_expressions(shore, "G", foam_norm, "ShoreProx")
    MEL.connect_material_expressions(clock, "", foam_norm, "Clock")
    MEL.connect_material_expressions(reduced_motion, "", foam_norm, "Reduced")
    MEL.connect_material_expressions(waves, "Crest01", foam_norm, "Crest01")
    MEL.connect_material_expressions(shore, "B", foam_norm, "TypeWeight")
    MEL.connect_material_expressions(type_weight_enabled, "", foam_norm, "TypeWeightEnabled")
    MEL.connect_material_expressions(foam_class_gate, "", foam_norm, "ClassGate")
    MEL.connect_material_expressions(foam_norm, "", fields, "ShoreNorm")
    MEL.connect_material_expressions(waves, "RouteTaper", fields, "RouteTaper")
    MEL.connect_material_expressions(valid_coverage, "", fields, "LandGate")
    MEL.connect_material_expressions(foam_class_gate, "", fields, "FoamClassGate")
    MEL.connect_material_expressions(quality, "", fields, "Quality")
    MEL.connect_material_expressions(clock, "", fields, "Clock")
    MEL.connect_material_expressions(reduced_motion, "", fields, "Reduced")
    for stamp_index, (pos, radius, dirk, kind) in enumerate(stamp_nodes):
        MEL.connect_material_expressions(pos, "", fields, f"P{stamp_index}")
        MEL.connect_material_expressions(radius, "", fields, f"R{stamp_index}")
        MEL.connect_material_expressions(dirk, "", fields, f"D{stamp_index}")
        MEL.connect_material_expressions(kind, "", fields, f"K{stamp_index}")
    # --- Issue #1581: the player's wading wake --------------------------------------------
    # Bow churn, trailing rings and churned foam, shaded into THIS surface's pixels (normal +
    # foam, never a vertex offset: the mesh is one vertex per 24 m cell) so the wake cannot sit
    # above or below the water it belongs to. The body, its motion and the crumbs of its path
    # arrive per MID; UAcWaterDomain binds them only on the regions near the player and leaves
    # the defaults (radius 0 = off) everywhere else. See AcWaterWake.ush.
    def _wake_vector(name, y):
        node = _expr(mat, unreal.MaterialExpressionVectorParameter, 460, y)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        return node
    wake_body = _wake_vector("WaterWakeBody", 1560)
    wake_motion = _wake_vector("WaterWakeMotion", 1600)
    wake_shape = _wake_vector("WaterWakeShape", 1640)
    wake_crumbs = [_wake_vector(f"WaterWakeCrumb{i}", 1680 + i * 40)
                   for i in range(WATER_WAKE_CRUMBS)]
    wake = _expr(mat, unreal.MaterialExpressionCustom, 640, 760)
    wake.set_editor_property("description", "Issue #1581 wading wake")
    wake.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    wake_foam_out = unreal.CustomOutput()
    wake_foam_out.set_editor_property("output_name", "Foam")
    wake_foam_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    wake.set_editor_property("additional_outputs", [wake_foam_out])
    wake_input_names = (["P", "Clock", "N", "FoamIn", "LandGate", "RouteTaper",
                         "Body", "Motion", "Shape"] +
                        [f"C{i}" for i in range(WATER_WAKE_CRUMBS)])
    wake_inputs = []
    for input_name in wake_input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        wake_inputs.append(ci)
    wake.set_editor_property("inputs", wake_inputs)
    wake.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcWaterWake.ush"])
    crumb_list = ", ".join(f"C{i}" for i in range(WATER_WAKE_CRUMBS))
    wake.set_editor_property("code",
        f"float4 Crumbs[{WATER_WAKE_CRUMBS}] = {{ {crumb_list} }};\n"
        "float2 Grad = float2(0.0, 0.0);\n"
        "float W = AcWaterWadingWake(P, Clock, Body, Motion, Shape, Crumbs, Grad);\n"
        "// Same gates as the shore foam: nothing on land or past a Classic route seam. Not the\n"
        "// shore wave fade, which is zero at the waterline -- exactly where people wade.\n"
        "float Gate = saturate(LandGate) * saturate(RouteTaper);\n"
        "Foam = saturate(FoamIn + W * Gate * (1.0 - FoamIn));\n"
        "return normalize(float3(N.xy - Grad * Gate, N.z));")
    wake_links = [
        (wp, "", "P"), (clock, "", "Clock"), (fields, "", "N"), (fields, "Foam", "FoamIn"),
        (valid_coverage, "", "LandGate"), (waves, "RouteTaper", "RouteTaper"),
        (wake_body, "RGBA", "Body"), (wake_motion, "RGBA", "Motion"), (wake_shape, "RGBA", "Shape"),
    ] + [(node, "RGBA", f"C{i}") for i, node in enumerate(wake_crumbs)]
    for source, output, input_name in wake_links:
        if not MEL.connect_material_expressions(source, output, wake, input_name):
            raise RuntimeError(f"failed to connect wading wake input {input_name}")
    # The combined normal is a TANGENT-SPACE perturbation: with no waves/stamps it is (0,0,1),
    # the identity that preserves the mesh's own interpolated normal for still classes.
    if not MEL.connect_material_property(wake, "", MP.MP_NORMAL):
        raise RuntimeError("failed to connect dedicated water interaction normal")
    # Foam whitens the base color and roughens the surface.
    foam_white = _expr(mat, unreal.MaterialExpressionConstant3Vector, 660, 150)
    foam_white.set_editor_property("constant", unreal.LinearColor(*WATER_FOAM_COLOR, 1.0))
    foam_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 820, 180)
    MEL.connect_material_expressions(depth_color, "", foam_color, "A")
    MEL.connect_material_expressions(foam_white, "", foam_color, "B")
    MEL.connect_material_expressions(wake, "Foam", foam_color, "Alpha")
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
