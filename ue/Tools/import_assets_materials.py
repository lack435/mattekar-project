"""Shared material helpers and constants for the AC->UE importer (foundation of
import_assets.py). Pure code motion out of import_assets.py: material-graph helpers
(_expr/_static_switch/_matte/_fresh_material/...), the texture-import helper, and the
water/terrain/weather appearance constants shared across the domain material modules
and the importer facade. Imported by import_assets_water/terrain/weather and by
import_assets.py itself; imports nothing from them (acyclic)."""

import os
import sys
_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import unreal
import precision_field
from material_graph_edit import clear_expressions

# Project-authored masters ship with the game. DAT-derived textures, meshes, and manifests remain
# under CONTENT_ROOT and are supplied by the cookless Local install instead.
CONTENT_ROOT = "/Game/AcAssets"
RUNTIME_CONTENT_ROOT = "/Game/Mattekar/RuntimeContent"

# The outputs the generators connect. Keep this a fixed list: GetMaterialPropertyInputNode
# dereferences null for enum entries outside the standard property set (MP_MAX and friends),
# which crashed the editor when the list was derived from dir(unreal.MaterialProperty).
_CLEARABLE_MATERIAL_OUTPUTS = (
    unreal.MaterialProperty.MP_BASE_COLOR,
    unreal.MaterialProperty.MP_ROUGHNESS,
    unreal.MaterialProperty.MP_SPECULAR,
    unreal.MaterialProperty.MP_NORMAL,
    unreal.MaterialProperty.MP_EMISSIVE_COLOR,
    unreal.MaterialProperty.MP_OPACITY,
    unreal.MaterialProperty.MP_OPACITY_MASK,
    unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET,
)

# MF_AcSurfaceWeather multiplies BaseColor by this on a deep-water (shoreline 0) pixel of the
# water mask (water_color_fac). The splat feeds the weather function a palette pre-divided by it so
# the wet path lands on WATER_CLASSIC_PALETTE; the paths that bypass the function (SurfaceTierEnabled
# off, no function bound) take the palette unscaled.
WATER_MF_DEEP_COLOR_FACTOR = 0.5

# Issue #1119 round 4 (user verdict: "looks more like milk moving on the river"): a soft
# smooth-alpha white blend reads as milk, not foam. Fine BUBBLE texture -- two octaves of
# world-anchored value noise with 20 cm and 7.7 cm cells, drifting slowly -- sharpened into a lacy
# mask `Lace` in [0, 1] that punches bubble-scale holes in the foam so it reads as ragged froth with
# a crisp edge instead of a solid milky wash. The host custom node feeds `AbsXY` a large-world
# position (precision_field) and includes precision_field.INCLUDE: these cells are far finer than
# a float absolute position resolves far from the origin (#3975). Expects `T`; leaves `Lace`.
WATER_FOAM_BUBBLE_HLSL = """
float FoamB = 0.0;
{
    float CellsCm[2] = { 20.0, 7.6923 };
    float Wt[2] = { 0.6, 0.4 };
    [unroll]
    for (int J = 0; J < 2; ++J)
    {
        FoamB += Wt[J] * AcWorldValueNoise2(LWCAbsXY, CellsCm[J], T * 0.015 * float2(0.7, -0.3), J + 2.0);
    }
}
float Lace = lerp(0.25, 1.0, smoothstep(0.30, 0.74, FoamB));
"""

# Issue #1119: the foam patch break-up shared by both foam owners (the dedicated surface and the
# terrain splat's classic-water path) so a shore that changes owner keeps one texture. Two octaves
# of world-anchored value noise (~2.5 m and ~0.9 m), taken exactly from the host's large-world
# `AbsXY` (see WATER_FOAM_BUBBLE_HLSL); leaves `Noise` in [0, 1]. A smooth band alone read as a
# solid painted stripe (#1102 round 2).
WATER_FOAM_NOISE_HLSL = """
float Noise = 0.0;
{
    float CellsCm[2] = { 250.0, 90.909 };
    float Weights[2] = { 0.6, 0.4 };
    [unroll]
    for (int I = 0; I < 2; ++I)
    {
        Noise += Weights[I] * AcWorldValueNoise2(LWCAbsXY, CellsCm[I], I);
    }
}
"""

# Foam whitening colour, both owners. A bright near-white (issue #1119 round 4: the old blue-grey
# 0.8 read milky); true bubble structure comes from WATER_FOAM_BUBBLE_HLSL, not the colour.
WATER_FOAM_COLOR = (0.92, 0.94, 0.96)

# Issue #7686 holistic water palettes (linear RGB), shared between M_AcWaterSurface and
# M_AcTerrainSplat so the dedicated surface and classic/fringe water blend seamlessly.
WATER_SEA_DEEP_COLOR = (0.006, 0.025, 0.038)
WATER_SEA_SHALLOW_COLOR = (0.012, 0.044, 0.050)
WATER_SEA_HORIZON_COLOR = (0.018, 0.036, 0.050)
WATER_FRESH_DEEP_COLOR = (0.005, 0.014, 0.016)
WATER_FRESH_SHALLOW_COLOR = (0.011, 0.020, 0.014)
WATER_FRESH_HORIZON_COLOR = (0.008, 0.014, 0.016)
WATER_MARSH_DEEP_COLOR = (0.014, 0.017, 0.008)
WATER_MARSH_SHALLOW_COLOR = (0.032, 0.030, 0.014)
WATER_MARSH_HORIZON_COLOR = (0.016, 0.019, 0.010)
# Issue #7739: muted warm dirty-cream / ochre tannin froth for stagnant swamps (linear RGB).
WATER_SWAMP_FROTH_COLOR = (0.145, 0.132, 0.088)
# Issue #1581 / #7739: shared wading wake crumb count (matches FAcWaterWadingWakeV1::CrumbCount
# and AC_WATER_WAKE_CRUMBS in AcWaterWake.ush).
WATER_WAKE_CRUMBS = 12

# Shared world-anchored breeze, gust agitation, and algae/pollen surface-film breakup (issue #7686).
# Used by both M_AcWaterSurface and M_AcTerrainSplat so roughness and subtle marsh film tint match
# 1:1 across the dedicated/terrain handoff. Expects LWCAbsXY, T, marsh, seaGate, windSpeed,
# windDrift, rainLevel; leaves filmN1, filmN2, filmPatch, breezeRough.
WATER_BREEZE_FILM_HLSL = """
float filmN1 = AcWorldValueNoise2(LWCAbsXY, 1150.0, T * float2(0.004, -0.003), 7.0);
float filmN2 = AcWorldValueNoise2(LWCAbsXY, 340.0, T * float2(-0.006, 0.005), 8.0);
float filmPatch = smoothstep(0.38, 0.78, filmN1 * 0.65 + filmN2 * 0.35);
float wBoostFilm = smoothstep(0.35, 1.0, saturate(windSpeed));
float gustFilm = AcWorldValueNoise2(LWCAbsXY, 750.0, -windDrift * 0.030, 13.0);
float stormAgitation = wBoostFilm * lerp(0.035, 0.115, gustFilm) + saturate(rainLevel) * 0.055;
float marshSiltRough = saturate(marsh) * 0.085;
float breezeRough = marshSiltRough + filmPatch * lerp(0.025, 0.20, saturate(marsh)) * (1.0 - seaGate * 0.5) + stormAgitation;
"""

# Shared LWC-exact stagnant swamp duckweed/algae mat + organic tannin froth shader (issue #7739).
# Used identically by M_AcWaterSurface and M_AcTerrainSplat so rafts, stippled flecks, tan froth
# curls, coherent wind drift, organic floating sway, and physical 2D wading-wake push/pile-up
# cross the dedicated/terrain boundary with zero seam. Zero cost when marsh <= 0.32 or active
# river flow dominates (9 arithmetic LWC noise calls only on stagnant swamp water pixels).
# Expects LWCAbsXY, T, motion, marsh, flow, windDrift, wakePush (xy=PushCm, z=PileUp, w=CoreClear);
# leaves swampMatMask, swampMatCol, swampFrothMask.
WATER_SWAMP_MAT_HLSL = """
float swampMatMask = 0.0;
float3 swampMatCol = float3(0.0, 0.0, 0.0);
float swampFrothMask = 0.0;
{
    float activeFlowSwamp = saturate(flow) * (1.0 - saturate(marsh) * 0.65);
    float stagnant = smoothstep(0.32, 0.72, saturate(marsh)) * (1.0 - smoothstep(0.15, 0.72, activeFlowSwamp));
    [branch] if (stagnant > 0.005)
    {
        // Coherent world-space cm drift: every cell size below ({400, 200, 40, 16, 8, 4} cm)
        // divides 2.0 * 200 = 400 cleanly, so driftCm / CellCm wraps by an EXACT integer multiple
        // of 4096 at WrapPeriod = 200 * 4096 with zero precision jump and all octaves creep
        // together like a heavy stagnant swamp film (~2 cm/s calm, up to ~12 cm/s gale).
        float2 driftCm = -windDrift * 2.0;
        // Subtle, slow buoyant sway (single LWC phase call) so mats float gently without wobble.
        float swayPhase = AcWorldValueNoise2(LWCAbsXY, 200.0, driftCm / 200.0, 45.0) * 6.2831853;
        float2 swayCm = float2(sin(T * 0.45 + swayPhase), cos(T * 0.36 + swayPhase * 1.3)) * 2.0 * motion;
        // Coherent ambient drift + gentle sway plus strictly monotonic Rayleigh wake push
        // (<= 18 cm): every octave moves together smoothly without folding into concentric rings.
        float2 advectCm = driftCm + swayCm - wakePush.xy;
        float pileUp = saturate(wakePush.z);
        float coreClear = saturate(wakePush.w);
        // Gentle LWC-exact domain warp applied ONLY to macro/mid raft silhouettes so rafts curve
        // organically while fine leaf/fleck stipple stays crisp and isotropic.
        float warpX = AcWorldValueNoise2(LWCAbsXY, 400.0, advectCm / 400.0, 31.0);
        float warpY = AcWorldValueNoise2(LWCAbsXY, 400.0, advectCm / 400.0 + float2(7.3, 13.1), 32.0);
        float2 warpCm = (float2(warpX, warpY) - 0.5) * 90.0;
        float nMacro = AcWorldValueNoise2(LWCAbsXY, 400.0, (warpCm + advectCm) / 400.0, 35.0);
        float nMid = AcWorldValueNoise2(LWCAbsXY, 200.0, (warpCm + advectCm) / 200.0, 36.0);
        float nCluster = AcWorldValueNoise2(LWCAbsXY, 40.0, advectCm / 40.0, 37.0);
        float nLeaf = AcWorldValueNoise2(LWCAbsXY, 16.0, advectCm / 16.0, 38.0);
        float nGrain = AcWorldValueNoise2(LWCAbsXY, 8.0, advectCm / 8.0, 39.0);
        float nMicro = AcWorldValueNoise2(LWCAbsXY, 4.0, advectCm / 4.0, 43.0);
        float raftCarrier = nMacro * 0.54 + nMid * 0.34 + nCluster * 0.12;
        // CovMarsh peaks (~0.90..1.0) along swamp clay banks and relaxes (~0.70..0.86) into open
        // pond centers, clustering heavy carpets at shorelines while keeping an open center lane.
        float bankBias = smoothstep(0.84, 0.99, saturate(marsh));
        float densityField = raftCarrier + lerp(-0.12, 0.17, bankBias);
        // Displaced duckweed compresses into thicker bunched shoulders strictly outside the
        // cleared wake (+pileUp * (1 - coreClear)), while coreClear parts thick mats organically.
        densityField = densityField + pileUp * (1.0 - coreClear) * 0.28 - coreClear * 0.80;
        // Crisp dense mat cores with miniature leaf-scale ragged borders + scattered flecks.
        float coreField = densityField + (nCluster - 0.5) * 0.22 + (nLeaf - 0.5) * 0.18 + (nGrain - 0.5) * 0.14 + (nMicro - 0.5) * 0.10;
        float matCore = smoothstep(0.58, 0.65, coreField);
        float fleckCarrier = smoothstep(0.34, 0.62, densityField);
        float fleckGrain = smoothstep(0.58, 0.69, nLeaf * 0.38 + nGrain * 0.36 + nMicro * 0.26 + (nCluster - 0.5) * 0.20);
        float matFleck = fleckCarrier * fleckGrain * 0.94;
        swampMatMask = saturate(max(matCore, matFleck) * stagnant);
        // Grounded botanical olive-moss / muted yellow-olive / weathered ochre variation.
        float3 mossDark = float3(0.026, 0.040, 0.010);
        float3 duckweedBright = float3(0.084, 0.102, 0.022);
        float3 sedgeOchre = float3(0.072, 0.066, 0.022);
        float colVar = saturate(nLeaf * 0.42 + nCluster * 0.26 + nGrain * 0.18 + nMicro * 0.14);
        float3 baseDuckweed = lerp(mossDark, duckweedBright, smoothstep(0.24, 0.78, colVar));
        float rimAge = smoothstep(0.56, 0.84, nMid) * (1.0 - matCore * 0.45);
        swampMatCol = lerp(baseDuckweed, sedgeOchre, rimAge * 0.42) * lerp(0.74, 1.18, nMicro * 0.55 + nGrain * 0.45);
        // Delicate thin wispy tan froth curls hugging sheltered outer mat rims (reuses decorrelated
        // warpX field for patchy pocket gating at zero extra ALU cost).
        float frothPocket = smoothstep(0.52, 0.80, warpX);
        float frothField = densityField + (nCluster - 0.5) * 0.14;
        float frothRibbon = smoothstep(0.515, 0.555, frothField) * (1.0 - smoothstep(0.565, 0.610, frothField));
        float frothLace = smoothstep(0.46, 0.78, nLeaf * 0.34 + nGrain * 0.36 + nMicro * 0.30);
        swampFrothMask = saturate(frothRibbon * frothPocket * frothLace * 1.45 * stagnant * (1.0 - coreClear * 0.90) * (1.0 - matCore * 0.85)) * 0.62;
    }
}
"""

# Shared wind-responsive isotropic value-noise gradient plus directional downstream river flowmap
# advection (issue #7727) for inland freshwater (ponds, lakes, rivers, marshes). At calm clear-sky
# wind (~0.35) it stays a gentle organic mirror shimmer; as wind rises toward hurricane strength
# (0.35..1.0) it accelerates along the CPU-integrated wind drift phase (Wind.zw) and whips up steep
# wind-driven wavelets and capillary catspaws. Running rivers (0x10 / 0x16) layer variance-
# preserving dual-phase flow advection driven by the shared RGBA8 WaterRouteBoundary flowmap
# (flowField = .gba: UE DirX, UE DirY, Speed01), with wind-against-current interaction and rapids
# agitation. Matches identically between M_AcWaterSurface and M_AcTerrainSplat. Expects LWCAbsXY,
# T, marsh, flow, Wind, flowField, flowOwner; leaves float2 freshSlope (dh/dWorldX, dh/dWorldY).
WATER_FRESH_BREEZE_HLSL = """
float2 freshSlope = float2(0.0, 0.0);
{
    float wLen = length(Wind.xy);
    float wSpd = saturate(wLen);
    float wBoost = smoothstep(0.35, 1.0, wSpd);
    float wGale = wBoost * wBoost;
    float calm = lerp(lerp(1.0, 0.56, saturate(marsh)), lerp(1.0, 0.84, saturate(marsh)), wBoost);
    // Wind.zw carries CPU-integrated 2D drift phase (d/dt = wDir * driftSpeed) so changing wind
    // strength or direction accelerates/decelerates smoothly with zero phase surge or reversal.
    float2 dMain = Wind.zw;
    float2 dPerp = float2(-dMain.y, dMain.x);
    // Broad wind-driven wavelets (~280 cm cells, drifting along wind)
    float2 o1 = -(dMain * 0.095 + dPerp * 0.025);
    float h10 = AcWorldValueNoise2(LWCAbsXY, 280.0, o1, 9.0);
    float h1x = AcWorldValueNoise2(LWCAbsXY, 280.0, o1 + float2(0.18, 0.0), 9.0);
    float h1y = AcWorldValueNoise2(LWCAbsXY, 280.0, o1 + float2(0.0, 0.18), 9.0);
    float2 g1 = float2(h1x - h10, h1y - h10) * (1.0 / 0.18);
    // Mid cross-wind chop (~105 cm cells)
    float2 o2 = -(dMain * 0.140 - dPerp * 0.075);
    float h20 = AcWorldValueNoise2(LWCAbsXY, 105.0, o2, 10.0);
    float h2x = AcWorldValueNoise2(LWCAbsXY, 105.0, o2 + float2(0.18, 0.0), 10.0);
    float h2y = AcWorldValueNoise2(LWCAbsXY, 105.0, o2 + float2(0.0, 0.18), 10.0);
    float2 g2 = float2(h2x - h20, h2y - h20) * (1.0 / 0.18);
    // Fine storm capillary catspaws (~58 cm cells, only active above calm breeze)
    float2 g3 = float2(0.0, 0.0);
    [branch] if (wBoost > 0.01)
    {
        float2 o3 = -(dMain * 0.240 + dPerp * 0.060);
        float h30 = AcWorldValueNoise2(LWCAbsXY, 58.0, o3, 12.0);
        float h3x = AcWorldValueNoise2(LWCAbsXY, 58.0, o3 + float2(0.20, 0.0), 12.0);
        float h3y = AcWorldValueNoise2(LWCAbsXY, 58.0, o3 + float2(0.0, 0.20), 12.0);
        g3 = float2(h3x - h30, h3y - h30) * (1.0 / 0.20);
    }
    float gust = lerp(0.55, 1.45, AcWorldValueNoise2(LWCAbsXY, 900.0, -dMain * 0.030, 11.0));
    float a1 = lerp(0.022, 0.175, wBoost) + 0.075 * wGale;
    float a2 = lerp(0.014, 0.135, wBoost) + 0.065 * wGale;
    float a3 = 0.115 * wBoost + 0.055 * wGale;
    freshSlope = (g1 * a1 + g2 * a2 + g3 * a3) * gust * calm;
    // Issue #7727: Directional downstream river current (0x10 / 0x16), naturally slowed near
    // banks and inside stagnant marshy coves/fingers, accelerated over sloped rapids, and
    // coupled with live wind (tailwind boosts drift; headwind raises wind-against-current chop
    // without ever reversing the river uphill). Zero cost on ponds, swamps, and oceans.
    float activeFlow = saturate(flow) * (1.0 - saturate(marsh) * 0.75);
    [branch] if (activeFlow > 0.01)
    {
        float2 rawFlowDir = flowField.xy * 2.0 - 1.0;
        float rawFlowLen = length(rawFlowDir);
        bool hasFlowMap = (flowOwner > 0.5) && (rawFlowLen > 0.08);
        float2 fDir = hasFlowMap ? (rawFlowDir / rawFlowLen) : float2(0.91, 0.41);
        float fMapSpeed = hasFlowMap ? saturate(flowField.z) : 0.62;
        float2 wDir = (wLen > 1e-4) ? (Wind.xy / wLen) : float2(0.0, 0.0);
        float align = dot(wDir, fDir);
        float headwind = saturate(-align) * wBoost;
        float speedScale = lerp(0.58, 1.38, fMapSpeed) * clamp(1.0 + 0.22 * align * wBoost, 0.58, 1.32);
        float rapidsBoost = smoothstep(0.74, 1.0, fMapSpeed);

        // Dual-phase flow advection with coarse per-cell phase jitter + variance-preserving
        // normalization so bends and varying speeds never stretch, ghost, or pulse.
        float jitter = AcWorldValueNoise2(LWCAbsXY, 520.0, 18.0);
        float p0 = frac(T * (1.0 / 2.6) + jitter);
        float p1 = frac(p0 + 0.5);
        float wPhase = abs(2.0 * p0 - 1.0);
        float normW = rsqrt(max(wPhase * wPhase + (1.0 - wPhase) * (1.0 - wPhase), 0.5));
        float d0 = (p0 - 0.5) * 230.0 * speedScale;
        float d1 = (p1 - 0.5) * 230.0 * speedScale;

        // Primary river rollers (~190 cm cells), two uncorrelated phases advected downstream.
        float2 o0a = -fDir * (d0 / 190.0);
        float fa00 = AcWorldValueNoise2(LWCAbsXY, 190.0, o0a, 16.0);
        float fa0x = AcWorldValueNoise2(LWCAbsXY, 190.0, o0a + float2(0.18, 0.0), 16.0);
        float fa0y = AcWorldValueNoise2(LWCAbsXY, 190.0, o0a + float2(0.0, 0.18), 16.0);
        float2 fg0a = float2(fa0x - fa00, fa0y - fa00) * (1.0 / 0.18);

        float2 o1a = -fDir * (d1 / 190.0) + float2(13.7, 9.3);
        float fa10 = AcWorldValueNoise2(LWCAbsXY, 190.0, o1a, 16.0);
        float fa1x = AcWorldValueNoise2(LWCAbsXY, 190.0, o1a + float2(0.18, 0.0), 16.0);
        float fa1y = AcWorldValueNoise2(LWCAbsXY, 190.0, o1a + float2(0.0, 0.18), 16.0);
        float2 fg1a = float2(fa1x - fa10, fa1y - fa10) * (1.0 / 0.18);

        // Swift surface riffles (~78 cm cells), slightly faster surface shear.
        float2 o0b = -fDir * (d0 * 1.15 / 78.0);
        float fb00 = AcWorldValueNoise2(LWCAbsXY, 78.0, o0b, 17.0);
        float fb0x = AcWorldValueNoise2(LWCAbsXY, 78.0, o0b + float2(0.20, 0.0), 17.0);
        float fb0y = AcWorldValueNoise2(LWCAbsXY, 78.0, o0b + float2(0.0, 0.20), 17.0);
        float2 fg0b = float2(fb0x - fb00, fb0y - fb00) * (1.0 / 0.20);

        float2 o1b = -fDir * (d1 * 1.15 / 78.0) + float2(7.1, 19.4);
        float fb10 = AcWorldValueNoise2(LWCAbsXY, 78.0, o1b, 17.0);
        float fb1x = AcWorldValueNoise2(LWCAbsXY, 78.0, o1b + float2(0.20, 0.0), 17.0);
        float fb1y = AcWorldValueNoise2(LWCAbsXY, 78.0, o1b + float2(0.0, 0.20), 17.0);
        float2 fg1b = float2(fb1x - fb10, fb1y - fb10) * (1.0 / 0.20);

        float2 fgA = lerp(fg0a, fg1a, wPhase) * normW;
        float2 fgB = lerp(fg0b, fg1b, wPhase) * normW;
        float flowAmp = lerp(0.75, 1.25, fMapSpeed) * (1.0 + 0.35 * headwind + 0.45 * rapidsBoost);
        freshSlope += (fgA * 0.056 + fgB * 0.042) * flowAmp * activeFlow;
    }
}
"""

# Shared LWC-exact 2-layer procedural raindrop impact ripples for both M_AcWaterSurface and
# M_AcTerrainSplat. Zero cost when dry; scales drop density and ripple slope smoothly from light
# drizzle to heavy storm downpour with zero grid seams. Expects LWCAbsXY, T, rainLevel; leaves
# float2 rainSlope (dh/dWorldX, dh/dWorldY).
WATER_RAIN_SPLASH_HLSL = """
float2 rainSlope = float2(0.0, 0.0);
[branch] if (rainLevel > 0.005)
{
    const float RainPeriod = 4096.0;
    float rClamped = saturate(rainLevel);
    float cellsCm[2] = { 52.0, 34.0 };
    float layerSeeds[2] = { 3.0, 17.0 };
    [unroll] for (int L = 0; L < 2; ++L)
    {
        float cCm = cellsCm[L];
        FWSVector2 units = WSMultiply(LWCAbsXY, float2(1.0 / cCm, 1.0 / cCm));
        float2 local = WSFracDemote(units);
        float2 cell0 = fmod(round(WSFracDemote(WSMultiplyByPow2(WSFloor(units), 1.0 / RainPeriod)) * RainPeriod), RainPeriod);
        float2 baseOff = floor(local - 0.5);
        [unroll] for (int dy = 0; dy < 2; ++dy)
        {
            [unroll] for (int dx = 0; dx < 2; ++dx)
            {
                float2 off = baseOff + float2((float)dx, (float)dy);
                float2 nb = fmod(cell0 + off + RainPeriod, RainPeriod);
                float3 h = AcHash33(float3(nb, layerSeeds[L]));
                float dropOn = step(h.x, saturate(rClamped * 1.15));
                float rate = lerp(1.15, 1.95, h.y);
                float age = frac(T * rate + h.z);
                float u = saturate(age / 0.72);
                float active = dropOn * step(age, 0.72);
                float3 hPos = AcHash33(float3(nb, layerSeeds[L] + 7.0));
                float2 ctr = off + lerp(0.25, 0.75, hPos.xy);
                float2 delta = local - ctr;
                float dist = length(delta);
                float maxR = lerp(0.30, 0.48, h.y);
                float r0 = 0.04 + u * maxR;
                float ringD = (dist - r0) / 0.055;
                float env = exp(-ringD * ringD * 0.45) * (1.0 - u) * smoothstep(0.0, 0.08, u);
                float sMag = sin(ringD * 2.4) * env * active;
                rainSlope += (delta / max(dist, 1e-4)) * sMag;
            }
        }
    }
    rainSlope *= (0.16 * smoothstep(0.02, 0.85, rClamped) + 0.05 * rClamped);
}
"""

WATER_SHORE_COVERAGE_HLSL = """
uint W, H;
CovTex.GetDimensions(W, H);
float2 Size = float2(max(W, 1u), max(H, 1u));
float2 T = FadeTexels * 0.5 / Size;
// The ownership texture is per landblock with no neighbour gutter, so a tap past the border
// would clamp to this block's own edge texel and disagree with the neighbour tile at the same
// world position. Shrink the blur to plain bilinear within FadeTexels/2 of the border.
float2 Margin = min(UV, 1.0 - UV) * Size;
T *= saturate(min(Margin.x, Margin.y) / max(FadeTexels * 0.5, 1e-3));
float C = 0.0;
[unroll] for (int i = 0; i < 4; ++i)
{
    float2 O = float2((i & 1) ? T.x : -T.x, (i & 2) ? T.y : -T.y);
    float2 S = Texture2DSample(CovTex, CovTexSampler, saturate(UV + O)).rg;
    C += S.r * S.g;
}
return saturate(C * 0.25 * Owner);
"""

# Same 4-tap ownership gather as WATER_SHORE_COVERAGE_HLSL, also returning the packed per-texel
# MarshTint (B) and running-water FlowMask (A) from WaterCoverageValidity (issue #7686) with zero
# extra texture binds or samples.
WATER_SHORE_COVERAGE_MARSH_HLSL = """
uint W, H;
CovTex.GetDimensions(W, H);
float2 Size = float2(max(W, 1u), max(H, 1u));
float2 T = FadeTexels * 0.5 / Size;
float2 Margin = min(UV, 1.0 - UV) * Size;
T *= saturate(min(Margin.x, Margin.y) / max(FadeTexels * 0.5, 1e-3));
float C = 0.0;
float M = 0.0;
float F = 0.0;
[unroll] for (int i = 0; i < 4; ++i)
{
    float2 O = float2((i & 1) ? T.x : -T.x, (i & 2) ? T.y : -T.y);
    float4 S = Texture2DSample(CovTex, CovTexSampler, saturate(UV + O));
    C += S.r * S.g;
    M += S.b;
    F += S.a;
}
MarshTint = saturate(M * 0.25 * Owner);
FlowMask = saturate(F * 0.25 * Owner);
return saturate(C * 0.25 * Owner);
"""

# ADR 0031 P2 / ADR 0041 s5 / issue #1102: the dedicated-water shoreline transaction.
# The ownership texture (R = coverage, G = validity, bilinear, ~1.5 m texels) used to be resolved
# per pixel to exactly ONE owner by a static world-anchored hash shared by both consumers, and the
# dedicated tiles end on texel boundaries -- so the shoreline was a hard texel staircase. Retail's
# shore is the water TEXTURE cross-fading over the bank. The transaction is now:
#   * both owners evaluate the SAME blurred, validity-gated coverage C (WATER_SHORE_COVERAGE_HLSL:
#     4 taps at +-WaterShoreFadeTexels/2 texels, so the fade spans ~2 m instead of one texel);
#   * the dedicated surface sits WaterShoreRaiseCm ABOVE the classic water plane and keeps pixels
#     through a temporal, TAA/TSR-resolved dither at Opacity = smoothstep(0.5, 0.95, C): zero on
#     the tile edge (C = 0.5 is the bilinear half-way contour, where the geometry ends), fully
#     opaque well inside -- so the water thins over the bank and the bank reads through;
#   * the terrain cut is a HARD threshold C > WATER_SHORE_CORE_CUT, strictly inside the water's
#     fully opaque region, so discarded terrain can never show through thinning water; in the
#     fringe the terrain draws its own classic-water/bank splat blend under the raised surface.
#   * (issue #1118) a wave trough never takes the surface below terrain that still exists. The
#     WPO stage floors the trough at -0.8 * WaterShoreRaiseCm unless the vertex is CONSERVATIVELY
#     interior: every ownership texel across +-1 mesh cell (the whole footprint of every triangle
#     touching the vertex) is fully covered and valid. The scan is EXACT with 2-texel bilinear
#     taps: mesh vertices sit on texel boundaries, so each tap averages one 2x2 texel block and
#     the 17x17 taps tile the footprint with no gap (a single zero texel drops a tap to 0.75).
#     The ownership textures carry a one-cell-plus-one neighbour gutter
#     (UAcWorldStreamer::WaterOwnershipGutterTexels) so a border vertex reads real neighbour
#     data and both tiles classify a shared vertex from the same texels; the runtime enables
#     the scan per binding (WaterTroughScanValid) only on the shipped 128 grid, any other grid
#     floors every vertex. WPO interpolates
#     linearly, so a floored vertex bounds its fragments; an interior vertex may take the full
#     trough because every fragment of its triangles lies over cut terrain (the cut needs
#     blurred C > WATER_SHORE_CORE_CUT, which coverage 1 across the footprint implies), except
#     a steep texel the flatness gate kept -- which is land above the plane. Mean surface height
#     is unchanged (no lift), so the waterline on a wading character is the recipe's.
#   * (issue #1119) shore foam has ONE owner per shoreline. The dedicated surface keeps its band
#     just inside the opaque contour (Cw 0.92..0.995, never in the dithered fringe), but only where
#     the runtime land-proximity plane (WaterShoreDistance.G, built from the terrain types) says
#     the edge is a real shore -- an edge that ends inside a body (classic water beyond it) gets
#     no foam, so the band no longer stops at an arbitrary line mid-body. Classic terrain water
#     (the sea and standing-water types, the only water most coasts have) gets its own foam term
#     in M_AcTerrainSplat from the same world-anchored shoreline mask the weather function uses,
#     broken up by the same noise (WATER_FOAM_NOISE_HLSL), and suppressed within reach of a
#     dedicated tile (blurred C > ~0) so it can never sit under the thinning water.
# Opacity 0 always discards and 1 always keeps (InterleavedGradientNoise is in [0, 1)), which
# preserves the NaN-safety of the #1048 fix; the engine DitherTemporalAA stays banned.
WATER_SHORE_FADE_TEXELS = 2.5

TerrainBaker_RoadType = 0x20

def import_texture(tools, png_path, dest_path, srgb, compression, nearest=False, no_mip=False,
                   save=True, strict=False):
    """Import one PNG to dest_path and return its '/Game/...Pkg.Asset' object path (or None).
    Control maps need srgb=False + an uncompressed format so the per-channel data survives; the index
    map additionally needs nearest filtering + no mips so the stored type bytes stay byte-exact.

    save=True (default) preserves the historical behaviour exactly for every existing caller: the
    import task saves, and the asset is saved again after the property edits below. Pass save=False to
    DEFER saving to the caller -- the asset is imported and its properties set, but nothing is written;
    the caller must persist it (e.g. a batched save_dirty_packages). This lets a high-volume caller
    avoid the per-asset save without changing any other caller's behaviour.

    strict=True additionally requires the import task itself to report the asset among its
    imported objects. Without it a REIMPORT whose task failed still finds the previous asset at
    the destination and returns it as if the new pixels had landed; a caller that publishes on
    the returned path (the turf refresh) must not mistake stale content for a fresh import."""
    name = os.path.splitext(os.path.basename(png_path))[0]
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", png_path)
    task.set_editor_property("destination_path", dest_path)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", save)
    task.set_editor_property("replace_existing", True)
    tools.import_asset_tasks([task])
    obj = f"{dest_path}/{name}.{name}"
    if strict:
        imported = [str(path) for path in (task.get_editor_property("imported_object_paths") or [])]
        if obj not in imported:
            unreal.log_warning(
                f"[import_assets] texture import task did not produce {obj} (got {imported}): {png_path}")
            return None
    tex = unreal.load_asset(obj)
    if not tex:
        unreal.log_warning(f"[import_assets] texture import failed: {png_path}")
        return None
    tex.set_editor_property("srgb", srgb)
    tex.set_editor_property("compression_settings", compression)
    if not srgb:
        # linear data -- don't let the default sRGB curve skew it
        tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
    if nearest:
        tex.set_editor_property("filter", unreal.TextureFilter.TF_NEAREST)
    if no_mip:
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    if save:
        unreal.EditorAssetLibrary.save_asset(obj)
    return obj

def _coverage_default_texture(tools):
    """ADR 0016 P1: the Coverage sampler's DEFAULT texture -- a 4x4 all-black (R=0) linear image, i.e.
    'fully sky-open' everywhere. Bound as the material parameter default so any terrain that never gets a
    per-landblock coverage plane (the imported-region path, and every unroofed streamed block, which leave
    CoverageScale at 0 -> UV 0 -> this texel) reads SkyOpen=1 and wets exactly as before P1. Generated as a
    tiny grayscale PNG with the stdlib only (no PIL in the editor's Python), imported non-sRGB/no-mip."""
    name = "T_AcCoverageDefault"
    obj = f"{RUNTIME_CONTENT_ROOT}/{name}.{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        return obj
    import struct as _struct, zlib as _zlib, tempfile as _tempfile
    w = h = 4
    raw = b"".join(b"\x00" + b"\x00" * w for _ in range(h))   # per row: filter byte 0 + w gray(0) samples
    def _chunk(typ, data):
        body = typ + data
        return _struct.pack(">I", len(data)) + body + _struct.pack(">I", _zlib.crc32(body) & 0xffffffff)
    ihdr = _struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)      # 8-bit grayscale, no interlace
    png = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) +
           _chunk(b"IDAT", _zlib.compress(raw)) + _chunk(b"IEND", b""))
    path = os.path.join(_tempfile.gettempdir(), f"{name}.png")
    with open(path, "wb") as f:
        f.write(png)
    return import_texture(tools, path, RUNTIME_CONTENT_ROOT, srgb=False,
                          compression=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                          no_mip=True)

def _shore_default_texture(tools):
    """ADR 0031 P4B: the WaterShoreDistance sampler's DEFAULT texture -- a 4x4 all-WHITE (R=255) linear
    image, i.e. 'far from shore = no foam' everywhere. Unlike the black coverage default (0 = shoreline),
    an unbound shore sample must read 255 so it produces NO shore foam. At runtime the shore texture is a
    required resource, so this default only guards the asset's own preview/edge state."""
    name = "T_AcShoreDefault"
    obj = f"{RUNTIME_CONTENT_ROOT}/{name}.{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        return obj
    import struct as _struct, zlib as _zlib, tempfile as _tempfile
    w = h = 4
    raw = b"".join(b"\x00" + b"\xff" * w for _ in range(h))   # per row: filter byte 0 + w gray(255)
    def _chunk(typ, data):
        body = typ + data
        return _struct.pack(">I", len(data)) + body + _struct.pack(">I", _zlib.crc32(body) & 0xffffffff)
    ihdr = _struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)      # 8-bit grayscale, no interlace
    png = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) +
           _chunk(b"IDAT", _zlib.compress(raw)) + _chunk(b"IEND", b""))
    path = os.path.join(_tempfile.gettempdir(), f"{name}.png")
    with open(path, "wb") as f:
        f.write(png)
    return import_texture(tools, path, RUNTIME_CONTENT_ROOT, srgb=False,
                          compression=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                          no_mip=True)

def _expr(mat, cls, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, cls, x, y)

def _static_switch(mat, name, enabled, disabled, x, y, default=True):
    node = _expr(mat, unreal.MaterialExpressionStaticSwitchParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", default)
    unreal.MaterialEditingLibrary.connect_material_expressions(enabled, "", node, "True")
    unreal.MaterialEditingLibrary.connect_material_expressions(disabled, "", node, "False")
    return node

def _fresh_material(tools, mat_name, mat_path):
    """Clear an existing Material graph in place, or create the asset when it is absent.

    Preserving the UObject/package identity keeps curated MaterialInstance parents attached during
    narrow art iteration. Replacing a master at the same path leaves already-loaded MIC parents null.
    """
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    mat = unreal.load_asset(obj)
    if mat is not None and not isinstance(mat, unreal.Material):
        unreal.EditorAssetLibrary.delete_asset(obj)
        mat = None
    if mat is None:
        mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    elif mat is not None:
        _disconnect_material_outputs(mat)
        clear_expressions(mat)
    return mat, obj

def _disconnect_material_outputs(mat):
    """Detach every connected material output before an in-place graph clear (issue #1190).

    delete_all_material_expressions removes the nodes but leaves the material's output pins pointing
    at the deleted tier switches. Each expression property edit during the rebuild then recompiles a
    graph whose switches report "Missing A/B input", so a 500-node master logged hundreds of
    "Failed to compile Material" warnings per regen (harmless to the saved asset, but it buried real
    compile errors). With the outputs detached first the empty graph compiles clean until the new
    outputs are wired at the end of the builder."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    for prop in _CLEARABLE_MATERIAL_OUTPUTS:
        if MEL.get_material_property_input_node(mat, prop) is not None:
            MEL.disconnect_material_property(mat, prop)

def _matte(mat):
    """AC's renderer was Gouraud diffuse: world geometry has no specular response. UE's
    default Specular pin is 0.5 (F0 0.04), which reads as a white sheen the original
    client never had -- pin Roughness=1/Specular=0 on every hand-built master."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    rough = _expr(mat, unreal.MaterialExpressionConstant, 200, 200)
    rough.set_editor_property("r", 1.0)
    MEL.connect_material_property(rough, "", MP.MP_ROUGHNESS)
    spec = _expr(mat, unreal.MaterialExpressionConstant, 200, 260)
    spec.set_editor_property("r", 0.0)
    MEL.connect_material_property(spec, "", MP.MP_SPECULAR)


def build_wading_wake_node(mat, weather_mpc_asset, world_pos, abs_xy, clock_node, x, y, gate_node=None):
    """Build the shared Issue #1581 / #7739 player wading wake node reading MPC_AcWeather.
    Returns a MaterialExpressionCustom whose primary output is float2 Grad (dh/dx, dh/dy), with
    additional outputs Foam (0..1) and WakePush (float4: PushCm.xy, PileUp, CoreClear) so both
    M_AcWaterSurface and M_AcTerrainSplat shade the exact same ripples, churn foam, and physical
    2D swamp duckweed push/pile-up across the shoreline cut. abs_xy supplies LWC-exact absolute
    world XY (precision_field.add_world_position_cm masked to XY) so duckweed edge breakup is
    invariant across world-origin rebases. When gate_node is supplied (e.g. GroundWater on
    M_AcTerrainSplat), dry pixels early-out before evaluating AcWaterWadingWakeEx."""
    MEL = unreal.MaterialEditingLibrary

    def _wake_mpc(name, ny):
        node = _expr(mat, unreal.MaterialExpressionCollectionParameter, x - 200, ny)
        node.set_editor_property("collection", weather_mpc_asset)
        node.set_editor_property("parameter_name", name)
        return node

    wake_body = _wake_mpc("WaterWakeBody", y)
    wake_motion = _wake_mpc("WaterWakeMotion", y + 40)
    wake_shape = _wake_mpc("WaterWakeShape", y + 80)
    wake_crumbs = [_wake_mpc(f"WaterWakeCrumb{i}", y + 120 + i * 40)
                   for i in range(WATER_WAKE_CRUMBS)]
    wake = _expr(mat, unreal.MaterialExpressionCustom, x, y)
    wake.set_editor_property("description", "Issue #1581 / #7739 shared wading wake (MPC)")
    wake.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    foam_out = unreal.CustomOutput()
    foam_out.set_editor_property("output_name", "Foam")
    foam_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    push_out = unreal.CustomOutput()
    push_out.set_editor_property("output_name", "WakePush")
    push_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    wake.set_editor_property("additional_outputs", [foam_out, push_out])
    input_names = (["P", "AbsXY", "Clock", "Body", "Motion", "Shape"] +
                   [f"C{i}" for i in range(WATER_WAKE_CRUMBS)] +
                   (["Gate"] if gate_node is not None else []))
    inputs = []
    for input_name in input_names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", input_name)
        inputs.append(ci)
    wake.set_editor_property("inputs", inputs)
    wake.set_editor_property(
        "include_file_paths", [precision_field.INCLUDE, "/Plugin/AcBridge/Private/AcWaterWake.ush"]
    )
    crumb_list = ", ".join(f"C{i}" for i in range(WATER_WAKE_CRUMBS))
    gate_prefix = (
        "[branch] if (Gate <= 1e-4)\n"
        "{\n"
        "  Foam = 0.0;\n"
        "  WakePush = float4(0.0, 0.0, 0.0, 0.0);\n"
        "  return float2(0.0, 0.0);\n"
        "}\n"
    ) if gate_node is not None else ""
    wake.set_editor_property("code",
        gate_prefix +
        f"float4 Crumbs[{WATER_WAKE_CRUMBS}] = {{ {crumb_list} }};\n"
        "float2 Grad = float2(0.0, 0.0);\n"
        "float2 PushCm = float2(0.0, 0.0);\n"
        "float PileUp = 0.0;\n"
        "float CoreClear = 0.0;\n"
        "Foam = AcWaterWadingWakeEx(P, LWCAbsXY, Clock, Body, Motion, Shape, Crumbs, Grad, PushCm, PileUp, CoreClear);\n"
        "WakePush = float4(PushCm.x, PushCm.y, PileUp, CoreClear);\n"
        "return Grad;")
    links = [
        (world_pos, "", "P"), (abs_xy, "", "AbsXY"), (clock_node, "", "Clock"),
        (wake_body, "", "Body"), (wake_motion, "", "Motion"), (wake_shape, "", "Shape"),
    ] + [(node, "", f"C{i}") for i, node in enumerate(wake_crumbs)]
    if gate_node is not None:
        links.append((gate_node, "", "Gate"))
    for source, output, input_name in links:
        if not MEL.connect_material_expressions(source, output, wake, input_name):
            raise RuntimeError(f"failed to connect shared wading wake input {input_name}")
    return wake
