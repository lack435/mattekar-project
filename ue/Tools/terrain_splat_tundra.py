"""Accepted tundra ground stage of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): the slate bedrock layer with its dust and grade,
the rock / snow / ice identity masks, the snow body, frost seam and embedded stone."""
import unreal
from import_assets_materials import _expr


# The sampled slate supplies the facets. A sinusoid in absolute world XY
# repeats through every patch, even where the detail textures have mipmapped out.
TUNDRA_BEDROCK_GRADE = """
float Luma = dot(Color, float3(0.299, 0.587, 0.114));
float MacroFacet = (Macro.g - 0.5) * 0.080 + (Macro.b - 0.5) * 0.045;
float Value = saturate((Luma - 0.275) * 1.38 + 0.38 + MacroFacet);
float3 Chroma = (Color - Luma.xxx) * 1.28;
float3 MineralTint = float3(0.88, 0.96, 1.04);
return saturate((Value.xxx + Chroma) * MineralTint);
"""


def build_tundra_ground(mat, tundra_ground, wmask, base_idx, over_idx, over_w, ground, from_asset):
    """Add the tundra ground layer to mat over `ground` (the base/overlay blend). Returns (ground,
    bedrock_mask, bedrock_normal, bedrock_surface, tundra_visible_snow, tundra_snow_tint): the
    tundra-composited ground, the bedrock layer's mask/normal/surface for the weather response,
    and the visible snow and its tint for the buried-road pass."""
    MEL = unreal.MaterialEditingLibrary

    def tundra_sample(parameter, asset_path, sample_uv, y, sampler):
        node = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 360, y)
        node.set_editor_property("parameter_name", parameter)
        node.set_editor_property("texture", unreal.load_asset(asset_path))
        node.set_editor_property("sampler_type", sampler)
        node.set_editor_property("sampler_source", from_asset)
        MEL.connect_material_expressions(sample_uv, "", node, "UVs")
        return node

    detail_scale = _expr(mat, unreal.MaterialExpressionScalarParameter, 180, -520)
    detail_scale.set_editor_property("parameter_name", "TundraBedrockDetailUvScale")
    # Preserve the authored geological scale.  The former one-third presentation turned
    # broad source plates into an all-over pebble field before anti-tiling was applied.
    source_tile_scale_m = float(tundra_ground.get("tile_scale_m", 12.0))
    detail_scale.set_editor_property(
        "default_value", 1.0 / (source_tile_scale_m * 100.0))
    bedrock_uv = _expr(mat, unreal.MaterialExpressionMultiply, 280, -520)
    MEL.connect_material_expressions(wmask, "", bedrock_uv, "A")
    MEL.connect_material_expressions(detail_scale, "", bedrock_uv, "B")
    bedrock_base = tundra_sample("TundraBedrockBaseColor", tundra_ground["base_color"],
                                 bedrock_uv, -520, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bedrock_normal = tundra_sample("TundraBedrockNormal", tundra_ground["normal"],
                                   bedrock_uv, -430, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    bedrock_surface = tundra_sample("TundraBedrockSurface", tundra_ground["surface"],
                                    bedrock_uv, -340, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    macro_scale = _expr(mat, unreal.MaterialExpressionConstant, 180, -250)
    macro_scale.set_editor_property(
        "r", 1.0 / (float(tundra_ground.get("macro_scale_m", 72.0)) * 100.0))
    macro_uv = _expr(mat, unreal.MaterialExpressionMultiply, 280, -250)
    MEL.connect_material_expressions(wmask, "", macro_uv, "A")
    MEL.connect_material_expressions(macro_scale, "", macro_uv, "B")
    bedrock_macro = tundra_sample("TundraBedrockMacro", tundra_ground["macro_surface"],
                                  macro_uv, -250, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    alt_uv = _expr(mat, unreal.MaterialExpressionCustom, 360, -160)
    alt_uv.set_editor_property("description", "Non-integer tundra detail resample")
    alt_uv.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    alt_uv_input = unreal.CustomInput()
    alt_uv_input.set_editor_property("input_name", "DetailUV")
    alt_uv.set_editor_property("inputs", [alt_uv_input])
    alt_uv.set_editor_property("code", """
float2 P = DetailUV * 1.37;
return float2(0.6820 * P.x - 0.7314 * P.y,
              0.7314 * P.x + 0.6820 * P.y) + float2(0.317, 0.173);
""")
    MEL.connect_material_expressions(bedrock_uv, "", alt_uv, "DetailUV")
    bedrock_base_alt = tundra_sample(
        "TundraBedrockBaseColorAlt", tundra_ground["base_color"], alt_uv, -70,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bedrock_normal_alt = tundra_sample(
        "TundraBedrockNormalAlt", tundra_ground["normal"], alt_uv, 20,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    bedrock_normal_alt_rotated = _expr(mat, unreal.MaterialExpressionCustom, 500, 20)
    bedrock_normal_alt_rotated.set_editor_property(
        "description", "Rotate anti-tile normal into terrain tangent frame")
    bedrock_normal_alt_rotated.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    alt_normal_input = unreal.CustomInput()
    alt_normal_input.set_editor_property("input_name", "SampledNormal")
    bedrock_normal_alt_rotated.set_editor_property("inputs", [alt_normal_input])
    bedrock_normal_alt_rotated.set_editor_property("code", """
float2 XY = float2(0.6820 * SampledNormal.x + 0.7314 * SampledNormal.y,
                  -0.7314 * SampledNormal.x + 0.6820 * SampledNormal.y);
return normalize(float3(XY, SampledNormal.z));
""")
    MEL.connect_material_expressions(
        bedrock_normal_alt, "RGB", bedrock_normal_alt_rotated, "SampledNormal")
    bedrock_surface_alt = tundra_sample(
        "TundraBedrockSurfaceAlt", tundra_ground["surface"], alt_uv, 110,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    alt_uv_b = _expr(mat, unreal.MaterialExpressionCustom, 360, 200)
    alt_uv_b.set_editor_property("description", "Second rotated non-integer tundra resample")
    alt_uv_b.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    alt_uv_b_input = unreal.CustomInput()
    alt_uv_b_input.set_editor_property("input_name", "DetailUV")
    alt_uv_b.set_editor_property("inputs", [alt_uv_b_input])
    alt_uv_b.set_editor_property("code", """
float2 P = DetailUV * 0.73;
return float2(0.8746 * P.x + 0.4848 * P.y,
             -0.4848 * P.x + 0.8746 * P.y) + float2(0.619, 0.431);
""")
    MEL.connect_material_expressions(bedrock_uv, "", alt_uv_b, "DetailUV")
    bedrock_base_alt_b = tundra_sample(
        "TundraBedrockBaseColorAltB", tundra_ground["base_color"], alt_uv_b, 200,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bedrock_normal_alt_b = tundra_sample(
        "TundraBedrockNormalAltB", tundra_ground["normal"], alt_uv_b, 290,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    bedrock_surface_alt_b = tundra_sample(
        "TundraBedrockSurfaceAltB", tundra_ground["surface"], alt_uv_b, 380,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    bedrock_normal_alt_b_rotated = _expr(mat, unreal.MaterialExpressionCustom, 500, 290)
    bedrock_normal_alt_b_rotated.set_editor_property(
        "description", "Rotate second anti-tile normal into terrain tangent frame")
    bedrock_normal_alt_b_rotated.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    alt_b_normal_input = unreal.CustomInput()
    alt_b_normal_input.set_editor_property("input_name", "SampledNormal")
    bedrock_normal_alt_b_rotated.set_editor_property("inputs", [alt_b_normal_input])
    bedrock_normal_alt_b_rotated.set_editor_property("code", """
float2 XY = float2(0.8746 * SampledNormal.x - 0.4848 * SampledNormal.y,
                   0.4848 * SampledNormal.x + 0.8746 * SampledNormal.y);
return normalize(float3(XY, SampledNormal.z));
""")
    MEL.connect_material_expressions(
        bedrock_normal_alt_b, "RGB", bedrock_normal_alt_b_rotated, "SampledNormal")

    bedrock_base_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 560, -390)
    MEL.connect_material_expressions(bedrock_base, "RGB", bedrock_base_pair, "A")
    MEL.connect_material_expressions(bedrock_base_alt, "RGB", bedrock_base_pair, "B")
    MEL.connect_material_expressions(bedrock_macro, "R", bedrock_base_pair, "Alpha")
    bedrock_base_triple = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 680, -390)
    MEL.connect_material_expressions(bedrock_base_pair, "", bedrock_base_triple, "A")
    MEL.connect_material_expressions(bedrock_base_alt_b, "RGB", bedrock_base_triple, "B")
    MEL.connect_material_expressions(bedrock_macro, "B", bedrock_base_triple, "Alpha")

    bedrock_normal_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 560, -320)
    MEL.connect_material_expressions(bedrock_normal, "RGB", bedrock_normal_pair, "A")
    MEL.connect_material_expressions(bedrock_normal_alt_rotated, "", bedrock_normal_pair, "B")
    MEL.connect_material_expressions(bedrock_macro, "R", bedrock_normal_pair, "Alpha")
    bedrock_normal_triple = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 680, -320)
    MEL.connect_material_expressions(bedrock_normal_pair, "", bedrock_normal_triple, "A")
    MEL.connect_material_expressions(
        bedrock_normal_alt_b_rotated, "", bedrock_normal_triple, "B")
    MEL.connect_material_expressions(bedrock_macro, "B", bedrock_normal_triple, "Alpha")
    bedrock_normal_blended = _expr(mat, unreal.MaterialExpressionNormalize, 800, -320)
    MEL.connect_material_expressions(bedrock_normal_triple, "", bedrock_normal_blended, "")
    bedrock_normal_strength = _expr(mat, unreal.MaterialExpressionCustom, 920, -320)
    bedrock_normal_strength.set_editor_property(
        "description", "Strengthened tundra bedrock normal")
    bedrock_normal_strength.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bedrock_normal_input = unreal.CustomInput()
    bedrock_normal_input.set_editor_property("input_name", "Normal")
    bedrock_normal_strength.set_editor_property("inputs", [bedrock_normal_input])
    bedrock_normal_strength.set_editor_property(
        "code", "return normalize(float3(Normal.xy * 1.55, max(Normal.z, 0.05)));" )
    MEL.connect_material_expressions(
        bedrock_normal_blended, "", bedrock_normal_strength, "Normal")

    bedrock_surface_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 560, -180)
    MEL.connect_material_expressions(bedrock_surface, "RGB", bedrock_surface_pair, "A")
    MEL.connect_material_expressions(bedrock_surface_alt, "RGB", bedrock_surface_pair, "B")
    MEL.connect_material_expressions(bedrock_macro, "R", bedrock_surface_pair, "Alpha")
    bedrock_surface_triple = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 680, -180)
    MEL.connect_material_expressions(bedrock_surface_pair, "", bedrock_surface_triple, "A")
    MEL.connect_material_expressions(bedrock_surface_alt_b, "RGB", bedrock_surface_triple, "B")
    MEL.connect_material_expressions(bedrock_macro, "B", bedrock_surface_triple, "Alpha")
    bedrock_base = bedrock_base_triple
    bedrock_normal = bedrock_normal_strength
    bedrock_surface = bedrock_surface_triple
    macro_mul = _expr(mat, unreal.MaterialExpressionMultiply, 520, -250)
    macro_amount = _expr(mat, unreal.MaterialExpressionConstant, 440, -190)
    macro_amount.set_editor_property("r", 0.24)
    MEL.connect_material_expressions(bedrock_macro, "R", macro_mul, "A")
    MEL.connect_material_expressions(macro_amount, "", macro_mul, "B")
    macro_factor = _expr(mat, unreal.MaterialExpressionAdd, 620, -250)
    macro_floor = _expr(mat, unreal.MaterialExpressionConstant, 540, -190)
    macro_floor.set_editor_property("r", 0.74)
    MEL.connect_material_expressions(macro_mul, "", macro_factor, "A")
    MEL.connect_material_expressions(macro_floor, "", macro_factor, "B")
    bedrock_color = _expr(mat, unreal.MaterialExpressionMultiply, 720, -300)
    MEL.connect_material_expressions(bedrock_base, "", bedrock_color, "A")
    MEL.connect_material_expressions(macro_factor, "", bedrock_color, "B")

    # Middle-distance snow dusting: preserve the authored facets up close, then reuse the
    # weather snow's warped multi-drift language instead of exposing the macro map's grid.
    dust_noise_a = _expr(mat, unreal.MaterialExpressionNoise, 720, -360)
    dust_noise_a.set_editor_property("scale", 0.00020)
    dust_noise_a.set_editor_property("noise_function", unreal.NoiseFunction.NOISEFUNCTION_SIMPLEX_TEX)
    dust_noise_a.set_editor_property("quality", 2)
    dust_noise_a.set_editor_property("levels", 3)
    dust_noise_a.set_editor_property("turbulence", False)
    dust_noise_a.set_editor_property("output_min", 0.0)
    dust_noise_a.set_editor_property("output_max", 1.0)
    MEL.connect_material_expressions(wmask, "", dust_noise_a, "Position")
    dust_noise_b_pos = _expr(mat, unreal.MaterialExpressionCustom, 720, -300)
    dust_noise_b_pos.set_editor_property("description", "Rotated tundra dust warp coordinate")
    dust_noise_b_pos.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    dust_noise_b_input = unreal.CustomInput()
    dust_noise_b_input.set_editor_property("input_name", "AbsXY")
    dust_noise_b_pos.set_editor_property("inputs", [dust_noise_b_input])
    dust_noise_b_pos.set_editor_property(
        "code", "return float2(-AbsXY.y, AbsXY.x) + float2(17300.0, -9400.0);")
    MEL.connect_material_expressions(wmask, "", dust_noise_b_pos, "AbsXY")
    dust_noise_b = _expr(mat, unreal.MaterialExpressionNoise, 840, -320)
    dust_noise_b.set_editor_property("scale", 0.00037)
    dust_noise_b.set_editor_property("noise_function", unreal.NoiseFunction.NOISEFUNCTION_SIMPLEX_TEX)
    dust_noise_b.set_editor_property("quality", 2)
    dust_noise_b.set_editor_property("levels", 3)
    dust_noise_b.set_editor_property("turbulence", False)
    dust_noise_b.set_editor_property("output_min", 0.0)
    dust_noise_b.set_editor_property("output_max", 1.0)
    MEL.connect_material_expressions(dust_noise_b_pos, "", dust_noise_b, "Position")
    dust_noise_pair = _expr(mat, unreal.MaterialExpressionAppendVector, 960, -340)
    MEL.connect_material_expressions(dust_noise_a, "", dust_noise_pair, "A")
    MEL.connect_material_expressions(dust_noise_b, "", dust_noise_pair, "B")
    dust_noise_center = _expr(mat, unreal.MaterialExpressionConstant2Vector, 960, -280)
    dust_noise_center.set_editor_property("r", 0.5)
    dust_noise_center.set_editor_property("g", 0.5)
    dust_noise_signed = _expr(mat, unreal.MaterialExpressionSubtract, 1080, -340)
    MEL.connect_material_expressions(dust_noise_pair, "", dust_noise_signed, "A")
    MEL.connect_material_expressions(dust_noise_center, "", dust_noise_signed, "B")
    dust_warp_amount = _expr(mat, unreal.MaterialExpressionConstant, 1080, -280)
    dust_warp_amount.set_editor_property("r", 300.0)
    dust_warp = _expr(mat, unreal.MaterialExpressionMultiply, 1200, -340)
    MEL.connect_material_expressions(dust_noise_signed, "", dust_warp, "A")
    MEL.connect_material_expressions(dust_warp_amount, "", dust_warp, "B")
    dust_warped_xy = _expr(mat, unreal.MaterialExpressionAdd, 1320, -340)
    MEL.connect_material_expressions(wmask, "", dust_warped_xy, "A")
    MEL.connect_material_expressions(dust_warp, "", dust_warped_xy, "B")

    dust_macro = _expr(mat, unreal.MaterialExpressionCustom, 880, -220)
    dust_macro.set_editor_property("description", "Flowing world-anchored tundra dusting")
    dust_macro.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    dust_input = unreal.CustomInput()
    dust_input.set_editor_property("input_name", "AbsXY")
    dust_noise_input = unreal.CustomInput()
    dust_noise_input.set_editor_property("input_name", "BroadNoise")
    dust_secondary_input = unreal.CustomInput()
    dust_secondary_input.set_editor_property("input_name", "SecondaryNoise")
    dust_macro.set_editor_property(
        "inputs", [dust_input, dust_noise_input, dust_secondary_input])
    dust_macro.set_editor_property("code", """
float2 W = normalize(float2(0.83, 0.55));
float U = dot(AbsXY, W);
float Granule = 0.5 + 0.5 * sin(dot(AbsXY, float2(0.0051, -0.0043)) +
                                  sin(U * 0.0011) * 0.35);
float Threshold = 0.43 + (Granule - 0.5) * 0.08;
float BroadClump = smoothstep(Threshold, Threshold + 0.20, BroadNoise);
float InteriorBreakup = smoothstep(0.30, 0.70, SecondaryNoise);
return BroadClump * lerp(0.68, 1.0, InteriorBreakup);
""")
    MEL.connect_material_expressions(dust_warped_xy, "", dust_macro, "AbsXY")
    MEL.connect_material_expressions(dust_noise_a, "", dust_macro, "BroadNoise")
    MEL.connect_material_expressions(dust_noise_b, "", dust_macro, "SecondaryNoise")

    pixel_depth = _expr(mat, unreal.MaterialExpressionPixelDepth, 760, -80)
    dust_start = _expr(mat, unreal.MaterialExpressionConstant, 680, -20)
    dust_start.set_editor_property("r", 3000.0)
    dust_distance = _expr(mat, unreal.MaterialExpressionSubtract, 880, -80)
    MEL.connect_material_expressions(pixel_depth, "", dust_distance, "A")
    MEL.connect_material_expressions(dust_start, "", dust_distance, "B")
    dust_range = _expr(mat, unreal.MaterialExpressionConstant, 880, -10)
    dust_range.set_editor_property("r", 12000.0)
    dust_fade_raw = _expr(mat, unreal.MaterialExpressionDivide, 980, -80)
    MEL.connect_material_expressions(dust_distance, "", dust_fade_raw, "A")
    MEL.connect_material_expressions(dust_range, "", dust_fade_raw, "B")
    dust_fade = _expr(mat, unreal.MaterialExpressionClamp, 1080, -80)
    MEL.connect_material_expressions(dust_fade_raw, "", dust_fade, "")
    dust_close_strength = _expr(mat, unreal.MaterialExpressionConstant, 1000, -20)
    dust_close_strength.set_editor_property("r", 0.55)
    dust_full_strength = _expr(mat, unreal.MaterialExpressionConstant, 1080, -20)
    dust_full_strength.set_editor_property("r", 1.0)
    dust_visibility = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1180, -80)
    MEL.connect_material_expressions(dust_close_strength, "", dust_visibility, "A")
    MEL.connect_material_expressions(dust_full_strength, "", dust_visibility, "B")
    MEL.connect_material_expressions(dust_fade, "", dust_visibility, "Alpha")
    dust_mask_raw = _expr(mat, unreal.MaterialExpressionMultiply, 1100, -180)
    MEL.connect_material_expressions(dust_macro, "", dust_mask_raw, "A")
    MEL.connect_material_expressions(dust_visibility, "", dust_mask_raw, "B")
    dust_amount = _expr(mat, unreal.MaterialExpressionConstant, 1080, -120)
    dust_amount.set_editor_property("r", 0.10)
    dust_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1200, -180)
    MEL.connect_material_expressions(dust_mask_raw, "", dust_mask, "A")
    MEL.connect_material_expressions(dust_amount, "", dust_mask, "B")
    dust_color = _expr(mat, unreal.MaterialExpressionConstant3Vector, 1120, -260)
    dust_color.set_editor_property("constant", unreal.LinearColor(0.82, 0.81, 0.76, 1.0))
    bedrock_dusted = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1320, -250)
    MEL.connect_material_expressions(bedrock_color, "", bedrock_dusted, "A")
    MEL.connect_material_expressions(dust_color, "", bedrock_dusted, "B")
    MEL.connect_material_expressions(dust_mask, "", bedrock_dusted, "Alpha")
    bedrock_grade = _expr(mat, unreal.MaterialExpressionCustom, 1440, -250)
    bedrock_grade.set_editor_property("description", "Cool detailed tundra bedrock grade")
    bedrock_grade.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bedrock_grade_inputs = []
    for input_name in ("Color", "Macro"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        bedrock_grade_inputs.append(custom_input)
    bedrock_grade.set_editor_property("inputs", bedrock_grade_inputs)
    bedrock_grade.set_editor_property("code", TUNDRA_BEDROCK_GRADE)
    MEL.connect_material_expressions(bedrock_dusted, "", bedrock_grade, "Color")
    MEL.connect_material_expressions(bedrock_macro, "RGB", bedrock_grade, "Macro")
    bedrock_color = bedrock_grade

    def rock_family_mask(index_expr, y):
        result = _expr(mat, unreal.MaterialExpressionCustom, 620, y)
        result.set_editor_property("description", "Bounded tundra rock and ice-shelf identity")
        result.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        index_input = unreal.CustomInput()
        index_input.set_editor_property("input_name", "TerrainIndex")
        shelf_input = unreal.CustomInput()
        shelf_input.set_editor_property("input_name", "IceShelf")
        result.set_editor_property("inputs", [index_input, shelf_input])
        result.set_editor_property(
            "code",
            "float I = round(TerrainIndex);\n"
            "if (I == 0.0 || I == 13.0 || I == 14.0) return 1.0;\n"
            "return I == 2.0 ? smoothstep(0.46, 0.84, IceShelf) * 0.72 : 0.0;")
        MEL.connect_material_expressions(index_expr, "", result, "TerrainIndex")
        MEL.connect_material_expressions(bedrock_macro, "G", result, "IceShelf")
        return result

    base_rock = rock_family_mask(base_idx, -80)
    over_rock = rock_family_mask(over_idx, 20)
    ground_rock = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 820, -40)
    MEL.connect_material_expressions(base_rock, "", ground_rock, "A")
    MEL.connect_material_expressions(over_rock, "", ground_rock, "B")
    MEL.connect_material_expressions(over_w, "", ground_rock, "Alpha")

    def snow_identity_mask(index_expr, y):
        result = _expr(mat, unreal.MaterialExpressionCustom, 620, y)
        result.set_editor_property("description", "Bounded tundra snow identity")
        result.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        index_input = unreal.CustomInput()
        index_input.set_editor_property("input_name", "TerrainIndex")
        result.set_editor_property("inputs", [index_input])
        result.set_editor_property(
            "code", "return round(TerrainIndex) == 15.0 ? 1.0 : 0.0;")
        MEL.connect_material_expressions(index_expr, "", result, "TerrainIndex")
        return result

    base_snow = snow_identity_mask(base_idx, 80)
    over_snow = snow_identity_mask(over_idx, 160)
    ground_snow = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 820, 120)
    MEL.connect_material_expressions(base_snow, "", ground_snow, "A")
    MEL.connect_material_expressions(over_snow, "", ground_snow, "B")
    MEL.connect_material_expressions(over_w, "", ground_snow, "Alpha")

    def ice_identity_mask(index_expr, y):
        result = _expr(mat, unreal.MaterialExpressionCustom, 620, y)
        result.set_editor_property("description", "Bounded tundra ice identity")
        result.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        index_input = unreal.CustomInput()
        index_input.set_editor_property("input_name", "TerrainIndex")
        result.set_editor_property("inputs", [index_input])
        result.set_editor_property(
            "code", "return round(TerrainIndex) == 2.0 ? 1.0 : 0.0;")
        MEL.connect_material_expressions(index_expr, "", result, "TerrainIndex")
        return result

    base_ice = ice_identity_mask(base_idx, 240)
    over_ice = ice_identity_mask(over_idx, 320)
    ground_ice = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 820, 280)
    MEL.connect_material_expressions(base_ice, "", ground_ice, "A")
    MEL.connect_material_expressions(over_ice, "", ground_ice, "B")
    MEL.connect_material_expressions(over_w, "", ground_ice, "Alpha")
    cold_cover = _expr(mat, unreal.MaterialExpressionMax, 920, 220)
    MEL.connect_material_expressions(ground_snow, "", cold_cover, "A")
    MEL.connect_material_expressions(ground_ice, "", cold_cover, "B")
    mask_center = _expr(mat, unreal.MaterialExpressionVectorParameter, 820, 80)
    mask_center.set_editor_property("parameter_name", "TundraBedrockMaskCenterCm")
    mask_center.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    mask_center_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 900, 80)
    mask_center_xy.set_editor_property("r", True); mask_center_xy.set_editor_property("g", True)
    mask_center_xy.set_editor_property("b", False); mask_center_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(mask_center, "", mask_center_xy, "")
    mask_radii = _expr(mat, unreal.MaterialExpressionVectorParameter, 820, 160)
    mask_radii.set_editor_property("parameter_name", "TundraBedrockMaskRadiiCm")
    mask_radii.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 0.0, 0.0))
    mask_radii_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 900, 160)
    mask_radii_xy.set_editor_property("r", True); mask_radii_xy.set_editor_property("g", True)
    mask_radii_xy.set_editor_property("b", False); mask_radii_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(mask_radii, "", mask_radii_xy, "")
    mask_feather = _expr(mat, unreal.MaterialExpressionScalarParameter, 820, 240)
    mask_feather.set_editor_property("parameter_name", "TundraBedrockMaskFeather")
    mask_feather.set_editor_property("default_value", 0.0)
    eligibility = _expr(mat, unreal.MaterialExpressionCustom, 980, 100)
    eligibility.set_editor_property("description", "Rebase-stable tundra eligibility ellipse")
    eligibility.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    eligibility_inputs = []
    for input_name in ("AbsXY", "CenterCm", "RadiiCm", "Feather"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        eligibility_inputs.append(custom_input)
    eligibility.set_editor_property("inputs", eligibility_inputs)
    eligibility.set_editor_property("code", """
float2 SafeRadii = max(abs(RadiiCm), float2(1.0, 1.0));
float Distance = length((AbsXY - CenterCm) / SafeRadii);
float Edge = max(saturate(Feather), 0.0001);
return 1.0 - smoothstep(1.0 - Edge, 1.0, Distance);
""")
    MEL.connect_material_expressions(wmask, "", eligibility, "AbsXY")
    MEL.connect_material_expressions(mask_center_xy, "", eligibility, "CenterCm")
    MEL.connect_material_expressions(mask_radii_xy, "", eligibility, "RadiiCm")
    MEL.connect_material_expressions(mask_feather, "", eligibility, "Feather")
    eligible_rock = _expr(mat, unreal.MaterialExpressionMultiply, 1080, -20)
    MEL.connect_material_expressions(ground_rock, "", eligible_rock, "A")
    MEL.connect_material_expressions(eligibility, "", eligible_rock, "B")
    bedrock_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 1080, 60)
    bedrock_strength.set_editor_property("parameter_name", "TundraBedrockStrength")
    bedrock_strength.set_editor_property("default_value", 0.0)
    bedrock_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1180, -20)
    MEL.connect_material_expressions(eligible_rock, "", bedrock_mask, "A")
    MEL.connect_material_expressions(bedrock_strength, "", bedrock_mask, "B")
    # Snow and Ice are both cold-cover identities in this corner. Wind-facing slopes and
    # low-frequency troughs reveal the same authored bedrock through either one, producing
    # directional sheets rather than uniformly pale fields. The Snow-only value lift below
    # remains separate. The mask is absolute-world anchored and bounded by the snow corner.
    eligible_snow = _expr(mat, unreal.MaterialExpressionMultiply, 1180, 60)
    MEL.connect_material_expressions(cold_cover, "", eligible_snow, "A")
    MEL.connect_material_expressions(eligibility, "", eligible_snow, "B")
    scour_vertex_normal = _expr(mat, unreal.MaterialExpressionVertexNormalWS, 1180, 120)
    scour_normal_z = _expr(mat, unreal.MaterialExpressionComponentMask, 1280, 120)
    scour_normal_z.set_editor_property("r", False); scour_normal_z.set_editor_property("g", False)
    scour_normal_z.set_editor_property("b", True); scour_normal_z.set_editor_property("a", False)
    MEL.connect_material_expressions(scour_vertex_normal, "", scour_normal_z, "")
    snow_scour = _expr(mat, unreal.MaterialExpressionCustom, 1280, 20)
    snow_scour.set_editor_property("description", "Tundra wind-scoured snow exposure")
    snow_scour.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    snow_scour_inputs = []
    for input_name in (
            "AbsXY", "CenterCm", "RadiiCm", "BroadNoise", "SecondaryNoise",
            "NormalZ", "ShelfMask"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_scour_inputs.append(custom_input)
    snow_scour.set_editor_property("inputs", snow_scour_inputs)
    snow_scour.set_editor_property("code", """
float2 W = normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsXY, W);
float V = dot(AbsXY, C);
float2 Local = (AbsXY - CenterCm) / max(abs(RadiiCm), float2(1.0, 1.0));
// Narrow cross-wind bands, slowly warped along their length.  A second band and
// two noise gates keep them from reading as parallel procedural stripes.
float AlongWarp = sin(U * 0.00017 + SecondaryNoise * 2.1);
float RibbonA = 0.5 + 0.5 * sin(V * 0.00112 + AlongWarp * 1.35);
float RibbonB = 0.5 + 0.5 * sin(V * 0.00191 - U * 0.00009 + BroadNoise * 1.7);
float RibbonField = saturate(RibbonA * 0.72 + RibbonB * 0.28);
// Reintroduce the slate gesture above the explicit snow-owned control base.  Mixing
// low-frequency fields into the edge keeps this screen-resolution-independent band
// from inheriting the old control-grid scallops.
float EdgeNoise = BroadNoise * 0.62 + SecondaryNoise * 0.38;
float EdgeField = saturate(RibbonField * 0.74 + EdgeNoise * 0.26);
float EdgeDrift = (EdgeNoise - 0.5) * 0.12 +
                  sin(U * 0.00021 + BroadNoise * 1.9) * 0.025;
float WindBand = smoothstep(0.33 + EdgeDrift, 0.75 + EdgeDrift, EdgeField);
float AlongSegment = 0.5 + 0.5 * sin(U * 0.00143 + SecondaryNoise * 2.4);
float BrokenLength = smoothstep(0.22, 0.58, BroadNoise * 0.66 + AlongSegment * 0.34);
float BridgeWave = 0.5 + 0.5 * sin(U * 0.00178 - V * 0.00021 + BroadNoise * 1.6);
float SnowBridge = smoothstep(0.86, 0.97, BridgeWave) *
                   smoothstep(0.34, 0.76, SecondaryNoise);
float Feather = lerp(0.58, 1.0, smoothstep(0.24, 0.78, SecondaryNoise));
float Trunk = WindBand * BrokenLength * Feather * (1.0 - SnowBridge * 0.92);
float BranchCoordA = V + U * 0.31;
float BranchCoordB = V - U * 0.24;
float BranchA = smoothstep(0.78, 0.94,
    0.5 + 0.5 * sin(BranchCoordA * 0.00235 + BroadNoise * 2.0));
float BranchB = smoothstep(0.82, 0.96,
    0.5 + 0.5 * sin(BranchCoordB * 0.00278 - SecondaryNoise * 1.8));
float BranchGate = smoothstep(0.48, 0.78, SecondaryNoise) *
                   smoothstep(0.24, 0.68, BroadNoise) * (1.0 - SnowBridge);
float WindScour = saturate(Trunk + (BranchA + BranchB) * BranchGate * 0.24);
float AuthoredShelf = smoothstep(0.60, 0.86, saturate(ShelfMask));
float ShelfBreakup = smoothstep(0.28, 0.72,
    RibbonField * 0.42 + BroadNoise * 0.34 + SecondaryNoise * 0.24);
float ShelfExposure = AuthoredShelf * lerp(0.18, 0.92, ShelfBreakup) *
    (1.0 - SnowBridge * 0.55);
// A quieter high-resolution foreground shelf restores the long geological read without
// using the old fixed-width control-space stroke.
float ForegroundDrift = (BroadNoise - 0.5) * 0.075 +
    (SecondaryNoise - 0.5) * 0.035 +
    sin(Local.x * 3.7 + BroadNoise * 2.0) * 0.018;
float ForegroundCenter = Local.y + Local.x * 0.42 + 0.03 + ForegroundDrift;
float ForegroundWidth = lerp(0.070, 0.140,
    smoothstep(0.18, 0.82, BroadNoise * 0.58 + SecondaryNoise * 0.42));
float ForegroundShelf = (1.0 - smoothstep(
    ForegroundWidth * 0.42, ForegroundWidth, abs(ForegroundCenter))) *
    smoothstep(-0.15, 0.05, Local.x) * (1.0 - smoothstep(0.65, 0.85, Local.x));
ForegroundShelf *= lerp(0.48, 1.0, BroadNoise * 0.65 + SecondaryNoise * 0.35) *
    (1.0 - SnowBridge * 0.35);
float ShallowPocket = (1.0 - smoothstep(0.26, 0.58, BroadNoise)) *
                      smoothstep(0.20, 0.64, SecondaryNoise);
float SlopeScour = 1.0 - smoothstep(0.54, 0.88, saturate(NormalZ));
float RawExposure = saturate(WindScour * 0.82 + ShelfExposure * 0.72 +
    ForegroundShelf * 0.88 + ShallowPocket * 0.26 + SlopeScour * 0.22);
// Preserve a readable slate core while retaining a wider snow accumulation fringe.
return smoothstep(0.10, 0.66, RawExposure);
""")
    MEL.connect_material_expressions(wmask, "", snow_scour, "AbsXY")
    MEL.connect_material_expressions(mask_center_xy, "", snow_scour, "CenterCm")
    MEL.connect_material_expressions(mask_radii_xy, "", snow_scour, "RadiiCm")
    MEL.connect_material_expressions(dust_noise_a, "", snow_scour, "BroadNoise")
    MEL.connect_material_expressions(dust_noise_b, "", snow_scour, "SecondaryNoise")
    MEL.connect_material_expressions(scour_normal_z, "", snow_scour, "NormalZ")
    MEL.connect_material_expressions(bedrock_macro, "G", snow_scour, "ShelfMask")
    eligible_scour = _expr(mat, unreal.MaterialExpressionMultiply, 1400, 20)
    # The authored composition belongs to the bounded tundra corner, not to one legacy
    # control-map identity.  Some visually snowy foreground cells arrive as other Classic
    # ground identities, which previously zeroed the shelf mask at the exact camera target.
    MEL.connect_material_expressions(eligibility, "", eligible_scour, "A")
    MEL.connect_material_expressions(snow_scour, "", eligible_scour, "B")
    scour_amount = _expr(mat, unreal.MaterialExpressionConstant, 1400, 80)
    scour_amount.set_editor_property("r", 0.96)
    scour_scaled = _expr(mat, unreal.MaterialExpressionMultiply, 1500, 20)
    MEL.connect_material_expressions(eligible_scour, "", scour_scaled, "A")
    MEL.connect_material_expressions(scour_amount, "", scour_scaled, "B")
    snow_scour_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1600, 20)
    MEL.connect_material_expressions(scour_scaled, "", snow_scour_mask, "A")
    MEL.connect_material_expressions(bedrock_strength, "", snow_scour_mask, "B")
    combined_bedrock_mask = _expr(mat, unreal.MaterialExpressionMax, 1700, -20)
    MEL.connect_material_expressions(bedrock_mask, "", combined_bedrock_mask, "A")
    MEL.connect_material_expressions(snow_scour_mask, "", combined_bedrock_mask, "B")
    bedrock_mask = combined_bedrock_mask

    # Replace the Classic Snow/Ice body before exposing authored geology. Previously the
    # fractional bedrock mask was composed first and the clean-snow tint used its inverse,
    # leaving Classic Ice visible at mask * (1-mask) across most of the foreground. That
    # residual term is the large cracked/striated pattern seen from the comparison camera.
    snow_tint = _expr(mat, unreal.MaterialExpressionCustom, 1280, 120)
    snow_tint.set_editor_property("description", "Fine neutral tundra snow body")
    snow_tint.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    snow_tint_inputs = []
    for input_name in ("AbsXY", "BroadNoise", "SecondaryNoise"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_tint_inputs.append(custom_input)
    snow_tint.set_editor_property("inputs", snow_tint_inputs)
    snow_tint.set_editor_property("code", """
float Broad = saturate(BroadNoise * 0.64 + SecondaryNoise * 0.36);
float Fine = 0.5 + 0.5 * sin(dot(AbsXY, float2(0.0107, -0.0089)) +
                              sin(AbsXY.x * 0.0021) * 0.42);
float Warmth = smoothstep(0.30, 0.76, SecondaryNoise * 0.72 + BroadNoise * 0.28);
float3 CoolSnow = float3(0.76, 0.80, 0.84);
float3 NeutralSnow = float3(0.85, 0.84, 0.80);
float3 Snow = lerp(CoolSnow, NeutralSnow, Warmth * 0.34);
return Snow * lerp(0.91, 1.045, Broad) * lerp(0.985, 1.015, Fine);
""")
    MEL.connect_material_expressions(wmask, "", snow_tint, "AbsXY")
    MEL.connect_material_expressions(dust_noise_a, "", snow_tint, "BroadNoise")
    MEL.connect_material_expressions(dust_noise_b, "", snow_tint, "SecondaryNoise")
    clean_snow_body = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 920, -150)
    MEL.connect_material_expressions(ground, "", clean_snow_body, "A")
    MEL.connect_material_expressions(snow_tint, "", clean_snow_body, "B")
    MEL.connect_material_expressions(eligible_snow, "", clean_snow_body, "Alpha")
    ground_with_bedrock = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1080, -150)
    MEL.connect_material_expressions(clean_snow_body, "", ground_with_bedrock, "A")
    MEL.connect_material_expressions(bedrock_color, "", ground_with_bedrock, "B")
    MEL.connect_material_expressions(bedrock_mask, "", ground_with_bedrock, "Alpha")
    ground_with_snow_lift = ground_with_bedrock
    no_bedrock = _expr(mat, unreal.MaterialExpressionOneMinus, 1180, 160)
    MEL.connect_material_expressions(bedrock_mask, "", no_bedrock, "")
    visible_snow = _expr(mat, unreal.MaterialExpressionMultiply, 1280, 80)
    MEL.connect_material_expressions(eligible_snow, "", visible_snow, "A")
    MEL.connect_material_expressions(no_bedrock, "", visible_snow, "B")
    tundra_visible_snow = visible_snow
    tundra_snow_tint = snow_tint

    seam_band = _expr(mat, unreal.MaterialExpressionCustom, 1240, 100)
    seam_band.set_editor_property("description", "Tundra snow-rock transition band")
    seam_band.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    seam_input = unreal.CustomInput()
    seam_input.set_editor_property("input_name", "EligibleRock")
    seam_noise_input = unreal.CustomInput()
    seam_noise_input.set_editor_property("input_name", "SecondaryNoise")
    seam_position_input = unreal.CustomInput()
    seam_position_input.set_editor_property("input_name", "AbsXY")
    seam_broad_input = unreal.CustomInput()
    seam_broad_input.set_editor_property("input_name", "BroadNoise")
    seam_band.set_editor_property(
        "inputs", [seam_input, seam_noise_input, seam_position_input, seam_broad_input])
    seam_band.set_editor_property("code", """
float2 W = normalize(float2(0.83, 0.55));
float Across = dot(AbsXY, float2(-W.y, W.x));
float Fingers = 0.5 + 0.5 * sin(Across * 0.0042 + BroadNoise * 2.5);
float Clumps = smoothstep(0.28, 0.76, BroadNoise * 0.58 + SecondaryNoise * 0.42);
float Offset = (SecondaryNoise - 0.5) * 0.16 + (Fingers - 0.5) * 0.09;
float Enter = smoothstep(0.02 + Offset, 0.30 + Offset, EligibleRock);
float Leave = 1.0 - smoothstep(0.45 + Offset, 0.92 + Offset, EligibleRock);
float Feather = lerp(0.48, 1.0, Clumps) * lerp(0.72, 1.0, Fingers);
return saturate(Enter * Leave * Feather);
""")
    MEL.connect_material_expressions(bedrock_mask, "", seam_band, "EligibleRock")
    MEL.connect_material_expressions(dust_noise_b, "", seam_band, "SecondaryNoise")
    MEL.connect_material_expressions(wmask, "", seam_band, "AbsXY")
    MEL.connect_material_expressions(dust_noise_a, "", seam_band, "BroadNoise")

    frost_amount = _expr(mat, unreal.MaterialExpressionConstant, 1240, 180)
    frost_amount.set_editor_property("r", 0.14)
    tundra_frost_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1340, 140)
    MEL.connect_material_expressions(seam_band, "", tundra_frost_mask, "A")
    MEL.connect_material_expressions(frost_amount, "", tundra_frost_mask, "B")
    ground_frosted = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1440, -150)
    MEL.connect_material_expressions(ground_with_snow_lift, "", ground_frosted, "A")
    MEL.connect_material_expressions(dust_color, "", ground_frosted, "B")
    MEL.connect_material_expressions(tundra_frost_mask, "", ground_frosted, "Alpha")

    stone_threshold_min = _expr(mat, unreal.MaterialExpressionConstant, 1240, 240)
    stone_threshold_min.set_editor_property("r", 0.63)
    stone_threshold_max = _expr(mat, unreal.MaterialExpressionConstant, 1240, 280)
    stone_threshold_max.set_editor_property("r", 0.82)
    stone_pockets = _expr(mat, unreal.MaterialExpressionSmoothStep, 1340, 240)
    MEL.connect_material_expressions(stone_threshold_min, "", stone_pockets, "Min")
    MEL.connect_material_expressions(stone_threshold_max, "", stone_pockets, "Max")
    MEL.connect_material_expressions(dust_noise_b, "", stone_pockets, "Value")
    stone_seam = _expr(mat, unreal.MaterialExpressionMultiply, 1440, 230)
    MEL.connect_material_expressions(seam_band, "", stone_seam, "A")
    MEL.connect_material_expressions(stone_pockets, "", stone_seam, "B")
    stone_amount = _expr(mat, unreal.MaterialExpressionConstant, 1440, 290)
    stone_amount.set_editor_property("r", 0.24)
    stone_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1540, 230)
    MEL.connect_material_expressions(stone_seam, "", stone_mask, "A")
    MEL.connect_material_expressions(stone_amount, "", stone_mask, "B")
    stone_darkening = _expr(mat, unreal.MaterialExpressionConstant, 1440, 340)
    stone_darkening.set_editor_property("r", 0.72)
    embedded_stone_color = _expr(mat, unreal.MaterialExpressionMultiply, 1540, 320)
    MEL.connect_material_expressions(bedrock_color, "", embedded_stone_color, "A")
    MEL.connect_material_expressions(stone_darkening, "", embedded_stone_color, "B")
    ground_with_transition = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1640, -150)
    MEL.connect_material_expressions(ground_frosted, "", ground_with_transition, "A")
    MEL.connect_material_expressions(embedded_stone_color, "", ground_with_transition, "B")
    MEL.connect_material_expressions(stone_mask, "", ground_with_transition, "Alpha")
    ground = ground_with_transition
    return (ground, bedrock_mask, bedrock_normal, bedrock_surface, tundra_visible_snow,
            tundra_snow_tint)
