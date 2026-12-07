"""Accepted volcanic ground stage of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): the obsidian / lava / ash / caldera-snow layers,
their contact blend into the ground and the bedrock handles, the volcanic snow retention, the dry
specular and the lava temperature emission."""
import unreal
import precision_field
from import_assets_materials import _expr


VOLCANIC_SURFACE_ORDER = ("obsidian", "cooling_lava", "ash", "caldera_snow")
VOLCANIC_ARRAY_DIR = "/Game/Mattekar/RuntimeContent/VolcanicGroundSurface"


def _ensure_volcanic_arrays(tools, volcanic_ground):
    """Pack the 16 1024x1024 volcanic maps into 4 Texture2DArrays (color, rock normal,
    cover normal, surface+macro) so the terrain base pass stays well under D3D12's 64-SRV
    limit even when regional shaders compose on top of VolcanicLayerEnabled=True, while
    keeping every public RuntimeContent uasset under the 8 MiB plain-git blob cap."""
    from import_assets_terrain import build_texture_array

    if tools is None:
        tools = unreal.AssetToolsHelpers.get_asset_tools()
    color_slices = [volcanic_ground[k]["base_color"] for k in VOLCANIC_SURFACE_ORDER]
    normal_rock_slices = [volcanic_ground[k]["normal"] for k in VOLCANIC_SURFACE_ORDER[:2]]
    normal_cover_slices = [volcanic_ground[k]["normal"] for k in VOLCANIC_SURFACE_ORDER[2:]]
    surface_slices = (
        [volcanic_ground[k]["surface"] for k in VOLCANIC_SURFACE_ORDER]
        + [volcanic_ground[k]["macro_surface"] for k in VOLCANIC_SURFACE_ORDER]
    )
    color_path = build_texture_array(
        tools, color_slices, VOLCANIC_ARRAY_DIR, "T_VolcanicGroundColorArray",
        srgb=True, compression=unreal.TextureCompressionSettings.TC_DEFAULT,
        mip_gen=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP, never_stream=True)
    normal_rock_path = build_texture_array(
        tools, normal_rock_slices, VOLCANIC_ARRAY_DIR, "T_VolcanicGroundNormalArray",
        srgb=False, compression=unreal.TextureCompressionSettings.TC_NORMALMAP,
        mip_gen=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP, never_stream=True)
    normal_cover_path = build_texture_array(
        tools, normal_cover_slices, VOLCANIC_ARRAY_DIR, "T_VolcanicGroundNormalCoverArray",
        srgb=False, compression=unreal.TextureCompressionSettings.TC_NORMALMAP,
        mip_gen=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP, never_stream=True)
    surface_path = build_texture_array(
        tools, surface_slices, VOLCANIC_ARRAY_DIR, "T_VolcanicGroundSurfaceArray",
        srgb=False, compression=unreal.TextureCompressionSettings.TC_MASKS,
        mip_gen=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP, never_stream=True)
    if not (color_path and normal_rock_path and normal_cover_path and surface_path):
        raise RuntimeError("Failed to build volcanic ground Texture2DArrays")
    return color_path, normal_rock_path, normal_cover_path, surface_path


def build_volcanic_ground(mat, volcanic_ground, *, wmask, absolute_world, base_idx, over_idx, wt_r,
                          cadd, cidx_obj, cscale_xy, cwt_obj, ground, bedrock_mask, bedrock_normal,
                          bedrock_surface, tools=None):
    """Add the volcanic ground layer to mat over `ground` and the bedrock handles (None when no
    tundra layer). Returns (ground, bedrock_mask, bedrock_normal, bedrock_surface,
    volcanic_emissive, volcanic_dry_specular, volcanic_snow_retention, volcanic_active,
    lava_wpo)."""
    MEL = unreal.MaterialEditingLibrary

    volcanic_vertex_normal = _expr(
        mat, unreal.MaterialExpressionVertexNormalWS, 1400, -1540)
    import importlib
    import volcanic_wall_relief
    importlib.reload(volcanic_wall_relief)
    volcanic_projection_normal = volcanic_wall_relief.build_wall_projection_normal(mat, volcanic_vertex_normal)
    wall_projection_strength = _expr(
        mat, unreal.MaterialExpressionScalarParameter, 1400, -1460)
    wall_projection_strength.set_editor_property(
        "parameter_name", "VolcanicWallProjectionStrength")
    wall_projection_strength.set_editor_property("default_value", 0.86)
    wall_projection_weight = _expr(
        mat, unreal.MaterialExpressionCustom, 1560, -1500)
    wall_projection_weight.set_editor_property(
        "description", "Volcanic steep-wall projection weight")
    wall_projection_weight.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    wall_weight_inputs = []
    for input_name in ("WorldNormal", "Strength"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        wall_weight_inputs.append(custom_input)
    wall_projection_weight.set_editor_property("inputs", wall_weight_inputs)
    wall_projection_weight.set_editor_property("code", """
float Steep = 1.0 - smoothstep(0.42, 0.76, abs(WorldNormal.z));
return saturate(Steep * Strength);
""")
    MEL.connect_material_expressions(
        volcanic_projection_normal, "", wall_projection_weight, "WorldNormal")
    MEL.connect_material_expressions(
        wall_projection_strength, "", wall_projection_weight, "Strength")
    volcanic_projection = _expr(
        mat, unreal.MaterialExpressionCustom, 1740, -1500)
    volcanic_projection.set_editor_property(
        "description", "Caldera-centred planar volcanic coordinates")
    volcanic_projection.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    projection_inputs = []
    for input_name in ("AbsoluteWorld", "CenterCm"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        projection_inputs.append(custom_input)
    volcanic_projection.set_editor_property("inputs", projection_inputs)
    # Sampling blends values from fixed planes. Keep each plane near the study centre
    # for stable precision across origin rebases.
    volcanic_projection.set_editor_property("code", """
float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm, 0.0))));
return P.xy;
""")
    MEL.connect_material_expressions(
        absolute_world, "", volcanic_projection, "AbsoluteWorld")

    import importlib
    import volcanic_surface_sampling
    importlib.reload(volcanic_surface_sampling)
    build_volcanic_sample = volcanic_surface_sampling.build_volcanic_sample
    color_arr_path, normal_rock_arr_path, normal_cover_arr_path, surface_arr_path = _ensure_volcanic_arrays(
        tools, volcanic_ground)

    def _array_param(name, path, sampler_type, y_pos):
        node = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, 1480, y_pos)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", unreal.load_asset(path))
        node.set_editor_property("sampler_type", sampler_type)
        return node

    color_arr = _array_param(
        "VolcanicGroundColorArray", color_arr_path,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -1760)
    normal_rock_arr = _array_param(
        "VolcanicGroundNormalArray", normal_rock_arr_path,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, -1680)
    normal_cover_arr = _array_param(
        "VolcanicGroundNormalCoverArray", normal_cover_arr_path,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, -1640)
    surface_arr = _array_param(
        "VolcanicGroundSurfaceArray", surface_arr_path,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, -1600)
    prefix_slice = {
        "VolcanicObsidian": 0,
        "VolcanicLava": 1,
        "VolcanicAsh": 2,
        "VolcanicCalderaSnow": 3,
    }
    sample_center = _expr(mat, unreal.MaterialExpressionVectorParameter, 1560, -1600)
    sample_center.set_editor_property("parameter_name", "VolcanicGroundMaskCenterCm")
    sample_center.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))

    def _resolve_array_binding(parameter, sampler):
        for prefix, slot in prefix_slice.items():
            if parameter.startswith(prefix):
                if sampler == unreal.MaterialSamplerType.SAMPLERTYPE_COLOR:
                    return (color_arr, slot)
                if sampler == unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL:
                    if slot < 2:
                        return (normal_rock_arr, slot)
                    return (normal_cover_arr, slot - 2)
                return (surface_arr, slot + 4 if "Macro" in parameter else slot)
        raise RuntimeError(f"Unknown volcanic surface parameter: {parameter}")

    def volcanic_sample(parameter, asset_path, sample_uv, y, sampler, scale, alternate=False):
        return build_volcanic_sample(
            mat, parameter, asset_path, sample_uv, y, sampler, scale,
            absolute_world, volcanic_vertex_normal, wall_projection_weight,
            sample_center, alternate, volcanic_projection_normal,
            array_binding=_resolve_array_binding(parameter, sampler),
            lava_height_arr=surface_arr)

    import volcanic_material as volcanic_surface
    importlib.reload(volcanic_surface)

    def volcanic_material(prefix, record, y, phase):
        return volcanic_surface.build(mat, prefix, record, y, phase,
                                      volcanic_projection, volcanic_sample)

    def volcanic_identity(index_expr, terrain_index, description, y):
        result = _expr(mat, unreal.MaterialExpressionCustom, 1880, y)
        result.set_editor_property("description", description)
        result.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        index_input = unreal.CustomInput()
        index_input.set_editor_property("input_name", "TerrainIndex")
        result.set_editor_property("inputs", [index_input])
        result.set_editor_property(
            "code", f"return round(TerrainIndex) == {float(terrain_index):.1f} ? 1.0 : 0.0;")
        MEL.connect_material_expressions(index_expr, "", result, "TerrainIndex")
        return result

    obs_color, obs_normal, obs_surface, _obs_heat, obs_macro = volcanic_material(
        "VolcanicObsidian", volcanic_ground["obsidian"], -1320, (3.17, -8.41))
    lava_color, lava_normal, lava_surface, lava_heat, _lava_macro = volcanic_material(
        "VolcanicLava", volcanic_ground["cooling_lava"], -620, (-14.63, 6.29))
    ash_color, ash_normal, ash_surface, _ash_heat, _ash_macro = volcanic_material(
        "VolcanicAsh", volcanic_ground["ash"], 80, (21.07, 17.53))
    # Caldera snow: the fourth admitted identity, source Ice (type 2) inside the island gate.
    # The rim's Ice field was a flat bright plane from the canonical camera; the authored
    # wind-packed surface gives it sastrugi, sun cups, and grit that survive distance. It is
    # applied wherever the naturalized snow edge reaches, so the fingers carry it too.
    snow_color, snow_normal, snow_surface, _snow_heat, snow_macro = volcanic_material(
        "VolcanicCalderaSnow", volcanic_ground["caldera_snow"], 1500, (-27.91, 11.37))
    # Ash is a rough charcoal deposit, not another black glass surface. Lift the authored
    # body while preserving its variation; this grade is applied only through the ash weight.
    ash_lift = _expr(mat, unreal.MaterialExpressionConstant, 2600, 500)
    ash_lift.set_editor_property("r", 3.0)
    ash_readable = _expr(mat, unreal.MaterialExpressionMultiply, 2720, 500)
    MEL.connect_material_expressions(ash_color, "", ash_readable, "A")
    MEL.connect_material_expressions(ash_lift, "", ash_readable, "B")
    ash_color = ash_readable
    base_obs = volcanic_identity(base_idx, 6, "Obsidian terrain identity", 700)
    over_obs = volcanic_identity(over_idx, 6, "Obsidian terrain identity", 760)
    ground_obs = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2120, 720)
    MEL.connect_material_expressions(base_obs, "", ground_obs, "A")
    MEL.connect_material_expressions(over_obs, "", ground_obs, "B")
    MEL.connect_material_expressions(wt_r, "", ground_obs, "Alpha")
    base_lava = volcanic_identity(base_idx, 25, "Cooling-lava terrain identity", 840)
    over_lava = volcanic_identity(over_idx, 25, "Cooling-lava terrain identity", 900)
    ground_lava = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2120, 860)
    MEL.connect_material_expressions(base_lava, "", ground_lava, "A")
    MEL.connect_material_expressions(over_lava, "", ground_lava, "B")
    MEL.connect_material_expressions(wt_r, "", ground_lava, "Alpha")
    base_ash = volcanic_identity(base_idx, 26, "Volcanic-ash terrain identity", 1220)
    over_ash = volcanic_identity(over_idx, 26, "Volcanic-ash terrain identity", 1280)
    ground_ash = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2120, 1260)
    MEL.connect_material_expressions(base_ash, "", ground_ash, "A")
    MEL.connect_material_expressions(over_ash, "", ground_ash, "B")
    MEL.connect_material_expressions(wt_r, "", ground_ash, "Alpha")

    def exact_terrain_identity(index_expr, terrain_index, y):
        result = _expr(mat, unreal.MaterialExpressionCustom, 1880, y)
        result.set_editor_property(
            "description", f"Terrain identity {terrain_index}")
        result.set_editor_property(
            "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        index_input = unreal.CustomInput()
        index_input.set_editor_property("input_name", "TerrainIndex")
        result.set_editor_property("inputs", [index_input])
        result.set_editor_property(
            "code", f"return round(TerrainIndex) == {float(terrain_index):.1f} ? 1.0 : 0.0;")
        MEL.connect_material_expressions(index_expr, "", result, "TerrainIndex")
        return result

    base_snow = exact_terrain_identity(base_idx, 2, 960)
    over_snow = exact_terrain_identity(over_idx, 2, 1020)
    ground_snow = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2120, 1000)
    MEL.connect_material_expressions(base_snow, "", ground_snow, "A")
    MEL.connect_material_expressions(over_snow, "", ground_snow, "B")
    MEL.connect_material_expressions(wt_r, "", ground_snow, "Alpha")
    # World-anchored deposits sample the widened neighbouring control data.
    natural_snow = _expr(mat, unreal.MaterialExpressionCustom, 2240, 980)
    natural_snow.set_editor_property(
        "description", "Shared volcanic snow contact coverage")
    natural_snow.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    natural_snow_inputs = []
    for input_name in ("IdxTex", "WtTex", "UV", "RawSnow", "AbsoluteXY", "Active", "ControlScale", "CenterCm"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        natural_snow_inputs.append(custom_input)
    natural_snow.set_editor_property("inputs", natural_snow_inputs)
    from volcanic_contact_blend import SNOW_EDGE_HLSL
    natural_snow.set_editor_property("code", SNOW_EDGE_HLSL)
    MEL.connect_material_expressions(cidx_obj, "", natural_snow, "IdxTex")
    MEL.connect_material_expressions(cwt_obj, "", natural_snow, "WtTex")
    MEL.connect_material_expressions(cadd, "", natural_snow, "UV")
    MEL.connect_material_expressions(ground_snow, "", natural_snow, "RawSnow")
    MEL.connect_material_expressions(wmask, "", natural_snow, "AbsoluteXY")
    MEL.connect_material_expressions(cscale_xy, "", natural_snow, "ControlScale")
    base_transition_rock = exact_terrain_identity(base_idx, 14, 1100)
    over_transition_rock = exact_terrain_identity(over_idx, 14, 1160)
    ground_transition_rock = _expr(
        mat, unreal.MaterialExpressionLinearInterpolate, 2120, 1140)
    MEL.connect_material_expressions(
        base_transition_rock, "", ground_transition_rock, "A")
    MEL.connect_material_expressions(
        over_transition_rock, "", ground_transition_rock, "B")
    MEL.connect_material_expressions(wt_r, "", ground_transition_rock, "Alpha")
    from volcanic_contact_blend import build_contact_weights, blend_contact_surface
    raw_natural_snow = natural_snow
    contact_solid, contact_lava, contact_ash, natural_snow = build_contact_weights(
        mat, {"Obsidian": ground_obs, "Transition": ground_transition_rock,
              "Lava": ground_lava, "Ash": ground_ash, "RawSnow": ground_snow},
        raw_natural_snow)

    mask_center = _expr(mat, unreal.MaterialExpressionVectorParameter, 2240, 720)
    mask_center.set_editor_property("parameter_name", "VolcanicGroundMaskCenterCm")
    mask_center.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    mask_center_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 2360, 720)
    mask_center_xy.set_editor_property("r", True); mask_center_xy.set_editor_property("g", True)
    mask_center_xy.set_editor_property("b", False); mask_center_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(mask_center, "", mask_center_xy, "")
    MEL.connect_material_expressions(mask_center_xy, "", volcanic_projection, "CenterCm")
    MEL.connect_material_expressions(mask_center_xy, "", raw_natural_snow, "CenterCm")
    mask_radii = _expr(mat, unreal.MaterialExpressionVectorParameter, 2240, 780)
    mask_radii.set_editor_property("parameter_name", "VolcanicGroundMaskRadiiCm")
    mask_radii.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 0.0, 0.0))
    mask_radii_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 2360, 780)
    mask_radii_xy.set_editor_property("r", True); mask_radii_xy.set_editor_property("g", True)
    mask_radii_xy.set_editor_property("b", False); mask_radii_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(mask_radii, "", mask_radii_xy, "")
    mask_feather = _expr(mat, unreal.MaterialExpressionScalarParameter, 2240, 840)
    mask_feather.set_editor_property("parameter_name", "VolcanicGroundMaskFeather")
    mask_feather.set_editor_property("default_value", 0.0)
    eligibility = _expr(mat, unreal.MaterialExpressionCustom, 2480, 760)
    eligibility.set_editor_property("description", "Rebase-stable volcanic eligibility ellipse")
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
    strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 2480, 860)
    strength.set_editor_property("parameter_name", "VolcanicGroundStrength")
    strength.set_editor_property("default_value", 0.0)
    active = _expr(mat, unreal.MaterialExpressionMultiply, 2600, 800)
    MEL.connect_material_expressions(eligibility, "", active, "A")
    MEL.connect_material_expressions(strength, "", active, "B")
    MEL.connect_material_expressions(active, "", raw_natural_snow, "Active")
    contact_masks = []
    for index, source in enumerate((contact_solid, contact_lava, contact_ash, natural_snow)):
        node = _expr(mat, unreal.MaterialExpressionMultiply, 2720, 720 + index * 70)
        MEL.connect_material_expressions(source, "", node, "A")
        MEL.connect_material_expressions(active, "", node, "B")
        contact_masks.append(node)
    import volcanic_wall_relief
    importlib.reload(volcanic_wall_relief)
    contact_masks, obs_normal, obs_color, obs_surface, wall_coverage_normal = volcanic_wall_relief.build_wall_relief(
        mat, absolute_world, mask_center_xy, volcanic_vertex_normal, active,
        contact_masks, obs_normal, obs_color, obs_surface)
    obs_mask, lava_mask, ash_mask, caldera_snow_mask = contact_masks
    volcanic_rock_mask = _expr(mat, unreal.MaterialExpressionAdd, 2840, 800)
    MEL.connect_material_expressions(obs_mask, "", volcanic_rock_mask, "A")
    MEL.connect_material_expressions(lava_mask, "", volcanic_rock_mask, "B")
    rock_with_ash = _expr(mat, unreal.MaterialExpressionAdd, 2960, 800)
    MEL.connect_material_expressions(volcanic_rock_mask, "", rock_with_ash, "A")
    MEL.connect_material_expressions(ash_mask, "", rock_with_ash, "B")
    volcanic_rock_mask = rock_with_ash
    volcanic_mask = _expr(mat, unreal.MaterialExpressionAdd, 3080, 800)
    MEL.connect_material_expressions(volcanic_rock_mask, "", volcanic_mask, "A")
    MEL.connect_material_expressions(caldera_snow_mask, "", volcanic_mask, "B")

    # Revision 3: the glass split is read per plate from the detail roughness, not from the
    # 108 m macro B channel. The macro read gave every ~15 m region one gloss value, which
    # from the canonical camera was a broad soft sheen over violet mud; per-plate F0 lets
    # individual fracture faces catch the sky against a dead-matte body.
    obsidian_glass = _expr(mat, unreal.MaterialExpressionCustom, 2720, 540)
    obsidian_glass.set_editor_property("description", "Per-plate obsidian glass fraction")
    obsidian_glass.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    obsidian_glass_inputs = []
    for input_name in ("Surface", "MacroGlass"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        obsidian_glass_inputs.append(custom_input)
    obsidian_glass.set_editor_property("inputs", obsidian_glass_inputs)
    # The plate read decides which faces are glass; the authored macro B channel is kept
    # only as a 0.55 to 1.0 regional modulation so whole shelves differ slightly in polish.
    obsidian_glass.set_editor_property("code", """
float PlateGlass = 1.0 - smoothstep(0.20, 0.52, Surface.r);
return saturate(PlateGlass * lerp(0.55, 1.0, saturate(MacroGlass)));
""")
    MEL.connect_material_expressions(obs_surface, "", obsidian_glass, "Surface")
    MEL.connect_material_expressions(obs_macro, "B", obsidian_glass, "MacroGlass")
    obsidian_gloss_low = _expr(mat, unreal.MaterialExpressionConstant, 2720, 600)
    obsidian_gloss_low.set_editor_property("r", 0.03)
    obsidian_gloss_high = _expr(mat, unreal.MaterialExpressionScalarParameter, 2720, 640)
    obsidian_gloss_high.set_editor_property("parameter_name", "VolcanicObsidianGlassSpecular")
    obsidian_gloss_high.set_editor_property("default_value", 0.52)
    obsidian_gloss = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 2840, 580)
    MEL.connect_material_expressions(obsidian_gloss_low, "", obsidian_gloss, "A")
    MEL.connect_material_expressions(obsidian_gloss_high, "", obsidian_gloss, "B")
    MEL.connect_material_expressions(obsidian_glass, "", obsidian_gloss, "Alpha")
    volcanic_dry_specular = _expr(mat, unreal.MaterialExpressionMultiply, 2960, 580)
    MEL.connect_material_expressions(obsidian_gloss, "", volcanic_dry_specular, "A")
    MEL.connect_material_expressions(obs_mask, "", volcanic_dry_specular, "B")

    # The same snow coverage buries heat; no independently shaped black contact stain.
    snow_heat_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 2840, 900)
    snow_heat_strength.set_editor_property(
        "parameter_name", "VolcanicSnowHeatTransitionStrength")
    snow_heat_strength.set_editor_property("default_value", 0.90)
    snow_heat_mask = _expr(mat, unreal.MaterialExpressionMultiply, 3080, 880)
    MEL.connect_material_expressions(caldera_snow_mask, "", snow_heat_mask, "A")
    MEL.connect_material_expressions(snow_heat_strength, "", snow_heat_mask, "B")

    # Field-scale snow uses one warped, fixed-period noise field in the caldera's polar
    # frame. The same field supplies firn colour and finite-difference relief, so separate
    # stripe families cannot fight each other. caldera_snow_mask bounds it to the island.
    snow_firn_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 3440, 1500)
    snow_firn_strength.set_editor_property("parameter_name", "VolcanicCalderaSnowFirn")
    snow_firn_strength.set_editor_property("default_value", 1.0)
    snow_relief_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 3440, 1560)
    snow_relief_strength.set_editor_property("parameter_name", "VolcanicCalderaSnowDriftRelief")
    snow_relief_strength.set_editor_property("default_value", 1.0)
    snow_field = _expr(mat, unreal.MaterialExpressionCustom, 3560, 1500)
    snow_field.set_editor_property(
        "description", "World-space caldera snow firn patches and drift relief")
    snow_field.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    snow_field_inputs = []
    for input_name in ("AbsoluteXY", "CenterCm", "Exposure", "SampledNormal", "Firn", "Relief",
                       "NaturalSnow", "RawSnow"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_field_inputs.append(custom_input)
    snow_field.set_editor_property("inputs", snow_field_inputs)
    snow_field.set_editor_property("code", """
// Broken wind-packed firn in a local polar frame. Blend sampled fields, never
// scale a large coordinate by a spatially varying period or direction.
struct CalderaFirnNoise
{
    float Value(float2 P)
    {
        float2 I = floor(P);
        float2 F = frac(P); F = F * F * (3.0 - 2.0 * F);
        float4 H = frac(sin(float4(
            dot(I, float2(127.1,311.7)), dot(I + float2(1,0), float2(127.1,311.7)),
            dot(I + float2(0,1), float2(127.1,311.7)),
            dot(I + float2(1,1), float2(127.1,311.7)))) * 43758.5453);
        return lerp(lerp(H.x, H.y, F.x), lerp(H.z, H.w, F.x), F.y);
    }
    float Field(float2 P)
    {
        float2 Warp = float2(Value(P / 43.0 + 7.1), Value(P / 31.0 - 3.8)) - 0.5;
        float2 Q = P + Warp * float2(9.0, 15.0);
        return Value(Q / float2(7.0, 19.0) + float2(3.7,-11.3)) * 0.38
             + Value(Q / float2(19.0, 43.0) + float2(-7.1,5.9)) * 0.42
             + Value(P / float2(53.0, 87.0) + 19.3) * 0.20;
    }
};
CalderaFirnNoise Noise;
float2 P = (AbsoluteXY - CenterCm) * 0.01;
float Radius = max(length(P), 1.0);
float2 Rd = P / Radius;
float2 Td = float2(-Rd.y, Rd.x);
float2 Frame = float2(atan2(P.y, P.x) * 520.0, Radius);
float Field = Noise.Field(Frame);
float Grain = Noise.Value(Frame / float2(1.6, 4.7) + 8.3);
float Foot = 1.0 - smoothstep(390.0, 730.0, Radius);
float FirnPatch = smoothstep(0.24, 0.76, Field * 0.90 + Grain * 0.10);
FirnPatch *= lerp(0.52, 0.95, Foot);
FirnPatch = saturate(FirnPatch + (saturate(Exposure) - 0.5) * 0.08);
float Fringe = saturate(saturate(NaturalSnow) - saturate(RawSnow));
FirnPatch = max(FirnPatch, Fringe * 0.55) * saturate(Firn);
// Low relief from the same field, without a second stripe pattern.
float Dx = Noise.Field(Frame + float2(0.75, 0)) - Noise.Field(Frame - float2(0.75, 0));
float Dy = Noise.Field(Frame + float2(0, 0.75)) - Noise.Field(Frame - float2(0, 0.75));
float2 Slope = (Td * Dx + Rd * Dy) * 0.65 * saturate(Relief);
float3 N = normalize(float3(SampledNormal.xy - Slope, max(SampledNormal.z, 0.05)));
return float4(N, FirnPatch);
""")
    MEL.connect_material_expressions(wmask, "", snow_field, "AbsoluteXY")
    MEL.connect_material_expressions(mask_center_xy, "", snow_field, "CenterCm")
    MEL.connect_material_expressions(snow_macro, "B", snow_field, "Exposure")
    MEL.connect_material_expressions(snow_normal, "", snow_field, "SampledNormal")
    MEL.connect_material_expressions(snow_firn_strength, "", snow_field, "Firn")
    MEL.connect_material_expressions(snow_relief_strength, "", snow_field, "Relief")
    MEL.connect_material_expressions(natural_snow, "", snow_field, "NaturalSnow")
    MEL.connect_material_expressions(ground_snow, "", snow_field, "RawSnow")
    snow_field_normal = _expr(mat, unreal.MaterialExpressionComponentMask, 3680, 1500)
    snow_field_normal.set_editor_property("r", True); snow_field_normal.set_editor_property("g", True)
    snow_field_normal.set_editor_property("b", True); snow_field_normal.set_editor_property("a", False)
    MEL.connect_material_expressions(snow_field, "", snow_field_normal, "")
    snow_field_normal = volcanic_wall_relief.soften_wall_snow(
        mat, snow_field_normal, volcanic_vertex_normal, wall_coverage_normal, active)
    snow_firn_patch = _expr(mat, unreal.MaterialExpressionComponentMask, 3680, 1560)
    snow_firn_patch.set_editor_property("r", False); snow_firn_patch.set_editor_property("g", False)
    snow_firn_patch.set_editor_property("b", False); snow_firn_patch.set_editor_property("a", True)
    MEL.connect_material_expressions(snow_field, "", snow_firn_patch, "")
    # Firn is older, denser, ash-dusted snow: a mid grey-blue against the fresh body. The
    # contrast has to be this strong because the body sits in the tonemapper's compressed
    # highlight range, where a mild albedo change barely registers from the canonical camera.
    snow_firn_tint = _expr(mat, unreal.MaterialExpressionConstant3Vector, 3680, 1620)
    snow_firn_tint.set_editor_property("constant", unreal.LinearColor(0.47, 0.52, 0.60, 1.0))
    snow_firn_color = _expr(mat, unreal.MaterialExpressionMultiply, 3800, 1560)
    MEL.connect_material_expressions(snow_color, "", snow_firn_color, "A")
    MEL.connect_material_expressions(snow_firn_tint, "", snow_firn_color, "B")
    snow_field_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 3920, 1520)
    MEL.connect_material_expressions(snow_color, "", snow_field_color, "A")
    MEL.connect_material_expressions(snow_firn_color, "", snow_field_color, "B")
    MEL.connect_material_expressions(snow_firn_patch, "", snow_field_color, "Alpha")
    # One coverage partition feeds every surface property. Sequential lerps left Classic
    # colour between two authored substrates, producing the pale outline below the ash ring.
    # Viscous molten pool surface treatment: flatten craggy basalt normals and lower roughness
    # inside the flat recessed liquid pool (Height < 0.18) while keeping steep canyon walls
    # craggy and deeply charred so lava reads as liquid pooled at the bottom of 3D rock veins.
    def _lava_pool_node(desc, sources, code, y_pos):
        node = _expr(mat, unreal.MaterialExpressionCustom, 2560, y_pos)
        node.set_editor_property("description", desc)
        node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for key in sources:
            inp = unreal.CustomInput()
            inp.set_editor_property("input_name", key)
            inputs.append(inp)
        node.set_editor_property("inputs", inputs)
        node.set_editor_property("code", code)
        for key, (src, pin) in sources.items():
            MEL.connect_material_expressions(src, pin, node, key)
        return node

    lava_color = _lava_pool_node(
        "Charred basalt canyon wall darkening around molten pool",
        {"Color": (lava_color, ""), "Surf": (lava_surface, "")},
        """
float WallRim = smoothstep(0.14, 0.24, Surf.g) * (1.0 - smoothstep(0.32, 0.50, Surf.g));
return Color * lerp(1.0, 0.48, WallRim);
""",
        680,
    )
    lava_normal = _lava_pool_node(
        "Smooth viscous molten liquid normal inside recessed lava pool",
        {"Normal": (lava_normal, ""), "Surf": (lava_surface, "")},
        """
float Pool = 1.0 - smoothstep(0.13, 0.21, Surf.g);
return normalize(lerp(Normal, float3(0.0, 0.0, 1.0), Pool * 0.88));
""",
        940,
    )
    lava_surface_shaded = _lava_pool_node(
        "Glossy viscous molten roughness inside pool and charred wall AO",
        {"Surf": (lava_surface, "")},
        """
float Pool = 1.0 - smoothstep(0.13, 0.21, Surf.g);
float WallRim = smoothstep(0.14, 0.24, Surf.g) * (1.0 - smoothstep(0.32, 0.50, Surf.g));
float Rough = lerp(Surf.r, 0.18, Pool);
float Ao = Surf.b * lerp(1.0, 0.58, WallRim);
return float3(Rough, Surf.g, Ao);
""",
        1040,
    )

    ground = blend_contact_surface(
        mat, ground, (obs_color, lava_color, ash_color, snow_field_color), contact_masks,
        "Conserved volcanic colour blend", 720)

    flat_normal = _expr(mat, unreal.MaterialExpressionConstant3Vector, 2600, 980)
    flat_normal.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    base_authored_normal = bedrock_normal if bedrock_normal is not None else flat_normal
    authored_normal = blend_contact_surface(
        mat, base_authored_normal,
        (obs_normal, lava_normal, ash_normal, snow_field_normal), contact_masks,
        "Conserved volcanic normal blend", 980)
    bedrock_normal = _expr(mat, unreal.MaterialExpressionNormalize, 3720, 980)
    MEL.connect_material_expressions(authored_normal, "", bedrock_normal, "")

    default_surface = _expr(mat, unreal.MaterialExpressionConstant3Vector, 2600, 1080)
    default_surface.set_editor_property("constant", unreal.LinearColor(1.0, 0.5, 1.0, 1.0))
    base_authored_surface = bedrock_surface if bedrock_surface is not None else default_surface
    bedrock_surface = blend_contact_surface(
        mat, base_authored_surface, (obs_surface, lava_surface_shaded, ash_surface, snow_surface),
        contact_masks, "Conserved volcanic roughness and occlusion blend", 1080)
    # Weather consumes the same partition: substrate suppresses settled cover, snow
    # retains it subject to its existing exposure/scour response. No second fringe field.
    volcanic_snow_keep = volcanic_rock_mask
    # Caldera snow scours the settled weather cover on its exposed crests (authored macro B is
    # the exposure field) and keeps more of it in the drift hollows, so the authored surface
    # reads through instead of being painted flat white by the weather function. Still the
    # weather owner's retention seam, not a parallel snow system; bounded by the island gate.
    snow_scour_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 3200, 900)
    snow_scour_strength.set_editor_property("parameter_name", "VolcanicCalderaSnowScour")
    snow_scour_strength.set_editor_property("default_value", 0.70)
    snow_scour = _expr(mat, unreal.MaterialExpressionCustom, 3320, 900)
    snow_scour.set_editor_property(
        "description", "Caldera snow weather-cover scour on exposed crests")
    snow_scour.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    snow_scour_inputs = []
    for input_name in ("SnowMask", "Exposure", "Strength"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_scour_inputs.append(custom_input)
    snow_scour.set_editor_property("inputs", snow_scour_inputs)
    snow_scour.set_editor_property("code", """
return saturate(SnowMask * saturate(Strength) * lerp(0.45, 1.0, saturate(Exposure)));
""")
    MEL.connect_material_expressions(caldera_snow_mask, "", snow_scour, "SnowMask")
    MEL.connect_material_expressions(snow_macro, "B", snow_scour, "Exposure")
    MEL.connect_material_expressions(snow_scour_strength, "", snow_scour, "Strength")
    volcanic_snow_keep_with_scour = _expr(mat, unreal.MaterialExpressionAdd, 3440, 860)
    MEL.connect_material_expressions(
        volcanic_snow_keep, "", volcanic_snow_keep_with_scour, "A")
    MEL.connect_material_expressions(snow_scour, "", volcanic_snow_keep_with_scour, "B")
    if bedrock_mask is None:
        volcanic_snow_retention = volcanic_snow_keep_with_scour
        bedrock_mask = volcanic_mask
    else:
        snow_suppress = _expr(mat, unreal.MaterialExpressionMax, 3560, 830)
        MEL.connect_material_expressions(bedrock_mask, "", snow_suppress, "A")
        MEL.connect_material_expressions(
            volcanic_snow_keep_with_scour, "", snow_suppress, "B")
        volcanic_snow_retention = snow_suppress
        combined_mask = _expr(mat, unreal.MaterialExpressionMax, 3080, 800)
        MEL.connect_material_expressions(bedrock_mask, "", combined_mask, "A")
        MEL.connect_material_expressions(volcanic_mask, "", combined_mask, "B")
        bedrock_mask = combined_mask

    heat_mask = _expr(mat, unreal.MaterialExpressionMultiply, 2840, 1180)
    MEL.connect_material_expressions(lava_heat, "", heat_mask, "A")
    MEL.connect_material_expressions(lava_mask, "", heat_mask, "B")
    heat_contact_keep = _expr(mat, unreal.MaterialExpressionOneMinus, 2960, 1120)
    MEL.connect_material_expressions(snow_heat_mask, "", heat_contact_keep, "")
    buried_heat_mask = _expr(mat, unreal.MaterialExpressionMultiply, 2960, 1180)
    MEL.connect_material_expressions(heat_mask, "", buried_heat_mask, "A")
    MEL.connect_material_expressions(heat_contact_keep, "", buried_heat_mask, "B")
    terrain_vcol = _expr(mat, unreal.MaterialExpressionVertexColor, 2840, 1400)
    emission_color = _expr(mat, unreal.MaterialExpressionVectorParameter, 2840, 1120)
    emission_color.set_editor_property("parameter_name", "VolcanicLavaEmissionColor")
    emission_color.set_editor_property(
        "default_value", unreal.LinearColor(1.0, 0.065, 0.004, 1.0))
    core_emission_color = _expr(
        mat, unreal.MaterialExpressionVectorParameter, 2840, 1180)
    core_emission_color.set_editor_property(
        "parameter_name", "VolcanicLavaCoreEmissionColor")
    core_emission_color.set_editor_property(
        "default_value", unreal.LinearColor(1.0, 0.25, 0.016, 1.0))
    emission_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 2840, 1260)
    emission_strength.set_editor_property("parameter_name", "VolcanicLavaEmissionStrength")
    emission_strength.set_editor_property("default_value", 2.6)
    temperature_emission = _expr(
        mat, unreal.MaterialExpressionCustom, 3080, 1160)
    temperature_emission.set_editor_property(
        "description", "Sparse three-stage cooling-lava temperature emission")
    temperature_emission.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    pixel_depth = _expr(mat, unreal.MaterialExpressionPixelDepth, 2840, 1340)
    temperature_inputs = []
    for input_name in ("HeatMask", "WarmColor", "CoreColor", "Strength", "LavaSurf", "DepthCm"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        temperature_inputs.append(custom_input)
    temperature_emission.set_editor_property("inputs", temperature_inputs)
    temperature_emission.set_editor_property("code", """
float H = saturate(HeatMask);
float LavaHeight = LavaSurf.g;
// Up close (<25 m): confine bright molten emission strictly to the recessed liquid pool floor
// (LavaHeight < 0.19) so glowing orange never climbs the sloped basalt walls. Beyond 25-95 m,
// relax the waterline cutoff and lift gain to counter mipmap averaging of narrow fissures so
// distant caldera veins glow as connected fiery networks at night instead of fading to dots.
float FarFade = smoothstep(2500.0, 9500.0, DepthCm);
float PoolFloorClose = 1.0 - smoothstep(0.13, 0.21, LavaHeight);
float PoolFloor = lerp(PoolFloorClose, 1.0, FarFade);
float PoolCenter = lerp(1.0 - smoothstep(0.04, 0.15, LavaHeight), 1.0, FarFade);
float LowWall = (1.0 - smoothstep(0.18, 0.44, LavaHeight)) * (1.0 - PoolFloorClose);
float UpperLip = (1.0 - smoothstep(0.32, 0.62, LavaHeight)) * (1.0 - PoolFloorClose);
float HPool = H * PoolFloor;
float Shoulder = smoothstep(0.03, 0.28, HPool);
float Core = smoothstep(0.62, 0.94, HPool) * lerp(0.35, 1.0, PoolCenter);
float3 Outer = WarmColor * float3(0.45, 0.11, 0.04);
float3 Thermal = lerp(Outer, WarmColor, Shoulder);
Thermal = lerp(Thermal, lerp(WarmColor, CoreColor, 0.82), Core);
float DistBoost = lerp(1.0, 2.4, FarFade);
float Gain = Strength * 7.5 * DistBoost * lerp(0.60, 1.55, Shoulder) * lerp(1.0, 8.5, Core);
float3 PoolGlow = Thermal * saturate(HPool * 1.45) * Gain;
// Warm crimson-amber reflected magma bounce lighting up the charred 3D canyon walls and rim.
float3 RimGlow = (WarmColor * float3(0.78, 0.14, 0.015) * LowWall * 7.5
    + WarmColor * float3(0.48, 0.055, 0.006) * UpperLip * 2.6) * (saturate(H * 1.4) * Strength);
return PoolGlow + RimGlow;
""")
    MEL.connect_material_expressions(
        buried_heat_mask, "", temperature_emission, "HeatMask")
    MEL.connect_material_expressions(
        emission_color, "RGB", temperature_emission, "WarmColor")
    MEL.connect_material_expressions(
        core_emission_color, "RGB", temperature_emission, "CoreColor")
    MEL.connect_material_expressions(
        emission_strength, "", temperature_emission, "Strength")
    MEL.connect_material_expressions(
        lava_surface, "", temperature_emission, "LavaSurf")
    MEL.connect_material_expressions(
        pixel_depth, "", temperature_emission, "DepthCm")
    heat_shimmer_strength = _expr(
        mat, unreal.MaterialExpressionScalarParameter, 2960, 1320)
    heat_shimmer_strength.set_editor_property(
        "parameter_name", "VolcanicHeatShimmerStrength")
    heat_shimmer_strength.set_editor_property("default_value", 0.55)
    heat_time = _expr(mat, unreal.MaterialExpressionTime, 2960, 1260)
    heat_shimmer = _expr(mat, unreal.MaterialExpressionCustom, 3080, 1280)
    heat_shimmer.set_editor_property(
          "description", "Convective molten magma currents and breathing hot patches")
    heat_shimmer.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    heat_shimmer_inputs = []
    for input_name in ("Clock", "AbsoluteXY", "HeatMask", "Strength", "RunoffX", "RunoffY"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        heat_shimmer_inputs.append(custom_input)
    heat_shimmer.set_editor_property("inputs", heat_shimmer_inputs)
    heat_shimmer.set_editor_property("include_file_paths", [precision_field.INCLUDE])
    heat_shimmer.set_editor_property("code", """
// Two-scale convective magma currents creeping inside the stationary fissures plus broad
// breathing hot patches. On slopes, VertexColor B/A carry the terrain runoff vector so molten
// pulses drift downhill with gravity instead of sideways or uphill.
float2 Runoff = float2(RunoffX, RunoffY) * 2.0 - 1.0;
float2 Swirl = float2(
    sin(AbsoluteXY.y * 0.0022 + Clock * 0.35),
    cos(AbsoluteXY.x * 0.0022 - Clock * 0.29)) * 0.45;
float2 Q1 = AbsoluteXY / 320.0 + float2(Clock * 0.14, -Clock * 0.09) - Runoff * (Clock * 0.35) + Swirl;
float2 I1 = floor(Q1), F1 = frac(Q1); F1 = F1 * F1 * (3.0 - 2.0 * F1);
float4 H1 = float4(AcHash13(float3(I1, 13.0)), AcHash13(float3(I1 + float2(1, 0), 13.0)),
    AcHash13(float3(I1 + float2(0, 1), 13.0)), AcHash13(float3(I1 + 1.0, 13.0)));
float Flow1 = lerp(lerp(H1.x, H1.y, F1.x), lerp(H1.z, H1.w, F1.x), F1.y);

float2 Q2 = AbsoluteXY / 680.0 + float2(-Clock * 0.08, Clock * 0.11) - Runoff * (Clock * 0.20);
float2 I2 = floor(Q2), F2 = frac(Q2); F2 = F2 * F2 * (3.0 - 2.0 * F2);
float4 H2 = float4(AcHash13(float3(I2, 29.0)), AcHash13(float3(I2 + float2(1, 0), 29.0)),
    AcHash13(float3(I2 + float2(0, 1), 29.0)), AcHash13(float3(I2 + 1.0, 29.0)));
float Flow2 = lerp(lerp(H2.x, H2.y, F2.x), lerp(H2.z, H2.w, F2.x), F2.y);

float2 Q3 = AbsoluteXY / 2800.0;
float2 I3 = floor(Q3), F3 = frac(Q3); F3 = F3 * F3 * (3.0 - 2.0 * F3);
float4 H3 = float4(AcHash13(float3(I3, 7.0)), AcHash13(float3(I3 + float2(1, 0), 7.0)),
    AcHash13(float3(I3 + float2(0, 1), 7.0)), AcHash13(float3(I3 + 1.0, 7.0)));
float4 Osc = sin(Clock * 0.30 * (0.65 + H3 * 0.50) + H3 * 6.2831853);
float Breath = lerp(lerp(Osc.x, Osc.y, F3.x), lerp(Osc.z, Osc.w, F3.x), F3.y);

float Motion = ((Flow1 * 0.62 + Flow2 * 0.38) - 0.45) * 1.95 + Breath * 0.40;
float Amount = min(saturate(Strength) * 2.0, 0.92) * smoothstep(0.03, 0.25, HeatMask);
return max(0.0, HeatMask) * (1.0 + Amount * Motion);
""")
    MEL.connect_material_expressions(heat_time, "", heat_shimmer, "Clock")
    MEL.connect_material_expressions(wmask, "", heat_shimmer, "AbsoluteXY")
    MEL.connect_material_expressions(buried_heat_mask, "", heat_shimmer, "HeatMask")
    MEL.connect_material_expressions(
        heat_shimmer_strength, "", heat_shimmer, "Strength")
    MEL.connect_material_expressions(terrain_vcol, "B", heat_shimmer, "RunoffX")
    MEL.connect_material_expressions(terrain_vcol, "A", heat_shimmer, "RunoffY")
    MEL.connect_material_expressions(heat_shimmer, "", temperature_emission, "HeatMask")
    volcanic_emissive = temperature_emission

    # Real 3D geometric crevice displacement for subdivided cooling-lava cells: sample the
    # exact same warped/anti-tiled volcanic-cooling-lava heightmap in the vertex shader so
    # basalt crust walls physically rise above recessed glowing magma fissures at grazing angles.
    # Reuse absolute_world (precision_field.add_world_position_cm) so world-origin rebasing matches!
    lava_relief_cm = _expr(mat, unreal.MaterialExpressionScalarParameter, 2600, 1500)
    lava_relief_cm.set_editor_property("parameter_name", "VolcanicLavaReliefCm")
    lava_relief_cm.set_editor_property("default_value", 28.0)
    lava_tile_scale = 1.0 / (float(volcanic_ground["cooling_lava"].get("tile_scale_m", 20.0)) * 100.0)
    lava_wpo = _expr(mat, unreal.MaterialExpressionCustom, 2820, 1460)
    lava_wpo.set_editor_property("description", "Volcanic cooling-lava 3D crust displacement WPO")
    lava_wpo.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    wpo_inputs = []
    for input_name in (
        "AbsoluteWorld", "CenterCm", "RadiiCm", "Feather", "Strength",
        "WorldNormal", "IdxTex", "WtTex", "ControlUV", "SurfArr", "ReliefScaleCm",
    ):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        wpo_inputs.append(custom_input)
    lava_wpo.set_editor_property("inputs", wpo_inputs)
    lava_wpo.set_editor_property("code", f"""
if (Strength <= 0.001 || ReliefScaleCm <= 0.001) return float3(0, 0, 0);
float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm, 0.0))));
float2 SafeRadii = max(abs(RadiiCm), float2(1.0, 1.0));
float Dist = length(P.xy / SafeRadii);
float Edge = max(saturate(Feather), 0.0001);
float ActiveW = (1.0 - smoothstep(1.0 - Edge, 1.0, Dist)) * Strength;
if (ActiveW <= 0.001) return float3(0, 0, 0);

uint W, H;
IdxTex.GetDimensions(W, H);
int2 Hi = int2((int)W - 1, (int)H - 1);
// Bilinear 2x2 type-coverage gather matching TERRAIN_BLEND_GATHER_HLSL so WPO transitions
// smoothly across mixed terrain edges without texel-boundary steps.
float2 TC = ControlUV * float2(W, H) - 0.5;
int2 C0 = int2(floor(TC));
float2 CF = frac(TC);
float LavaGather = 0.0;
[unroll] for (int gy = 0; gy < 2; ++gy)
{{
    float wy = gy == 0 ? (1.0 - CF.y) : CF.y;
    [unroll] for (int gx = 0; gx < 2; ++gx)
    {{
        float w = wy * (gx == 0 ? (1.0 - CF.x) : CF.x);
        int2 CC = clamp(C0 + int2(gx, gy), int2(0, 0), Hi);
        float2 Idx = floor(IdxTex.Load(int3(CC, 0)).rg * 255.0 + 0.5);
        float Share = saturate(WtTex.Load(int3(CC, 0)).r);
        LavaGather += lerp(Idx.x == 25.0 ? 1.0 : 0.0, Idx.y == 25.0 ? 1.0 : 0.0, Share) * w;
    }}
}}
float LavaW = LavaGather * ActiveW;
float Mask = smoothstep(0.05, 0.45, LavaW);
if (Mask <= 0.001) return float3(0, 0, 0);

// Match volcanic_material.py macro anti-grid UV warp on PlanarXY.
float2 WP = P.xy * 0.00023 + float2(3.17, -7.41);
float2 WI = floor(WP), WF = frac(WP); WF = WF * WF * (3.0 - 2.0 * WF);
float4 WHx = frac(sin(float4(
    dot(WI, float2(127.1, 311.7)), dot(WI + float2(1, 0), float2(127.1, 311.7)),
    dot(WI + float2(0, 1), float2(127.1, 311.7)),
    dot(WI + float2(1, 1), float2(127.1, 311.7)))) * 43758.5453);
float4 WHy = frac(sin(float4(
    dot(WI, float2(269.5, 183.3)), dot(WI + float2(1, 0), float2(269.5, 183.3)),
    dot(WI + float2(0, 1), float2(269.5, 183.3)),
    dot(WI + float2(1, 1), float2(269.5, 183.3)))) * 43758.5453);
float2 Warp = float2(
    lerp(lerp(WHx.x, WHx.y, WF.x), lerp(WHx.z, WHx.w, WF.x), WF.y),
    lerp(lerp(WHy.x, WHy.y, WF.x), lerp(WHy.z, WHy.w, WF.x), WF.y)) - 0.5;
float2 WarpedXY = P.xy + Warp * 480.0;

float Scale = {lava_tile_scale:.9f};
float2 UvP = WarpedXY * Scale;
float2 UvX = P.yz * Scale;
float2 UvY = P.xz * Scale;

float2 AltP = UvP * 1.41; AltP = float2(0.7880 * AltP.x - 0.6157 * AltP.y, 0.6157 * AltP.x + 0.7880 * AltP.y) + float2(0.271, 0.419);
float2 AltX = UvX * 1.41; AltX = float2(0.7880 * AltX.x - 0.6157 * AltX.y, 0.6157 * AltX.x + 0.7880 * AltX.y) + float2(0.271, 0.419);
float2 AltY = UvY * 1.41; AltY = float2(0.7880 * AltY.x - 0.6157 * AltY.y, 0.6157 * AltY.x + 0.7880 * AltY.y) + float2(0.271, 0.419);

// Match volcanic_material.py anti-tile patch selector for VolcanicLava (-14.63, 6.29).
float2 Phase = float2(-14.63, 6.29);
float2 P1 = P.xy * 0.00031 + Phase;
float2 I1 = floor(P1), F1 = frac(P1); F1 = F1 * F1 * (3.0 - 2.0 * F1);
float4 H1 = frac(sin(float4(
    dot(I1, float2(127.1, 311.7)), dot(I1 + float2(1, 0), float2(127.1, 311.7)),
    dot(I1 + float2(0, 1), float2(127.1, 311.7)),
    dot(I1 + float2(1, 1), float2(127.1, 311.7)))) * 43758.5453);
float N1 = lerp(lerp(H1.x, H1.y, F1.x), lerp(H1.z, H1.w, F1.x), F1.y);
float2 P2 = P.xy * 0.00089 + Phase * 2.311 + float2(-5.7, 12.3);
float2 I2 = floor(P2), F2 = frac(P2); F2 = F2 * F2 * (3.0 - 2.0 * F2);
float4 H2 = frac(sin(float4(
    dot(I2, float2(269.5, 183.3)), dot(I2 + float2(1, 0), float2(269.5, 183.3)),
    dot(I2 + float2(0, 1), float2(269.5, 183.3)),
    dot(I2 + float2(1, 1), float2(269.5, 183.3)))) * 43758.5453);
float N2 = lerp(lerp(H2.x, H2.y, F2.x), lerp(H2.z, H2.w, F2.x), F2.y);
float TileSel = smoothstep(0.38, 0.62, N1 * 0.72 + N2 * 0.28);

float3 N = normalize(WorldNormal);
float3 TW = pow(abs(N), 4.0);
TW /= max(TW.x + TW.y + TW.z, 0.0001);
float WallW = saturate((1.0 - smoothstep(0.42, 0.76, abs(N.z))) * 0.86);
TW.xy *= WallW;
TW.z = 1.0 - TW.x - TW.y;

SamplerState VolcSampler = View.MaterialTextureBilinearWrapedSampler;
float HeightA = 0.0;
if (TileSel < 0.99)
{{
    float HP = Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(UvP, 1.0), 0).g;
    float HX = (TW.x > 0.01) ? Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(UvX, 1.0), 0).g : HP;
    float HY = (TW.y > 0.01) ? Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(UvY, 1.0), 0).g : HP;
    HeightA = HP * TW.z + HX * TW.x + HY * TW.y;
}}
float HeightB = HeightA;
if (TileSel > 0.01)
{{
    float AHP = Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(AltP, 1.0), 0).g;
    float AHX = (TW.x > 0.01) ? Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(AltX, 1.0), 0).g : AHP;
    float AHY = (TW.y > 0.01) ? Texture2DArraySampleLevel(SurfArr, VolcSampler, float3(AltY, 1.0), 0).g : AHP;
    HeightB = AHP * TW.z + AHX * TW.x + AHY * TW.y;
}}

float Height = lerp(HeightA, HeightB, TileSel);
// Flat-bottomed recessed pool (Height <= 0.16 at -24 cm) with steep charred basalt walls
// rising across 0.16..0.42 up to the solid basalt crust plateau at +4 cm so feet never sink.
float ReliefCm = lerp(-0.85, 0.15, smoothstep(0.16, 0.42, Height)) * ReliefScaleCm;
return N * (ReliefCm * Mask);
""")
    MEL.connect_material_expressions(absolute_world, "", lava_wpo, "AbsoluteWorld")
    MEL.connect_material_expressions(mask_center_xy, "", lava_wpo, "CenterCm")
    MEL.connect_material_expressions(mask_radii_xy, "", lava_wpo, "RadiiCm")
    MEL.connect_material_expressions(mask_feather, "", lava_wpo, "Feather")
    MEL.connect_material_expressions(strength, "", lava_wpo, "Strength")
    MEL.connect_material_expressions(volcanic_vertex_normal, "", lava_wpo, "WorldNormal")
    MEL.connect_material_expressions(cidx_obj, "", lava_wpo, "IdxTex")
    MEL.connect_material_expressions(cwt_obj, "", lava_wpo, "WtTex")
    MEL.connect_material_expressions(cadd, "", lava_wpo, "ControlUV")
    MEL.connect_material_expressions(surface_arr, "", lava_wpo, "SurfArr")
    MEL.connect_material_expressions(lava_relief_cm, "", lava_wpo, "ReliefScaleCm")

    return (ground, bedrock_mask, bedrock_normal, bedrock_surface, volcanic_emissive,
            volcanic_dry_specular, volcanic_snow_retention, active, lava_wpo)
