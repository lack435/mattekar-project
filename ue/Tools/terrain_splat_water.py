"""Classic-water stage of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): the authored water terrain-type masks, the flat
classic-water palette, and the ADR 0031 visible-owner cut against the dedicated water surface."""
import unreal
from import_assets_materials import (
    WATER_MF_DEEP_COLOR_FACTOR,
    WATER_SHORE_COVERAGE_HLSL,
    WATER_SHORE_FADE_TEXELS,
    _coverage_default_texture,
    _expr,
)

WATER_SHORE_CORE_CUT = 0.97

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

# Flat albedo the classic path shows on every water type (0x10..0x14 and 0x16) instead of the
# retail tile (issue #1118 follow-up). This IS the dedicated surface's Restored deep-water albedo
# (build_water_surface_material), so on a deep-interior pixel classic water and the remaster
# surface land on the same lit colour. Restored on purpose: terrain MIDs carry no rendition
# binding (the dedicated surface gets WaterEffectiveRendition from AcWaterDomainStaging), and the
# Remastered albedo differs by under 0.01 per channel; a rendition-aware sea is #1118's dedicated
# surface, not this interim.
WATER_CLASSIC_PALETTE = (0.008, 0.035, 0.050)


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


def build_classic_water(mat, tools, wmask, base_idx, over_idx, over_w, road_w, final):
    """Add the classic-water response and the ownership cut to mat. Returns (final, final_weather,
    water_mask, dedicated_fraction): the palette-blended color for the bypass paths, the color
    pre-divided for MF_AcSurfaceWeather, the water mask, and the shoreline coverage."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty

    # ADR 0016 P2: the authored water terrain types are water inside this same splat material.
    # Resolve their final contribution from the exact point-sampled base/overlay indices and the same
    # blend weights used by color, then remove the road layer. This keeps ripple response aligned at
    # type boundaries and avoids inventing a separate water mesh/material path.
    # Issue #1118 interim: the mask covers the whole authored water range 0x10..0x14 (running,
    # standing fresh, shallow sea, shallow still sea, deep sea), not just 0x10 WaterRunning. The
    # other types are >99% of authored water and drew as a plain splat layer with no water response
    # at all; with one contiguous range, a 0x10 channel inside 0x12 shallows no longer raises a false
    # shoreline band at the type boundary. Per-type treatment (depth tint, recipe, the dedicated
    # surface) landed with #1164, which also settled the two odd types: 0x16 FauxWaterRunning is
    # water (waterfall pools) and is OR'd into the mask below; 0x17 SeaSlime is rock and stays out.
    base_water = water_type_mask(mat, base_idx, 940)
    over_water = water_type_mask(mat, over_idx, 1040)
    ground_water = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 920, 980)
    MEL.connect_material_expressions(base_water, "", ground_water, "A")
    MEL.connect_material_expressions(over_water, "", ground_water, "B")
    MEL.connect_material_expressions(over_w, "", ground_water, "Alpha")
    no_road = _expr(mat, unreal.MaterialExpressionOneMinus, 920, 1100)
    MEL.connect_material_expressions(road_w, "", no_road, "")
    water_raw = _expr(mat, unreal.MaterialExpressionMultiply, 1040, 1040)
    MEL.connect_material_expressions(ground_water, "", water_raw, "A")
    MEL.connect_material_expressions(no_road, "", water_raw, "B")
    # Contrast-modulated terrain blending can leave a visibly dominant water layer numerically
    # below one. Promote any meaningful authored contribution to a stable water response while
    # preserving a short transition at the shoreline.
    water_gain = _expr(mat, unreal.MaterialExpressionMultiply, 1120, 1040)
    MEL.connect_material_expressions(water_raw, "", water_gain, "A")
    water_four = _expr(mat, unreal.MaterialExpressionConstant, 1120, 1100)
    water_four.set_editor_property("r", 4.0)
    MEL.connect_material_expressions(water_four, "", water_gain, "B")
    water_mask = _expr(mat, unreal.MaterialExpressionClamp, 1200, 1040)
    MEL.connect_material_expressions(water_gain, "", water_mask, "")

    # Issue #1118 follow-up: the classic path samples the retail terrain tile for every type, so
    # every water type showed the retail water texture under the wet response -- the sea and
    # standing-water types (0x11..0x14, no dedicated surface yet) as their whole look, and 0x10 in
    # the shoreline fringe under the thinning dedicated surface and wherever a wave trough dips
    # below the 3 cm raise and the uncut terrain shows through. The retail texture is not wanted
    # anywhere, so on the whole water mask BaseColor blends to a flat palette
    # (WATER_CLASSIC_PALETTE = the dedicated surface's deep-water albedo): a deep-interior classic
    # pixel reads as the same water as the remaster surface, minus waves, and a trough poke-through
    # is a flat patch of the same colour rather than the tile. Two blends: the one the weather
    # function consumes is pre-divided by its deep-water colour factor so the wet path lands on the
    # palette; the SurfaceTierEnabled-off pin and the no-function branch bypass that factor and take
    # the palette as-is. The bank side of the #1102 fringe blend is untouched (the bank types keep
    # their tiles). WaterClassicPaletteStrength 0 restores the tile for A/B.
    classic_palette = _expr(mat, unreal.MaterialExpressionVectorParameter, 1200, 1260)
    classic_palette.set_editor_property("parameter_name", "WaterClassicPalette")
    classic_palette.set_editor_property("default_value", unreal.LinearColor(*WATER_CLASSIC_PALETTE, 1.0))
    classic_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 1200, 1340)
    classic_strength.set_editor_property("parameter_name", "WaterClassicPaletteStrength")
    classic_strength.set_editor_property("default_value", 1.0)
    classic_alpha = _expr(mat, unreal.MaterialExpressionMultiply, 1300, 1260)
    MEL.connect_material_expressions(water_mask, "", classic_alpha, "A")
    MEL.connect_material_expressions(classic_strength, "", classic_alpha, "B")
    classic_final = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1400, 1200)
    MEL.connect_material_expressions(final, "", classic_final, "A")
    MEL.connect_material_expressions(classic_palette, "RGB", classic_final, "B")
    MEL.connect_material_expressions(classic_alpha, "", classic_final, "Alpha")
    classic_mf_compensation = _expr(mat, unreal.MaterialExpressionConstant, 1300, 1340)
    classic_mf_compensation.set_editor_property("r", 1.0 / WATER_MF_DEEP_COLOR_FACTOR)
    classic_palette_mf = _expr(mat, unreal.MaterialExpressionMultiply, 1400, 1300)
    MEL.connect_material_expressions(classic_palette, "RGB", classic_palette_mf, "A")
    MEL.connect_material_expressions(classic_mf_compensation, "", classic_palette_mf, "B")
    classic_final_mf = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1500, 1200)
    MEL.connect_material_expressions(final, "", classic_final_mf, "A")
    MEL.connect_material_expressions(classic_palette_mf, "", classic_final_mf, "B")
    MEL.connect_material_expressions(classic_alpha, "", classic_final_mf, "Alpha")
    final = classic_final                 # unscaled: SurfaceTierEnabled-off pin, no-function branch
    final_weather = classic_final_mf      # pre-divided: MF_AcSurfaceWeather BaseColor input

    # ADR 0031 P2 visible-owner cut. ACWM is sampled in the exact absolute-world mapping used by
    # the native reader. Owner=0 is the fail-safe default and leaves the historical opaque terrain
    # byte-for-byte visible. Owner=1 removes only the validated ACWM water fraction; the dedicated
    # surface uses the complementary dither from the same texture, so no frame can draw both owners.
    water_owner = _expr(mat, unreal.MaterialExpressionScalarParameter, 1280, 1180)
    water_owner.set_editor_property("parameter_name", "WaterDedicatedOwner")
    water_owner.set_editor_property("default_value", 0.0)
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
    # Issue #1102: the cut evaluates the SAME blurred validity-gated coverage as M_AcWaterSurface
    # (WATER_SHORE_COVERAGE_HLSL, same texture, same UV mapping, same fade width) and removes
    # terrain only where C > WATER_SHORE_CORE_CUT -- strictly inside the region where the raised
    # dedicated surface is fully opaque, so no discarded terrain can show through thinning water.
    # The fringe below that threshold stays and draws its own classic-water/bank splat blend,
    # which the dedicated surface's temporal fade reads over (retail's shallow band). No dither is
    # needed on this side any more: the water above hides the hard core threshold.
    water_cov_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 2040, 1240)
    water_cov_obj.set_editor_property("parameter_name", "WaterCoverageValidity")
    water_cov_obj.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    water_fade_texels = _expr(mat, unreal.MaterialExpressionScalarParameter, 2040, 1320)
    water_fade_texels.set_editor_property("parameter_name", "WaterShoreFadeTexels")
    water_fade_texels.set_editor_property("default_value", WATER_SHORE_FADE_TEXELS)
    dedicated_fraction = _expr(mat, unreal.MaterialExpressionCustom, 2340, 1240)
    dedicated_fraction.set_editor_property("description", "Shoreline blurred coverage (shared with the water surface)")
    dedicated_fraction.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    dedicated_fraction_inputs = []
    for input_name in ("CovTex", "UV", "FadeTexels", "Owner"):
        ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
        dedicated_fraction_inputs.append(ci)
    dedicated_fraction.set_editor_property("inputs", dedicated_fraction_inputs)
    dedicated_fraction.set_editor_property("code", WATER_SHORE_COVERAGE_HLSL)
    if not (MEL.connect_material_expressions(water_cov_obj, "", dedicated_fraction, "CovTex") and
            MEL.connect_material_expressions(water_uv_clamp, "", dedicated_fraction, "UV") and
            MEL.connect_material_expressions(water_fade_texels, "", dedicated_fraction, "FadeTexels") and
            MEL.connect_material_expressions(water_owner, "", dedicated_fraction, "Owner")):
        raise RuntimeError("failed to connect terrain shoreline coverage")
    #
    # The cut is additionally FLATNESS-gated (ADR 0041 s5, the 0x1CBB canyon holes): classic AC
    # water is terrain geometry lying flat AT the water plane, so only near-flat texels can ever
    # legitimately be classic water that the dedicated surface replaces. Where the offline
    # reconstruction overclaims water onto a steep bank, the ungated cut punched see-through
    # triangle holes in the hillside (visible once the cascade-bridge walls stopped hiding
    # them). The gate uses the GEOMETRIC face normal from screen derivatives, NOT
    # VertexNormalWS: heightmesh vertex normals on a one-cell-wide steep face are shared with
    # flat neighbors and average toward up, so the vertex-normal gate silently passed exactly
    # the faces it existed to protect. Per-triangle crispness is fine here -- this gate decides
    # mesh-level keep/cut, not a shaded response. A bank kept this way sits above/behind the
    # flat dedicated surface, so relaxing the complement on steep texels cannot recreate the
    # coplanar classic-over-dedicated overlap the cut exists to prevent. Proper fix stays
    # offline (do not claim bank texels); this keeps terrain safe.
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
    return final, final_weather, water_mask, dedicated_fraction
