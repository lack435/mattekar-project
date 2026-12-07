"""Shared world-space volcanic surface sampling for terrain and shallow relief."""

import unreal


def _expr(mat, kind, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, kind, x, y)


def _corner_obsidian(mat, projection, color, normal, surface):
    """Keep fractured faces readable on both terrain and shallow shelves."""
    mel = unreal.MaterialEditingLibrary
    sources = {"ProjectedXY": projection, "Color": color,
               "Normal": normal, "Surface": surface}
    outputs = []
    for name, response in (
        ("Corner obsidian readable body",
         """float Luma=dot(Color,float3(0.2126,0.7152,0.0722));
return lerp(Color,lerp(Luma.xxx,Color,0.65)*2.0,Corner);"""),
        ("Corner obsidian fracture normal",
         "return normalize(float3(Normal.xy*lerp(1.0,0.70,Corner),Normal.z));"),
        ("Corner obsidian broader highlights",
         """
struct CornerPolishNoise
{
    float Value(float2 P)
    {
        float2 I=floor(P), F=frac(P); F=F*F*(3.0-2.0*F);
        float4 H=frac(sin(float4(
            dot(I,float2(127.1,311.7)),dot(I+float2(1,0),float2(127.1,311.7)),
            dot(I+float2(0,1),float2(127.1,311.7)),
            dot(I+float2(1,1),float2(127.1,311.7))))*43758.5453);
        return lerp(lerp(H.x,H.y,F.x),lerp(H.z,H.w,F.x),F.y);
    }
};
CornerPolishNoise Noise;
float Polish=Noise.Value(ProjectedXY/730.0+float2(5.7,-9.3))*0.65
    + Noise.Value(ProjectedXY/280.0+float2(-2.1,17.6))*0.35;
// Let selected authored faces recover their glass response while keeping
// broad rough patches between them. Authored cracks retain their roughness.
float RoughFloor=lerp(0.20,0.60,smoothstep(0.32,0.62,Polish));
// Smaller worn patches interrupt broad reflections without dulling every
// plate. Fixed world-space periods stay continuous across terrain and shelves.
float Wear=Noise.Value(ProjectedXY/85.0+float2(19.2,3.8))*0.7
    + Noise.Value(ProjectedXY/37.0+float2(-8.4,21.1))*0.3;
float WearFloor=lerp(0.22,0.40,smoothstep(0.38,0.64,Wear));
RoughFloor=max(RoughFloor,WearFloor);
return float3(lerp(Surface.r,max(RoughFloor,Surface.r),Corner),Surface.gb);
"""),
    ):
        node = _expr(mat, unreal.MaterialExpressionCustom, 2760, 300 + len(outputs)*80)
        node.set_editor_property("description", name)
        node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for key in sources:
            field = unreal.CustomInput()
            field.set_editor_property("input_name", key)
            inputs.append(field)
        node.set_editor_property("inputs", inputs)
        node.set_editor_property("code", """
// Fixed world-space envelope around the canonical foreground. The north wall
// lies outside it; no surface coverage or weather retention is changed.
float Corner = 1.0-smoothstep(0.65,1.0,
    length((ProjectedXY-float2(8293.3,-9577.5))/float2(18000,14000)));
""" + response)
        for key, source in sources.items():
            if not mel.connect_material_expressions(source, "", node, key):
                raise RuntimeError("corner obsidian connection failed: " + key)
        outputs.append(node)
    return outputs


def _corner_tile_selector(mat, projection, original):
    """Break up repeated nine-metre plates before several tiles form a row."""
    mel = unreal.MaterialEditingLibrary
    node = _expr(mat, unreal.MaterialExpressionCustom, 2120, 760)
    node.set_editor_property("description", "Foreground obsidian shorter tile selection")
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    sources = {"ProjectedXY": projection, "Original": original}
    inputs = []
    for name in sources:
        field = unreal.CustomInput()
        field.set_editor_property("input_name", name)
        inputs.append(field)
    node.set_editor_property("inputs", inputs)
    node.set_editor_property("code", """
struct CornerTileNoise
{
    float Value(float2 P)
    {
        float2 I = floor(P);
        float2 F = frac(P); F = F*F*(3.0-2.0*F);
        float4 H = frac(sin(float4(
            dot(I,float2(127.1,311.7)), dot(I+float2(1,0),float2(127.1,311.7)),
            dot(I+float2(0,1),float2(127.1,311.7)),
            dot(I+float2(1,1),float2(127.1,311.7))))*43758.5453);
        return lerp(lerp(H.x,H.y,F.x),lerp(H.z,H.w,F.x),F.y);
    }
};
CornerTileNoise Noise;
float Fine = Noise.Value(ProjectedXY/450.0+float2(7.1,-3.4))*0.72
    + Noise.Value(ProjectedXY/190.0+float2(-13.2,9.7))*0.28;
float Corner = 1.0-smoothstep(0.65,1.0,
    length((ProjectedXY-float2(8293.3,-9577.5))/float2(18000,14000)));
// Blend fixed-period fields, never a position-dependent texture period.
return lerp(Original,smoothstep(0.34,0.66,Fine),Corner);
""")
    for name, source in sources.items():
        if not mel.connect_material_expressions(source, "", node, name):
            raise RuntimeError("corner tile selection connection failed: " + name)
    return node


def build(mat, prefix, record, y, phase, volcanic_projection, volcanic_sample):
    MEL = unreal.MaterialEditingLibrary
    detail_projection = volcanic_projection
    if prefix == "VolcanicLava":
        # Gentle broad-wavelength UV domain warp breaks straight row/column repetition across
        # wide caldera bowls while keeping close-up basalt crust crisp and undistorted.
        lava_warp = _expr(mat, unreal.MaterialExpressionCustom, 1640, y - 90)
        lava_warp.set_editor_property("description", "Volcanic lava macro anti-grid UV warp")
        lava_warp.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        warp_input = unreal.CustomInput()
        warp_input.set_editor_property("input_name", "ProjectedXY")
        lava_warp.set_editor_property("inputs", [warp_input])
        lava_warp.set_editor_property("code", """
float2 P = ProjectedXY * 0.00023 + float2(3.17, -7.41);
float2 I = floor(P), F = frac(P); F = F * F * (3.0 - 2.0 * F);
float4 Hx = frac(sin(float4(
    dot(I, float2(127.1, 311.7)), dot(I + float2(1, 0), float2(127.1, 311.7)),
    dot(I + float2(0, 1), float2(127.1, 311.7)),
    dot(I + float2(1, 1), float2(127.1, 311.7)))) * 43758.5453);
float4 Hy = frac(sin(float4(
    dot(I, float2(269.5, 183.3)), dot(I + float2(1, 0), float2(269.5, 183.3)),
    dot(I + float2(0, 1), float2(269.5, 183.3)),
    dot(I + float2(1, 1), float2(269.5, 183.3)))) * 43758.5453);
float2 W = float2(
    lerp(lerp(Hx.x, Hx.y, F.x), lerp(Hx.z, Hx.w, F.x), F.y),
    lerp(lerp(Hy.x, Hy.y, F.x), lerp(Hy.z, Hy.w, F.x), F.y)) - 0.5;
return ProjectedXY + W * 480.0;
""")
        MEL.connect_material_expressions(volcanic_projection, "", lava_warp, "ProjectedXY")
        detail_projection = lava_warp
    detail_scale = _expr(mat, unreal.MaterialExpressionScalarParameter, 1640, y)
    detail_scale.set_editor_property("parameter_name", f"{prefix}DetailUvScale")
    detail_scale.set_editor_property(
        "default_value", 1.0 / (float(record.get("tile_scale_m", 18.0)) * 100.0))
    detail_uv = _expr(mat, unreal.MaterialExpressionMultiply, 1760, y)
    MEL.connect_material_expressions(detail_projection, "", detail_uv, "A")
    MEL.connect_material_expressions(detail_scale, "", detail_uv, "B")
    surface = volcanic_sample(
        f"{prefix}Surface", record["surface"], detail_uv, y + 160,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, detail_scale)
    base = volcanic_sample(
        f"{prefix}BaseColor", record["base_color"], detail_uv, y,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, detail_scale)
    normal = volcanic_sample(
        f"{prefix}Normal", record["normal"], detail_uv, y + 80,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, detail_scale)

    macro_scale = _expr(mat, unreal.MaterialExpressionConstant, 1640, y + 240)
    macro_scale.set_editor_property(
        "r", 1.0 / (float(record.get("macro_scale_m", 108.0)) * 100.0))
    macro_uv = _expr(mat, unreal.MaterialExpressionMultiply, 1760, y + 240)
    MEL.connect_material_expressions(volcanic_projection, "", macro_uv, "A")
    MEL.connect_material_expressions(macro_scale, "", macro_uv, "B")
    macro = volcanic_sample(
        f"{prefix}Macro", record["macro_surface"], macro_uv, y + 240,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, macro_scale)

    alt_uv = _expr(mat, unreal.MaterialExpressionCustom, 2000, y)
    alt_uv.set_editor_property("description", f"{prefix} non-integer rotated resample")
    alt_uv.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    alt_input = unreal.CustomInput()
    alt_input.set_editor_property("input_name", "DetailUV")
    alt_uv.set_editor_property("inputs", [alt_input])
    alt_uv.set_editor_property("code", """
float2 P = DetailUV * 1.41;
return float2(0.7880 * P.x - 0.6157 * P.y,
    0.6157 * P.x + 0.7880 * P.y) + float2(0.271, 0.419);
""")
    MEL.connect_material_expressions(detail_uv, "", alt_uv, "DetailUV")
    base_alt = volcanic_sample(
        f"{prefix}BaseColorAlt", record["base_color"], alt_uv, y + 320,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, detail_scale, True)
    normal_alt = volcanic_sample(
        f"{prefix}NormalAlt", record["normal"], alt_uv, y + 400,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, detail_scale, True)
    surface_alt = volcanic_sample(
        f"{prefix}SurfaceAlt", record["surface"], alt_uv, y + 480,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, detail_scale, True)



    # The authored macro R channel is a low-contrast albedo modulator (about 0.17 to 0.40),
    # so using it as the blend weight left the primary 22 m tile visible at ~70% everywhere
    # and the fissure pattern repeated in rows on any slope seen at distance. Select between
    # the two rotated detail reads with a world-space patch field instead: each ~30 m patch
    # is dominated by one read, with soft seams, so no single period survives across a
    # field. The domain is the same dominant-side projection the detail UVs use, so walls
    # decorrelate along their own face rather than along a vertical column.
    phase_x, phase_y = phase
    tile_select = _expr(mat, unreal.MaterialExpressionCustom, 2000, y + 560)
    tile_select.set_editor_property(
        "description", f"World-space volcanic anti-tile selector ({prefix})")
    tile_select.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    tile_select_input = unreal.CustomInput()
    tile_select_input.set_editor_property("input_name", "ProjectedXY")
    tile_select.set_editor_property("inputs", [tile_select_input])
    tile_select.set_editor_property("code", f"""
float2 Phase = float2({phase_x:.3f}, {phase_y:.3f});
float2 P1 = ProjectedXY * 0.00031 + Phase;
float2 I1 = floor(P1);
float2 F1 = frac(P1); F1 = F1 * F1 * (3.0 - 2.0 * F1);
float4 H1 = frac(sin(float4(
    dot(I1, float2(127.1,311.7)), dot(I1 + float2(1,0), float2(127.1,311.7)),
    dot(I1 + float2(0,1), float2(127.1,311.7)),
    dot(I1 + float2(1,1), float2(127.1,311.7)))) * 43758.5453);
float N1 = lerp(lerp(H1.x, H1.y, F1.x), lerp(H1.z, H1.w, F1.x), F1.y);
float2 P2 = ProjectedXY * 0.00089 + Phase * 2.311 + float2(-5.7, 12.3);
float2 I2 = floor(P2);
float2 F2 = frac(P2); F2 = F2 * F2 * (3.0 - 2.0 * F2);
float4 H2 = frac(sin(float4(
    dot(I2, float2(269.5,183.3)), dot(I2 + float2(1,0), float2(269.5,183.3)),
    dot(I2 + float2(0,1), float2(269.5,183.3)),
    dot(I2 + float2(1,1), float2(269.5,183.3)))) * 43758.5453);
float N2 = lerp(lerp(H2.x, H2.y, F2.x), lerp(H2.z, H2.w, F2.x), F2.y);
return smoothstep(0.38, 0.62, N1 * 0.72 + N2 * 0.28);
""")
    MEL.connect_material_expressions(volcanic_projection, "", tile_select, "ProjectedXY")
    if prefix == "VolcanicObsidian":
        tile_select = _corner_tile_selector(mat, volcanic_projection, tile_select)

    base_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2240, y)
    MEL.connect_material_expressions(base, "RGB", base_pair, "A")
    MEL.connect_material_expressions(base_alt, "RGB", base_pair, "B")
    MEL.connect_material_expressions(tile_select, "", base_pair, "Alpha")
    normal_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2240, y + 100)
    MEL.connect_material_expressions(normal, "RGB", normal_pair, "A")
    MEL.connect_material_expressions(normal_alt, "RGB", normal_pair, "B")
    MEL.connect_material_expressions(tile_select, "", normal_pair, "Alpha")
    normal_final = _expr(mat, unreal.MaterialExpressionNormalize, 2360, y + 100)
    MEL.connect_material_expressions(normal_pair, "", normal_final, "")
    surface_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2240, y + 200)
    MEL.connect_material_expressions(surface, "RGB", surface_pair, "A")
    MEL.connect_material_expressions(surface_alt, "RGB", surface_pair, "B")
    MEL.connect_material_expressions(tile_select, "", surface_pair, "Alpha")
    heat_pair = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2240, y + 280)
    MEL.connect_material_expressions(surface, "A", heat_pair, "A")
    MEL.connect_material_expressions(surface_alt, "A", heat_pair, "B")
    MEL.connect_material_expressions(tile_select, "", heat_pair, "Alpha")
    crust_heat = heat_pair
    # A cooling field is not uniformly hot. Cluster the authored fissure heat into broad
    # irregular patches (~70 m and ~27 m octaves) with a near-dark ember floor between them, so
    # at distance the basin reads as scattered glowing networks over a mostly dark crust
    # instead of an even, and therefore visibly periodic, carpet of fissures.
    hot_patches = _expr(mat, unreal.MaterialExpressionCustom, 2360, y + 280)
    hot_patches.set_editor_property(
        "description", f"Clustered cooling-lava hot patches ({prefix})")
    hot_patches.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    hot_patch_inputs = []
    for input_name in ("ProjectedXY", "Heat"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        hot_patch_inputs.append(custom_input)
    hot_patches.set_editor_property("inputs", hot_patch_inputs)
    hot_patches.set_editor_property("code", f"""
float2 Phase = float2({phase_y:.3f}, {phase_x:.3f}) * 0.731;
float2 P1 = ProjectedXY * 0.00014 + Phase;
float2 I1 = floor(P1);
float2 F1 = frac(P1); F1 = F1 * F1 * (3.0 - 2.0 * F1);
float4 H1 = frac(sin(float4(
    dot(I1, float2(419.2,371.9)), dot(I1 + float2(1,0), float2(419.2,371.9)),
    dot(I1 + float2(0,1), float2(419.2,371.9)),
    dot(I1 + float2(1,1), float2(419.2,371.9)))) * 43758.5453);
float N1 = lerp(lerp(H1.x, H1.y, F1.x), lerp(H1.z, H1.w, F1.x), F1.y);
float2 P2 = ProjectedXY * 0.00037 + Phase * 1.913 + float2(9.1, -3.3);
float2 I2 = floor(P2);
float2 F2 = frac(P2); F2 = F2 * F2 * (3.0 - 2.0 * F2);
float4 H2 = frac(sin(float4(
    dot(I2, float2(127.1,311.7)), dot(I2 + float2(1,0), float2(127.1,311.7)),
    dot(I2 + float2(0,1), float2(127.1,311.7)),
    dot(I2 + float2(1,1), float2(127.1,311.7)))) * 43758.5453);
float N2 = lerp(lerp(H2.x, H2.y, F2.x), lerp(H2.z, H2.w, F2.x), F2.y);
float Patch = smoothstep(0.32, 0.58, N1 * 0.68 + N2 * 0.32);
// Keep a visible smoldering crimson floor (0.42) even in cooler patches so dark zones still
// read unmistakably as molten lava beneath crust, while hot patches flare to 1.65.
return saturate(Heat) * lerp(0.42, 1.65, Patch);
""")
    MEL.connect_material_expressions(volcanic_projection, "", hot_patches, "ProjectedXY")
    MEL.connect_material_expressions(heat_pair, "", hot_patches, "Heat")
    heat_pair = hot_patches
    macro_amount = _expr(mat, unreal.MaterialExpressionMultiply, 2360, y)
    macro_strength = _expr(mat, unreal.MaterialExpressionConstant, 2240, y - 60)
    macro_strength.set_editor_property("r", 0.20)
    MEL.connect_material_expressions(macro, "G", macro_amount, "A")
    MEL.connect_material_expressions(macro_strength, "", macro_amount, "B")
    macro_factor = _expr(mat, unreal.MaterialExpressionAdd, 2480, y)
    macro_floor = _expr(mat, unreal.MaterialExpressionConstant, 2360, y - 60)
    macro_floor.set_editor_property("r", 0.86)
    MEL.connect_material_expressions(macro_amount, "", macro_factor, "A")
    MEL.connect_material_expressions(macro_floor, "", macro_factor, "B")
    color = _expr(mat, unreal.MaterialExpressionMultiply, 2600, y)
    MEL.connect_material_expressions(base_pair, "", color, "A")
    MEL.connect_material_expressions(macro_factor, "", color, "B")
    if prefix == "VolcanicObsidian":
        color, normal_final, surface_pair = _corner_obsidian(
            mat, volcanic_projection, color, normal_final, surface_pair)
    elif prefix == "VolcanicLava":
        from volcanic_lava_crust import build as build_crust
        color, normal_final, surface_pair = build_crust(
            mat, volcanic_projection, crust_heat, color, normal_final, surface_pair)
    return color, normal_final, surface_pair, heat_pair, macro
