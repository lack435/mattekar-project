"""Runtime-buffer inputs of the terrain splat's surface response (stages of
import_assets_terrain.build_splat_array_material, moved verbatim): the baked sky-coverage gate
(SkyOpen) and the snow-depth window with the P5 Ultra snow height it drives."""
import unreal
from import_assets_materials import RUNTIME_CONTENT_ROOT, _coverage_default_texture, _expr


def build_sky_open(mat, tools, wmask, from_asset):
    """Add the sky-coverage gate to mat and return its SkyOpen expression (1 = open sky)."""
    MEL = unreal.MaterialEditingLibrary

    # ADR 0016 P1: baked sky-coverage gate. Sample the per-landblock coverage SDF (R = roof footprint,
    # 0.5 at the roof edge, >0.5 covered) and derive SkyOpen = 1 - smoothstep(0.35, 0.65, R). Coverage has
    # its OWN block->UV mapping (CoverageScale/Offset), NOT the control's padded one -- the two blobs pad
    # differently (control fills a missing neighbour with its own edge, coverage with 'open'). The default
    # Coverage texture is black (R=0) and CoverageScale defaults to 0 -> UV 0 -> the black texel -> SkyOpen=1,
    # so terrain with no coverage plane (imported region, unroofed streamed blocks) wets exactly as pre-P1.
    cov_scale = _expr(mat, unreal.MaterialExpressionVectorParameter, 60, 320)
    cov_scale.set_editor_property("parameter_name", "CoverageScale")
    cov_scale.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    cov_off = _expr(mat, unreal.MaterialExpressionVectorParameter, 60, 460)
    cov_off.set_editor_property("parameter_name", "CoverageOffset")
    cov_off.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    cov_scale_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 220, 320)
    cov_scale_xy.set_editor_property("r", True); cov_scale_xy.set_editor_property("g", True)
    cov_scale_xy.set_editor_property("b", False); cov_scale_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(cov_scale, "", cov_scale_xy, "")
    cov_off_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 220, 460)
    cov_off_xy.set_editor_property("r", True); cov_off_xy.set_editor_property("g", True)
    cov_off_xy.set_editor_property("b", False); cov_off_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(cov_off, "", cov_off_xy, "")
    cov_mul = _expr(mat, unreal.MaterialExpressionMultiply, 360, 360)
    MEL.connect_material_expressions(wmask, "", cov_mul, "A")
    MEL.connect_material_expressions(cov_scale_xy, "", cov_mul, "B")
    cov_add = _expr(mat, unreal.MaterialExpressionAdd, 460, 360)
    MEL.connect_material_expressions(cov_mul, "", cov_add, "A")
    MEL.connect_material_expressions(cov_off_xy, "", cov_add, "B")
    cov_uv = _expr(mat, unreal.MaterialExpressionClamp, 540, 360)
    MEL.connect_material_expressions(cov_add, "", cov_uv, "")
    cov = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 620, 440)
    cov.set_editor_property("parameter_name", "Coverage")
    cov.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    cov.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    cov.set_editor_property("sampler_source", from_asset)
    MEL.connect_material_expressions(cov_uv, "", cov, "UVs")
    covered = _expr(mat, unreal.MaterialExpressionSmoothStep, 780, 440)
    cov_lo = _expr(mat, unreal.MaterialExpressionConstant, 700, 520); cov_lo.set_editor_property("r", 0.35)
    cov_hi = _expr(mat, unreal.MaterialExpressionConstant, 700, 560); cov_hi.set_editor_property("r", 0.65)
    MEL.connect_material_expressions(cov_lo, "", covered, "Min")
    MEL.connect_material_expressions(cov_hi, "", covered, "Max")
    MEL.connect_material_expressions(cov, "R", covered, "Value")
    skyopen = _expr(mat, unreal.MaterialExpressionOneMinus, 900, 440)
    MEL.connect_material_expressions(covered, "", skyopen, "")
    return skyopen


def build_snow_depth(mat, tools, wmask):
    """Add the snow-depth window and the P5 snow height roots to mat; return the snow depth."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty

    # P4 absolute-world snow-depth window. The runtime binds the current ping-pong R16F target and
    # mapping to every terrain MID. Defaults are a black texture and zero scale, so an older runtime
    # or missing accumulation asset is exactly snow-free. Explicit UV validity prevents clamp-smearing
    # the window's edge onto terrain in the wider streamed ring.
    snow_scale = _expr(mat, unreal.MaterialExpressionVectorParameter, 620, 650)
    snow_scale.set_editor_property("parameter_name", "SnowBufferScale")
    snow_offset = _expr(mat, unreal.MaterialExpressionVectorParameter, 620, 730)
    snow_offset.set_editor_property("parameter_name", "SnowBufferOffset")
    snow_scale_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 780, 650)
    snow_scale_xy.set_editor_property("r", True); snow_scale_xy.set_editor_property("g", True)
    snow_scale_xy.set_editor_property("b", False); snow_scale_xy.set_editor_property("a", False)
    snow_offset_xy = _expr(mat, unreal.MaterialExpressionComponentMask, 780, 730)
    snow_offset_xy.set_editor_property("r", True); snow_offset_xy.set_editor_property("g", True)
    snow_offset_xy.set_editor_property("b", False); snow_offset_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(snow_scale, "", snow_scale_xy, "")
    MEL.connect_material_expressions(snow_offset, "", snow_offset_xy, "")
    snow_mul = _expr(mat, unreal.MaterialExpressionMultiply, 920, 660)
    MEL.connect_material_expressions(wmask, "", snow_mul, "A")
    MEL.connect_material_expressions(snow_scale_xy, "", snow_mul, "B")
    snow_uv = _expr(mat, unreal.MaterialExpressionAdd, 1040, 680)
    MEL.connect_material_expressions(snow_mul, "", snow_uv, "A")
    MEL.connect_material_expressions(snow_offset_xy, "", snow_uv, "B")
    snow_sample = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 1180, 650)
    snow_sample.set_editor_property("parameter_name", "SnowDepthBuffer")
    snow_sample.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    snow_sample.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    MEL.connect_material_expressions(snow_uv, "", snow_sample, "UVs")
    snow_valid = _expr(mat, unreal.MaterialExpressionCustom, 1180, 800)
    snow_valid.set_editor_property("description", "Snow buffer UV bounds")
    snow_valid.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    snow_uv_input = unreal.CustomInput(); snow_uv_input.set_editor_property("input_name", "UV")
    snow_valid.set_editor_property("inputs", [snow_uv_input])
    snow_valid.set_editor_property("code",
        "return step(0.0, UV.x)*step(UV.x, 1.0)*step(0.0, UV.y)*step(UV.y, 1.0);")
    MEL.connect_material_expressions(snow_uv, "", snow_valid, "UV")
    snow_depth = _expr(mat, unreal.MaterialExpressionMultiply, 1320, 700)
    MEL.connect_material_expressions(snow_sample, "R", snow_depth, "A")
    MEL.connect_material_expressions(snow_valid, "", snow_depth, "B")

    # P5 Ultra terrain height. The authored scale is 12 cm, with 48 cm of Nanite displacement range
    # reserved for live tuning. The Nanite switch keeps the vertex WPO fallback out of Nanite passes
    # so height is never applied twice. The explicit mip-level sample is legal in vertex stages.
    snow_vertex_sample = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 1180, 920)
    snow_vertex_sample.set_editor_property("parameter_name", "SnowDepthBuffer")
    snow_vertex_sample.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
    snow_vertex_sample.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    snow_vertex_sample.set_editor_property("mip_value_mode",
                                           unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
    MEL.connect_material_expressions(snow_uv, "", snow_vertex_sample, "UVs")
    vertex_mip_zero = _expr(mat, unreal.MaterialExpressionConstant, 1040, 980)
    MEL.connect_material_expressions(vertex_mip_zero, "", snow_vertex_sample, "MipValue")

    # The visible track is narrower than the displaced mesh's reliable sampling footprint. Erode
    # height with a 3x3 minimum neighborhood two Ultra texels away (1.5 m). The stored/visible trail
    # stays authored-width, while historical tracks provide a geometry-safe corridor around legs.
    snow_vertex_depth = snow_vertex_sample
    ultra_snow_resolution = 256 * 9
    vertex_texel_offset = 2.0 / float(ultra_snow_resolution)
    for tap_index, (tap_x, tap_y) in enumerate(((-1, -1), (0, -1), (1, -1),
                                                (-1, 0),            (1, 0),
                                                (-1, 1),  (0, 1),  (1, 1))):
        tap_offset = _expr(mat, unreal.MaterialExpressionConstant2Vector,
                           1080, 1040 + tap_index * 34)
        tap_offset.set_editor_property("r", tap_x * vertex_texel_offset)
        tap_offset.set_editor_property("g", tap_y * vertex_texel_offset)
        tap_uv = _expr(mat, unreal.MaterialExpressionAdd, 1200, 1040 + tap_index * 34)
        MEL.connect_material_expressions(snow_uv, "", tap_uv, "A")
        MEL.connect_material_expressions(tap_offset, "", tap_uv, "B")
        tap_sample = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D,
                           1340, 1040 + tap_index * 70)
        tap_sample.set_editor_property("parameter_name", "SnowDepthBuffer")
        tap_sample.set_editor_property("texture", unreal.load_asset(_coverage_default_texture(tools)))
        tap_sample.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        tap_sample.set_editor_property("mip_value_mode", unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
        MEL.connect_material_expressions(tap_uv, "", tap_sample, "UVs")
        MEL.connect_material_expressions(vertex_mip_zero, "", tap_sample, "MipValue")
        min_depth = _expr(mat, unreal.MaterialExpressionMin, 1500, 1040 + tap_index * 52)
        MEL.connect_material_expressions(snow_vertex_depth, "R" if tap_index == 0 else "",
                                         min_depth, "A")
        MEL.connect_material_expressions(tap_sample, "R", min_depth, "B")
        snow_vertex_depth = min_depth
    snow_displacement_gate = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1380, 920)
    snow_displacement_gate.set_editor_property("collection", unreal.load_asset(
        f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather"))
    snow_displacement_gate.set_editor_property("parameter_name", "SnowDisplacement")
    snow_wind_vertex = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1380, 1000)
    snow_wind_vertex.set_editor_property("collection", unreal.load_asset(
        f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather"))
    snow_wind_vertex.set_editor_property("parameter_name", "Wind")
    snow_player_carve = _expr(mat, unreal.MaterialExpressionCollectionParameter, 1380, 1040)
    snow_player_carve.set_editor_property("collection", unreal.load_asset(
        f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather"))
    snow_player_carve.set_editor_property("parameter_name", "PlayerSnowCarve")
    terrain_normal = _expr(mat, unreal.MaterialExpressionVertexNormalWS, 1380, 1080)
    terrain_normal_z = _expr(mat, unreal.MaterialExpressionComponentMask, 1540, 1080)
    terrain_normal_z.set_editor_property("r", False); terrain_normal_z.set_editor_property("g", False)
    terrain_normal_z.set_editor_property("b", True); terrain_normal_z.set_editor_property("a", False)
    MEL.connect_material_expressions(terrain_normal, "", terrain_normal_z, "")
    snow_height = _expr(mat, unreal.MaterialExpressionCustom, 1740, 900)
    snow_height.set_editor_property("description", "Ultra world-anchored snow drift height")
    snow_height.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    height_inputs = []
    for input_name in ("AbsXY", "Depth", "Valid", "Wind", "NormalZ", "Enabled", "PlayerCarve"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        height_inputs.append(custom_input)
    snow_height.set_editor_property("inputs", height_inputs)
    snow_height.set_editor_property("code", """
float2 W = Wind.xy;
W = dot(W, W) > 0.0001 ? normalize(W) : normalize(float2(0.83, 0.55));
float2 C = float2(-W.y, W.x);
float U = dot(AbsXY, W);
float V = dot(AbsXY, C);
float LongDrift = 0.5 + 0.5 * sin(U * 0.00055 + sin(V * 0.0017) * 1.15);
float CrossDrift = 0.5 + 0.5 * sin(V * 0.00105 + U * 0.00019);
float Fine = 0.5 + 0.5 * sin(dot(AbsXY, float2(0.0037, -0.0029)) + sin(U * 0.0008));
float D = saturate(Depth / 0.22);
float Field = saturate(LongDrift * 0.52 + CrossDrift * 0.30 + Fine * 0.18);
float Threshold = lerp(0.82, 0.36, D);
float Bank = smoothstep(Threshold - 0.10, 1.02, Field) * D;
float Slope = smoothstep(0.35, 0.90, NormalZ);
float PlayerDistance = distance(AbsXY, PlayerCarve.xy);
float PlayerCut = (1.0 - smoothstep(PlayerCarve.z * 0.35, PlayerCarve.z, PlayerDistance)) *
                  step(0.5, PlayerCarve.w);
return Bank * Slope * Valid * clamp(Enabled, 0.0, 10.0) * (1.0 - PlayerCut);
""")
    MEL.connect_material_expressions(wmask, "", snow_height, "AbsXY")
    MEL.connect_material_expressions(snow_vertex_depth, "", snow_height, "Depth")
    MEL.connect_material_expressions(snow_valid, "", snow_height, "Valid")
    MEL.connect_material_expressions(snow_wind_vertex, "", snow_height, "Wind")
    MEL.connect_material_expressions(terrain_normal_z, "", snow_height, "NormalZ")
    MEL.connect_material_expressions(snow_displacement_gate, "", snow_height, "Enabled")
    MEL.connect_material_expressions(snow_player_carve, "", snow_height, "PlayerCarve")
    snow_height_cm = _expr(mat, unreal.MaterialExpressionMultiply, 1940, 980)
    MEL.connect_material_expressions(snow_height, "", snow_height_cm, "A")
    snow_height_scale = _expr(mat, unreal.MaterialExpressionConstant, 1780, 1100)
    snow_height_scale.set_editor_property("r", 12.0)
    MEL.connect_material_expressions(snow_height_scale, "", snow_height_cm, "B")
    snow_wpo = _expr(mat, unreal.MaterialExpressionMultiply, 2100, 1040)
    MEL.connect_material_expressions(terrain_normal, "", snow_wpo, "A")
    MEL.connect_material_expressions(snow_height_cm, "", snow_wpo, "B")
    nanite_switch = _expr(mat, unreal.MaterialExpressionNaniteReplace, 2280, 1020)
    MEL.connect_material_expressions(snow_wpo, "", nanite_switch, "Default")
    MEL.connect_material_expressions(_expr(mat, unreal.MaterialExpressionConstant3Vector,
                                           2100, 1180), "", nanite_switch, "Nanite")
    MEL.connect_material_property(nanite_switch, "", MP.MP_WORLD_POSITION_OFFSET)
    if not unreal.AcSurfaceMaterialGeneratorLibrary.connect_snow_displacement(
            mat, snow_height, 48.0):
        raise RuntimeError("failed to connect the hidden Nanite displacement material root")

    # Authored terrain never moves. P5 height belongs exclusively to M_AcSnowShell; retaining these
    # zero roots makes the ownership explicit and prevents raised stone if this master is reused.
    base_wpo_zero = _expr(mat, unreal.MaterialExpressionConstant3Vector, 2320, 1180)
    MEL.connect_material_property(base_wpo_zero, "", MP.MP_WORLD_POSITION_OFFSET)
    base_displacement_zero = _expr(mat, unreal.MaterialExpressionConstant, 2320, 1240)
    if not unreal.AcSurfaceMaterialGeneratorLibrary.connect_snow_displacement(
            mat, base_displacement_zero, 0.0):
        raise RuntimeError("failed to clear base-terrain displacement root")
    return snow_depth
