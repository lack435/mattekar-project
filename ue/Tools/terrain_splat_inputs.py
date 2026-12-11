"""Terrain array coordinates, type samples, and blend weights for the splat material."""

from collections.abc import Callable
from typing import NamedTuple

import unreal

import precision_field
from import_assets_materials import TerrainBaker_RoadType, _expr


# Custom-node HLSL for the terrain type-blend gather (see the block comment at its use site in
# build_splat_layers). Inputs: IdxTex / WtTex (Texture2D objects: idx.RG = the two strongest
# slice ids as bytes, wt.R = the weaker one's share), UV = control UV (unclamped; texel indices are
# clamped here). Loops are fixed-trip and guarded so the compiler can unroll them.
TERRAIN_BLEND_GATHER_HLSL = """
uint W, H;
IdxTex.GetDimensions(W, H);
float2 P = UV * float2(W, H) - 0.5;
float2 F = floor(P);
float2 T = saturate(P - F);
int2 I0 = int2(F);
int2 Hi = int2((int)W - 1, (int)H - 1);
float Ty[8];
float Wg[8];
int N = 0;
[unroll] for (int j = 0; j < 2; ++j)
{
    [unroll] for (int i = 0; i < 2; ++i)
    {
        int2 C = clamp(I0 + int2(i, j), int2(0, 0), Hi);
        float2 Idx = floor(IdxTex.Load(int3(C, 0)).rg * 255.0 + 0.5);
        float Share = saturate(WtTex.Load(int3(C, 0)).r);
        float B = (i == 1 ? T.x : 1.0 - T.x) * (j == 1 ? T.y : 1.0 - T.y);
        float Tt[2] = { Idx.x, Idx.y };
        float Ww[2] = { B * (1.0 - Share), B * Share };
        [unroll] for (int k = 0; k < 2; ++k)
        {
            bool Found = false;
            [unroll] for (int n = 0; n < 8; ++n)
            {
                if (n < N && Ty[n] == Tt[k]) { Wg[n] += Ww[k]; Found = true; }
            }
            if (!Found && N < 8) { Ty[N] = Tt[k]; Wg[N] = Ww[k]; ++N; }
        }
    }
}
float TA = Ty[0], WA = -1.0, TB = Ty[0], WB = -1.0;
[unroll] for (int m = 0; m < 8; ++m)
{
    if (m < N)
    {
        if (Wg[m] > WA) { TB = TA; WB = WA; TA = Ty[m]; WA = Wg[m]; }
        else if (Wg[m] > WB) { TB = Ty[m]; WB = Wg[m]; }
    }
}
WB = max(WB, 0.0);
float Lo = min(TA, TB);
float HiT = max(TA, TB);
float WHi = (TA < TB) ? WB : WA;
float Sum = WA + WB;
float ShareHi = (Sum > 1e-6 && HiT != Lo) ? saturate(WHi / Sum) : 0.0;
return float4(Lo, HiT, ShareHi, 0.0);
"""


class SplatLayers(NamedTuple):
    absolute_world: unreal.MaterialExpression
    wmask: unreal.MaterialExpression
    from_asset: unreal.SamplerSourceMode
    cadd: unreal.MaterialExpression
    cscale_xy: unreal.MaterialExpression
    cidx_obj: unreal.MaterialExpression
    cwt_obj: unreal.MaterialExpression
    base_idx: unreal.MaterialExpression
    over_idx: unreal.MaterialExpression
    wt_r: unreal.MaterialExpression
    wt_g: unreal.MaterialExpression
    over_w: unreal.MaterialExpression
    base_s: unreal.MaterialExpression
    over_s: unreal.MaterialExpression
    ground: unreal.MaterialExpression
    blend_road: Callable[[unreal.MaterialExpression],
                         tuple[unreal.MaterialExpression, unreal.MaterialExpression]]


def build_splat_layers(mat, array_asset, idx_default, wt_default, mpc_obj):
    MEL = unreal.MaterialEditingLibrary
    # Absolute world position: the WorldPosition node is origin-RELATIVE under world-origin rebasing,
    # so precision_field adds the rebasing offset back in the large-world type. Everything downstream
    # (tile UVs + control UVs) keys off this, making the material rebase-invariant. Custom nodes read
    # its float form for metre-scale fields and the exact LWC form for fine detail (#3975).
    absolute_world = precision_field.add_world_position_cm(
        lambda cls, ex, ey: _expr(mat, cls, ex, ey), mpc_obj, -1350, -420)
    wmask = _expr(mat, unreal.MaterialExpressionComponentMask, -1350, -200)  # absolute world XY (cm)
    wmask.set_editor_property("r", True); wmask.set_editor_property("g", True)
    wmask.set_editor_property("b", False); wmask.set_editor_property("a", False)
    MEL.connect_material_expressions(absolute_world, "", wmask, "")

    # World-space tiling UVs: worldXY * TileScale.
    tile = _expr(mat, unreal.MaterialExpressionScalarParameter, -1350, -60)
    tile.set_editor_property("parameter_name", "TileScale")
    # AC ground truth: every terrain type has TexTiling=2 repeats per 24m cell (verified via
    # `datpipe terrain-tiling`) = 1 repeat / 12 m = 1/1200 cm. The old 0.0016 (6.25 m) tiled ~2x too
    # often linearly (~4x by area), shrinking texture features and making blend edges read busier.
    tile.set_editor_property("default_value", 1.0 / 1200.0)
    uv = _expr(mat, unreal.MaterialExpressionMultiply, -1180, -200)
    MEL.connect_material_expressions(wmask, "", uv, "A")
    MEL.connect_material_expressions(tile, "", uv, "B")

    # Control UV = worldXY * ControlScale.xy + ControlOffset.xy. One continuous region control texture is
    # sampled by WORLD position (the subsystem sets ControlScale/Offset to map the exported region's world
    # box to 0..1), so there are no per-block texture edges and thus no block seams.
    cscale = _expr(mat, unreal.MaterialExpressionVectorParameter, -1180, 0)
    cscale.set_editor_property("parameter_name", "ControlScale")
    cscale.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 0.0, 0.0))
    coff = _expr(mat, unreal.MaterialExpressionVectorParameter, -1180, 140)
    coff.set_editor_property("parameter_name", "ControlOffset")
    coff.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    cscale_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -1020, 0)
    cscale_xy.set_editor_property("r", True); cscale_xy.set_editor_property("g", True)
    cscale_xy.set_editor_property("b", False); cscale_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(cscale, "", cscale_xy, "")
    coff_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -1020, 140)
    coff_xy.set_editor_property("r", True); coff_xy.set_editor_property("g", True)
    coff_xy.set_editor_property("b", False); coff_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(coff, "", coff_xy, "")
    cmul = _expr(mat, unreal.MaterialExpressionMultiply, -860, 60)
    MEL.connect_material_expressions(wmask, "", cmul, "A")
    MEL.connect_material_expressions(cscale_xy, "", cmul, "B")
    cadd = _expr(mat, unreal.MaterialExpressionAdd, -720, 60)
    MEL.connect_material_expressions(cmul, "", cadd, "A")
    MEL.connect_material_expressions(coff_xy, "", cadd, "B")
    # Clamp control UV to 0..1 so sampling never leaves the region box (avoids wrap at the outer edge);
    # combined with FromTextureAsset sampling this is our clamp without relying on a bilinear group sampler.
    cuv = _expr(mat, unreal.MaterialExpressionClamp, -640, 60)
    MEL.connect_material_expressions(cadd, "", cuv, "")

    # Type-blend decode (issue #1102). The bake stores per texel the two strongest types (idx.RG,
    # exact bytes) and the WEAKER one's share (wt.R, so always <= 0.5): everything above a half is
    # expressed by SWAPPING the two indices. Sampling idx point + wt bilinear therefore rendered every
    # transition as two half-ramps joined by an index swap on a control-texel (1.5 m) boundary, and the
    # contrast threshold below parked the visible edge exactly on that swap -- so every type blend
    # read as a nearest-neighbour staircase ("Minecraft" edges). Roads never swap (fixed slice, own
    # bilinear weight), which is why only they blended cleanly. The gather node reads the 2x2 texel
    # neighbourhood with Load (no sampler state involved), accumulates a per-TYPE weight using the
    # bilinear footprint (an exact manual bilinear of the type coverage, so a swap between texels is
    # invisible), keeps the two strongest, and orders them CANONICALLY by slice id: the pair can only
    # change where a third type overtakes, never inside a two-type transition. Output R = base slice,
    # G = overlay slice, B = overlay share over the FULL 0..1 range. contrast_weight below is
    # continuous under a base/overlay swap (thr mirrors with the sign of the contrast), so the tuned
    # S/Range constants keep their meaning. Texture OBJECT parameters share the ControlIdx/ControlWt
    # names with the road taps, so the runtime MID binding and pin_runtime_texture_defaults are unchanged.
    from_asset = unreal.SamplerSourceMode.SSM_FROM_TEXTURE_ASSET
    cidx_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, -720, 190)
    cidx_obj.set_editor_property("parameter_name", "ControlIdx")
    cidx_obj.set_editor_property("texture", unreal.load_asset(idx_default))
    cwt_obj = _expr(mat, unreal.MaterialExpressionTextureObjectParameter, -720, 260)
    cwt_obj.set_editor_property("parameter_name", "ControlWt")
    cwt_obj.set_editor_property("texture", unreal.load_asset(wt_default))
    gather = _expr(mat, unreal.MaterialExpressionCustom, -560, 250)
    gather.set_editor_property("description", "Terrain type-blend gather (manual bilinear, canonical pair)")
    gather.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    gather_inputs = []
    for input_name in ("IdxTex", "WtTex", "UV"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        gather_inputs.append(custom_input)
    gather.set_editor_property("inputs", gather_inputs)
    gather.set_editor_property("code", TERRAIN_BLEND_GATHER_HLSL)
    MEL.connect_material_expressions(cidx_obj, "", gather, "IdxTex")
    MEL.connect_material_expressions(cwt_obj, "", gather, "WtTex")
    MEL.connect_material_expressions(cadd, "", gather, "UV")

    def gather_channel(r, g, b, y):
        m = _expr(mat, unreal.MaterialExpressionComponentMask, -400, y)
        m.set_editor_property("r", r); m.set_editor_property("g", g)
        m.set_editor_property("b", b); m.set_editor_property("a", False)
        MEL.connect_material_expressions(gather, "", m, "")
        return m

    base_idx = gather_channel(True, False, False, 190)   # exact integer slice (rounded in HLSL)
    over_idx = gather_channel(False, True, False, 250)
    wt_r = gather_channel(False, False, True, 310)       # overlay share, 0..1, bilinear-continuous
    # Weight control map (bilinear): G = road coverage (R, the type share, is decoded by the gather
    # above). Sampled with a 4-tap rotated-grid blur (+-0.5 control texel diagonals) to WIDEN the road
    # ramp: the control map quantizes AC's wide authored-mask gradients to control res, and the widened
    # ramp is what lets the noise-modulated threshold below dissolve the edge over a natural distance
    # instead of a texel-tight line. ControlTexel = (1/w, 1/h) of the bound wt texture, set per-MID by
    # the runtime (region MID in AcAssetLibrary::GetTerrainMID, per-landblock MIDs in AcWorldStreamer);
    # the (0,0) default collapses all taps to the center = plain bilinear, so a stale MID just loses the
    # widening, nothing breaks. Each tap re-clamps its offset UV so the blur never wraps at the border.
    ctexel = _expr(mat, unreal.MaterialExpressionVectorParameter, -720, 380)
    ctexel.set_editor_property("parameter_name", "ControlTexel")
    ctexel.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    ctexel_xy = _expr(mat, unreal.MaterialExpressionComponentMask, -640, 380)
    ctexel_xy.set_editor_property("r", True); ctexel_xy.set_editor_property("g", True)
    ctexel_xy.set_editor_property("b", False); ctexel_xy.set_editor_property("a", False)
    MEL.connect_material_expressions(ctexel, "", ctexel_xy, "")
    wt_taps = []
    for i, (sx, sy) in enumerate(((0.5, 0.5), (0.5, -0.5), (-0.5, 0.5), (-0.5, -0.5))):
        corner = _expr(mat, unreal.MaterialExpressionConstant2Vector, -640, 440 + i * 40)
        corner.set_editor_property("r", sx); corner.set_editor_property("g", sy)
        off = _expr(mat, unreal.MaterialExpressionMultiply, -560, 440 + i * 40)
        MEL.connect_material_expressions(ctexel_xy, "", off, "A")
        MEL.connect_material_expressions(corner, "", off, "B")
        tuv = _expr(mat, unreal.MaterialExpressionAdd, -480, 440 + i * 40)
        MEL.connect_material_expressions(cadd, "", tuv, "A")
        MEL.connect_material_expressions(off, "", tuv, "B")
        tuvc = _expr(mat, unreal.MaterialExpressionClamp, -420, 440 + i * 40)
        MEL.connect_material_expressions(tuv, "", tuvc, "")
        tap = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -360, 420 + i * 90)
        tap.set_editor_property("parameter_name", "ControlWt")   # all taps share the one MID parameter
        tap.set_editor_property("texture", unreal.load_asset(wt_default))
        tap.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        tap.set_editor_property("sampler_source", from_asset)
        MEL.connect_material_expressions(tuvc, "", tap, "UVs")
        wt_taps.append(tap)
    s01 = _expr(mat, unreal.MaterialExpressionAdd, -220, 440)
    MEL.connect_material_expressions(wt_taps[0], "RGB", s01, "A")
    MEL.connect_material_expressions(wt_taps[1], "RGB", s01, "B")
    s23 = _expr(mat, unreal.MaterialExpressionAdd, -220, 520)
    MEL.connect_material_expressions(wt_taps[2], "RGB", s23, "A")
    MEL.connect_material_expressions(wt_taps[3], "RGB", s23, "B")
    ssum = _expr(mat, unreal.MaterialExpressionAdd, -140, 480)
    MEL.connect_material_expressions(s01, "", ssum, "A")
    MEL.connect_material_expressions(s23, "", ssum, "B")
    quarter = _expr(mat, unreal.MaterialExpressionConstant, -140, 540); quarter.set_editor_property("r", 0.25)
    cwt = _expr(mat, unreal.MaterialExpressionMultiply, -60, 480)  # blurred wt (RGB vector)
    MEL.connect_material_expressions(ssum, "", cwt, "A")
    MEL.connect_material_expressions(quarter, "", cwt, "B")
    wt_g = _expr(mat, unreal.MaterialExpressionComponentMask, 20, 520)
    wt_g.set_editor_property("r", False); wt_g.set_editor_property("g", True)
    wt_g.set_editor_property("b", False); wt_g.set_editor_property("a", False)
    MEL.connect_material_expressions(cwt, "", wt_g, "")

    road_idx = _expr(mat, unreal.MaterialExpressionConstant, -760, 300)
    road_idx.set_editor_property("r", float(TerrainBaker_RoadType))  # road = type 0x20
    snow_idx = _expr(mat, unreal.MaterialExpressionConstant, -760, 360)
    snow_idx.set_editor_property("r", 2.0)

    def array_sample(slice_expr, y):
        # sample the terrain Texture2DArray at float3(worldUV, slice)
        uvw = _expr(mat, unreal.MaterialExpressionAppendVector, -560, y)
        MEL.connect_material_expressions(uv, "", uvw, "A")
        MEL.connect_material_expressions(slice_expr, "", uvw, "B")
        s = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2DArray, -380, y)
        s.set_editor_property("parameter_name", "TerrainArray")
        s.set_editor_property("texture", array_asset)
        MEL.connect_material_expressions(uvw, "", s, "UVs")
        return s

    base_s = array_sample(base_idx, -300)
    over_s = array_sample(over_idx, 0)
    road_s = array_sample(road_idx, 300)
    snow_s = array_sample(snow_idx, 420)

    # Contrast-noise-modulated blend edges: AC's transitions come from noisy hand-authored per-cell
    # alpha masks (sub-0.1m organic speckle), while the control wt is a clean ramp quantized at
    # control-map res -- a plain lerp reads as a hard/clinical edge that makes decades-old imperfect
    # terrain painting far more noticeable than in acclient. Threshold the (blur-widened) ramp
    # against the LUMINANCE CONTRAST between the incoming and outgoing layers:
    #   thr = (lum_in - lum_out) * BlendNoiseRange + 0.5      (roads: - RoadWidenBias)
    #   w'  = smoothstep(thr - S, thr + S, w),  S = max(BlendSoftness, 1e-3)
    # Bright detail of the RECEDING layer resists (grass strands overhang road stone, like AC);
    # using the contrast (not one layer's absolute luminance) keeps the midpoint centered for any
    # texture pair -- absolute-luminance thresholding made near-uniform incoming textures (road
    # stone) produce NO speckle and a NARROWER, harsher edge than the plain lerp it replaced.
    # Luminances go through sqrt: samples are LINEAR here (sRGB textures via a Color sampler), and
    # the offline tuning against TerrainBaker.Bake ground truth (landblock 0xA9B4, 12m tiling) was
    # done in perceptual space -- sqrt is the cheap perceptual approximation that keeps those tuned
    # constants (S=0.45, Range=0.9, RoadBias=0.10) meaningful. The max() guard exists because
    # SmoothStep with two distinct non-constant inputs compiles to raw HLSL smoothstep, which is
    # 0/0 = NaN when Min==Max at runtime (BlendSoftness=0 would render NaN-black terrain).
    n_soft = _expr(mat, unreal.MaterialExpressionScalarParameter, -560, 660)
    n_soft.set_editor_property("parameter_name", "BlendSoftness")
    n_soft.set_editor_property("default_value", 0.45)
    n_range = _expr(mat, unreal.MaterialExpressionScalarParameter, -560, 740)
    n_range.set_editor_property("parameter_name", "BlendNoiseRange")
    n_range.set_editor_property("default_value", 0.9)
    r_bias = _expr(mat, unreal.MaterialExpressionScalarParameter, -560, 820)
    r_bias.set_editor_property("parameter_name", "RoadWidenBias")
    r_bias.set_editor_property("default_value", 0.10)
    eps = _expr(mat, unreal.MaterialExpressionConstant, -460, 660); eps.set_editor_property("r", 0.001)
    s_safe = _expr(mat, unreal.MaterialExpressionMax, -380, 660)
    MEL.connect_material_expressions(n_soft, "", s_safe, "A")
    MEL.connect_material_expressions(eps, "", s_safe, "B")

    third = _expr(mat, unreal.MaterialExpressionConstant3Vector, -460, 740)
    third.set_editor_property("constant", unreal.LinearColor(0.3333, 0.3334, 0.3333, 0.0))
    half = _expr(mat, unreal.MaterialExpressionConstant, -460, 820); half.set_editor_property("r", 0.5)

    def lum(sample_expr, out_pin, y):
        # sqrt(dot(rgb, 1/3)): flat average -> perceptual-ish scalar (see block comment)
        dp = _expr(mat, unreal.MaterialExpressionDotProduct, -300, y)
        MEL.connect_material_expressions(sample_expr, out_pin, dp, "A")
        MEL.connect_material_expressions(third, "", dp, "B")
        sq = _expr(mat, unreal.MaterialExpressionSquareRoot, -220, y)
        MEL.connect_material_expressions(dp, "", sq, "")
        return sq

    def contrast_weight(lum_in, lum_out, weight_expr, y, bias_expr=None, normalize=False):
        # w' = smoothstep(thr - S, thr + S, w), thr = (lum_in - lum_out)*Range + 0.5 [- bias]
        # normalize=True additionally rescales w' to hit 0 and 1 exactly at w = 0 / 1 (see below);
        # the road path keeps the un-normalised, signed-off edge.
        diff = _expr(mat, unreal.MaterialExpressionSubtract, -140, y)
        MEL.connect_material_expressions(lum_in, "", diff, "A")
        MEL.connect_material_expressions(lum_out, "", diff, "B")
        scaled = _expr(mat, unreal.MaterialExpressionMultiply, -60, y)
        MEL.connect_material_expressions(diff, "", scaled, "A")
        MEL.connect_material_expressions(n_range, "", scaled, "B")
        thr = _expr(mat, unreal.MaterialExpressionAdd, 20, y)
        MEL.connect_material_expressions(scaled, "", thr, "A")
        MEL.connect_material_expressions(half, "", thr, "B")
        if bias_expr is not None:
            thr2 = _expr(mat, unreal.MaterialExpressionSubtract, 100, y)
            MEL.connect_material_expressions(thr, "", thr2, "A")
            MEL.connect_material_expressions(bias_expr, "", thr2, "B")
            thr = thr2
        lo = _expr(mat, unreal.MaterialExpressionSubtract, 180, y)
        MEL.connect_material_expressions(thr, "", lo, "A")
        MEL.connect_material_expressions(s_safe, "", lo, "B")
        hi = _expr(mat, unreal.MaterialExpressionAdd, 180, y + 60)
        MEL.connect_material_expressions(thr, "", hi, "A")
        MEL.connect_material_expressions(s_safe, "", hi, "B")
        ss = _expr(mat, unreal.MaterialExpressionSmoothStep, 280, y)
        MEL.connect_material_expressions(lo, "", ss, "Min")
        MEL.connect_material_expressions(hi, "", ss, "Max")
        MEL.connect_material_expressions(weight_expr, "", ss, "Value")
        if not normalize:
            return ss
        # Endpoint normalisation (issue #1102): the contrast-shifted window [thr-S, thr+S] reaches
        # past 0 or 1 for any high-contrast pair (snow over rock: thr ~0.75 -> w'(1) ~0.87), so a
        # texel whose pair merely CONTAINS the other type kept ~13% of it at full coverage, while a
        # texel with no second type at all rendered pure -- a visible patchwork of near-pure vs pure
        # tiles on the gather footprint (and, before the gather, on hard texel edges). Rescale so
        # w'(0) = 0 and w'(1) = 1 exactly while keeping the tuned shape in between:
        #   w'' = (w' - f(0)) / max(f(1) - f(0), 1e-3)
        f0 = _expr(mat, unreal.MaterialExpressionSmoothStep, 280, y + 60)
        MEL.connect_material_expressions(lo, "", f0, "Min")
        MEL.connect_material_expressions(hi, "", f0, "Max")
        zero_c = _expr(mat, unreal.MaterialExpressionConstant, 200, y + 90); zero_c.set_editor_property("r", 0.0)
        MEL.connect_material_expressions(zero_c, "", f0, "Value")
        f1 = _expr(mat, unreal.MaterialExpressionSmoothStep, 280, y + 120)
        MEL.connect_material_expressions(lo, "", f1, "Min")
        MEL.connect_material_expressions(hi, "", f1, "Max")
        one_c = _expr(mat, unreal.MaterialExpressionConstant, 200, y + 150); one_c.set_editor_property("r", 1.0)
        MEL.connect_material_expressions(one_c, "", f1, "Value")
        num = _expr(mat, unreal.MaterialExpressionSubtract, 380, y)
        MEL.connect_material_expressions(ss, "", num, "A")
        MEL.connect_material_expressions(f0, "", num, "B")
        den = _expr(mat, unreal.MaterialExpressionSubtract, 380, y + 90)
        MEL.connect_material_expressions(f1, "", den, "A")
        MEL.connect_material_expressions(f0, "", den, "B")
        den_floor = _expr(mat, unreal.MaterialExpressionConstant, 380, y + 150); den_floor.set_editor_property("r", 0.001)
        den_safe = _expr(mat, unreal.MaterialExpressionMax, 460, y + 90)
        MEL.connect_material_expressions(den, "", den_safe, "A")
        MEL.connect_material_expressions(den_floor, "", den_safe, "B")
        norm = _expr(mat, unreal.MaterialExpressionDivide, 540, y)
        MEL.connect_material_expressions(num, "", norm, "A")
        MEL.connect_material_expressions(den_safe, "", norm, "B")
        normc = _expr(mat, unreal.MaterialExpressionClamp, 620, y)
        MEL.connect_material_expressions(norm, "", normc, "")
        return normc

    base_l = lum(base_s, "RGB", 620)
    over_l = lum(over_s, "RGB", 700)
    road_l = lum(road_s, "RGB", 780)
    over_w = contrast_weight(over_l, base_l, wt_r, 620, normalize=True)

    # ground = lerp(base, overlay, w'(wt.R)); final = lerp(ground, road, w'(wt.G) vs GROUND lum,
    # so the road edge reacts to whatever mix it is actually cutting into)
    ground = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 400, -150)
    MEL.connect_material_expressions(base_s, "RGB", ground, "A")
    MEL.connect_material_expressions(over_s, "RGB", ground, "B")
    MEL.connect_material_expressions(over_w, "", ground, "Alpha")

    def blend_road(ground):
        ground_l = lum(ground, "", 860)
        road_w = contrast_weight(road_l, ground_l, wt_g, 780, bias_expr=r_bias)
        final = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 560, 0)
        MEL.connect_material_expressions(ground, "", final, "A")
        MEL.connect_material_expressions(road_s, "RGB", final, "B")
        MEL.connect_material_expressions(road_w, "", final, "Alpha")
        return road_w, final

    return SplatLayers(absolute_world, wmask, from_asset, cadd, cscale_xy, cidx_obj,
                       cwt_obj, base_idx, over_idx, wt_r, wt_g, over_w, base_s, over_s, ground, blend_road)


def build_puddle_affinity(mat, terrain_puddle_affinity, base_idx, over_idx, over_w, road_w):
    MEL = unreal.MaterialEditingLibrary
    # P6A terrain porosity comes from RegionDesc terrain identity exported by datpipe. Resolve it
    # through the same base/overlay/road weights as color, so a rocky patch pools before adjacent
    # grass without a texture-name guess or a separate mask asset. Missing/stale metadata is zero
    # (damp-only); generated road type 0x20 is always impermeable.
    affinities = list(terrain_puddle_affinity or [0.0] * (TerrainBaker_RoadType + 1))
    affinities = (affinities + [0.0] * (TerrainBaker_RoadType + 1))[:TerrainBaker_RoadType + 1]
    affinities[TerrainBaker_RoadType] = 1.0
    affinity_values = ", ".join(f"{max(0.0, min(1.0, float(v))):.6f}" for v in affinities)
    puddle_affinity = _expr(mat, unreal.MaterialExpressionCustom, 760, 840)
    puddle_affinity.set_editor_property("description", "DAT-authored terrain puddle affinity")
    puddle_affinity.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    affinity_inputs = []
    for input_name in ("BaseType", "OverlayType", "OverlayWeight", "RoadWeight"):
        custom_input = unreal.CustomInput(); custom_input.set_editor_property("input_name", input_name)
        affinity_inputs.append(custom_input)
    puddle_affinity.set_editor_property("inputs", affinity_inputs)
    puddle_affinity.set_editor_property("code", f"""
static const float Affinity[{TerrainBaker_RoadType + 1}] = {{ {affinity_values} }};
int BaseIndex = clamp((int)round(BaseType), 0, {TerrainBaker_RoadType});
int OverlayIndex = clamp((int)round(OverlayType), 0, {TerrainBaker_RoadType});
float GroundAffinity = lerp(Affinity[BaseIndex], Affinity[OverlayIndex], saturate(OverlayWeight));
return lerp(GroundAffinity, Affinity[{TerrainBaker_RoadType}], saturate(RoadWeight));
""")
    MEL.connect_material_expressions(base_idx, "", puddle_affinity, "BaseType")
    MEL.connect_material_expressions(over_idx, "", puddle_affinity, "OverlayType")
    MEL.connect_material_expressions(over_w, "", puddle_affinity, "OverlayWeight")
    MEL.connect_material_expressions(road_w, "", puddle_affinity, "RoadWeight")
    return puddle_affinity
