"""HLSL kernels of the dedicated water surface master (import_assets_water): the shore keep-water cut, the
wave-trough constants and the per-node Custom expression code, kept apart from the graph wiring."""
from import_assets_materials import (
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
    WATER_SWAMP_FROTH_COLOR,
    WATER_SWAMP_MAT_HLSL,
)

WATER_SHORE_KEEP_WATER_HLSL = """
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
float seaGate = smoothstep(0.32, 0.42, typeW);
// Ice adds coverage over the shallow bank without changing either owner's
// ordinary cut. Its thin edges dither; frost is a whole sheet (#8144).
#if PIXELSHADER
if (AcShoreIceKeepsWater(Ice.x, Ice.z, Ice.w,
        InterleavedGradientNoise(Parameters.SvPosition.xy, View.StateFrameIndexMod8)))
{
    return 1.0;
}
#endif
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

WATER_PALETTE_HLSL = f"""
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
// 8-bit UNORM quantizes 0.30 freshwater to 77/255 = 0.30196; start seaGate above 0.32 so
// inland rivers and lakes never leak ocean palette, swell, or surf foam.
float seaGate = AcSeaShare(typeW, saturate(Flow), saturate(Coverage)) * smoothstep(0.75, 0.95, saturate(ClassGate));
float marsh = saturate(MarshTint) * (1.0 - seaGate);
float flow = saturate(Flow) * (1.0 - seaGate);
// Issue #7768 / #8354: diegetic abyssal drop-off shelf packed in WaterShoreDistance.A (72 m
// signed-distance ramp: 0 = >= 36 m passable, 0.5 = exact bWholeBlockWet impassable landblock
// boundary, 1.0 = >= 36 m deep abyss). Close up the shelf stays crisp (~7 m) and truthful to
// the physics wall; at distance/altitude it smoothly widens with low-frequency organic bathymetry
// noise and restores sky reflection so 192 m landblock stairs soften into darker open ocean.
float rawDrop = saturate(DropOff);
float distSoft = smoothstep(14000.0, 52000.0, CamDist);
float nearWarp = (AcWorldValueNoise2(LWCAbsXY, 900.0, 53.0) * 0.65 + AcWorldValueNoise2(LWCAbsXY, 320.0, 54.0) * 0.35 - 0.5) * 0.06;
float farWarp = (AcWorldValueNoise2(LWCAbsXY, 4200.0, 55.0) * 0.62 + AcWorldValueNoise2(LWCAbsXY, 1800.0, 56.0) * 0.38 - 0.5) * 0.34;
float dropField = rawDrop + lerp(nearWarp, farWarp, distSoft);
float dropLo = lerp(0.455, 0.06, distSoft);
float dropHi = lerp(0.555, 0.94, distSoft);
float abyssMask = smoothstep(dropLo, dropHi, dropField) * saturate(TypeWeightEnabled);
float shelfLo = lerp(0.46, 0.20, distSoft);
float shelfHi = lerp(0.54, 0.80, distSoft);
float shelfEdge = smoothstep(shelfLo, 0.50, dropField) * (1.0 - smoothstep(0.50, shelfHi, dropField)) * saturate(TypeWeightEnabled);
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
float shallowTypeWeight = lerp(0.42, 0.14, distSoft);
float shallowShare = saturate(max(shallow * 0.85, shallowSeaType * shallowTypeWeight)) * seaGate * (1.0 - abyssMask * 0.92);
float3 bodyCol = lerp(deepCol, shallowCol, shallowShare);
// Issue #7768: sculptural trough shading, steep front-curl shadow, and backlit crest SSS.
float obliqueView = 1.0 - smoothstep(0.28, 0.78, saturate(abs(CamVec.z)));
float crestGlow = smoothstep(0.56, 0.96, saturate(Crest01)) * lerp(0.35, 1.0, obliqueView) * seaGate * (1.0 - abyssMask * 0.78);
float troughShade = smoothstep(0.46, 0.06, saturate(Crest01)) * seaGate;
bodyCol *= lerp(1.0, 0.70, troughShade);
float bedDepth = AcShoalDistance(Coverage, ShoreProx);
bodyCol = AcShoalColor(bodyCol, LWCAbsXY, bedDepth, seaGate, T, CamVec.z, HorizonScale);
bodyCol *= lerp(1.0, 0.68, saturate(SurfShadow) * seaGate);
bodyCol += seaCrestSss * crestGlow * (0.40 + 0.60 * saturate(HorizonScale));
// Darken impassable all-water landblocks into abyssal midnight-indigo trench water; keep it
// visibly darker at distance while lifting out of flat near-black so far ocean reads naturally.
float3 farSeaAbyss = lerp(seaAbyss, seaDeep * 0.55, distSoft * 0.55);
float3 abyssCol = lerp(float3(0.0012, 0.0032, 0.0075), farSeaAbyss, seaGate);
bodyCol = lerp(bodyCol, abyssCol, abyssMask * lerp(0.95, 0.88, distSoft));
float windSpeed = saturate(length(Wind.xy));
float2 windDrift = Wind.zw;
float rainLevel = saturate(Rain);
""" + WATER_BREEZE_FILM_HLSL + """
bodyCol = lerp(bodyCol, marshShallow * 1.15, filmPatch * marsh * 0.32);
float abyssFresnelScale = lerp(0.52, 0.90, distSoft);
float fresnel = lerp(0.03, 1.0, pow(1.0 - saturate(abs(CamVec.z)), 3.5)) * lerp(1.0, 0.72, marsh) * lerp(1.0, abyssFresnelScale, abyssMask);
float3 col = lerp(bodyCol, horizCol * saturate(HorizonScale), fresnel);
float4 wakePush = WakePush;
""" + WATER_SWAMP_MAT_HLSL + """
swampMatMask *= 1.0 - saturate(Winter);
swampFrothMask *= 1.0 - saturate(Winter);
col = lerp(col, swampMatCol, swampMatMask);
col = lerp(col, frothCol, swampFrothMask);
FilmRoughAdd = saturate(breezeRough + shelfEdge * 0.055);
MarshOut = marsh;
SwampMatOut = saturate(swampMatMask + swampFrothMask * 0.85);
SwampMatCover = swampMatMask;
AbyssOut = abyssMask;
return col;
"""

WATER_REFLECTION_HLSL = (
        "float q = clamp(Quality, 0.0, 3.0);\n"
        "float tierRough = (q < 0.5) ? 0.55 : (q < 1.5) ? 0.40 : (q < 2.5) ? 0.26 : 0.14;\n"
        "float marsh = saturate(Marsh);\n"
        "float swampMat = saturate(SwampMat);\n"
        "float foamR = saturate(ShoreFoam);\n"
        "float abyss = saturate(Abyss);\n"
        "float distSoft = smoothstep(14000.0, 52000.0, CamDist);\n"
        "float baseSpec = (SpecOverride >= 0.0) ? lerp(clamp(SpecOverride, 0.0, 1.0), 0.16, marsh)\n"
        "    : ((q < 2.5) ? 0.01 : 0.015);\n"
        "baseSpec = lerp(baseSpec, baseSpec * lerp(0.68, 0.94, distSoft), abyss);\n"
        "Specular = lerp(lerp(baseSpec, 0.10, foamR), 0.06, swampMat);\n"
        "float seam = saturate(BoundaryRough);\n"
        "float film = saturate(FilmRoughAdd);\n"
        "float baseRough = (RoughOverride >= 0.0)\n"
        "    ? clamp(max(clamp(RoughOverride, 0.0, 1.0) + film, 0.48 * seam), 0.0, 0.95)\n"
        "    : clamp(max(tierRough + film, lerp(0.22, 0.48, seam)), 0.0, 0.95);\n"
        "baseRough = lerp(baseRough, 0.72, foamR);\n"
        "return lerp(baseRough, 0.86, swampMat);")

WATER_WAVES_HLSL = (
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
        "float swellGate = seaGate * SeaExposure;\n"
        "float marsh = saturate(MarshTint) * (1.0 - seaGate);\n"
        "float flow = saturate(Flow) * (1.0 - seaGate);\n"
        "float T = Clock * velScale;\n"
        "float windBoost = smoothstep(0.35, 1.0, saturate(length(Wind.xy)));\n"
        "float seaWindScale = lerp(0.85, 2.20, windBoost);\n"
        "float h = 0.0; float dhx = 0.0; float dhy = 0.0;\n"
        "for (int i = 0; i < 3; i++) {\n"
        "  float amp = bands[i].x * typeW * swellGate * seaWindScale; float wl = max(bands[i].y, 1.0); float dir = bands[i].z;\n"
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
        "float sAmp = Swell.x * typeW * swellGate * lerp(0.90, 1.85, windBoost);\n"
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
        "float openSeaMask = swellGate * isSubdiv * smoothstep(0.62, 0.08, gProx);\n"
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
        "[branch] if (swellGate > 0.01 && gProx > 0.05 && gProx < 0.98)\n"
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
        "  float surfGeomGate = swellGate * taper * smoothstep(0.45, 0.92, Coverage) * saturate(Validity) * motion * isSubdiv;\n"
        "  surfZ *= surfGeomGate;\n"
        "  surfXY *= surfGeomGate;\n"
        "  surfSlope *= swellGate * taper * smoothstep(0.25, 0.80, Coverage) * motion;\n"
        "  Crest01 = max(Crest01, surfCrest * swellGate * smoothstep(0.30, 0.85, Coverage));\n"
        "  surfShadow *= swellGate * smoothstep(0.30, 0.85, Coverage);\n"
        "}\n"
        "SurfShadow = surfShadow;\n"
        "// Issue #1118: terrain survives under this surface in the #1102 fade fringe (and on any\n"
        "// steep texel), RaiseCm below the plane. Floor the trough at -0.8 * RaiseCm unless this\n"
        "// vertex is CONSERVATIVELY interior. Subdivided sea meshes (3 m spacing) only span +-1\n"
        "// two-texel tap per triangle instead of +-8 taps on the 24 m grid.\n"
        "float floorCm = -0.8 * RaiseCm;\n"
        "[branch] if (WpoEnabled > 0.5 && geo < floorCm)\n"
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
        "float seaAbyss = smoothstep(0.44, 0.56, saturate(DropOff)) * saturate(TypeWeightEnabled);\n"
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
        "// Issue #8567: taper geometric WPO displacement to 0 before the far-sea swap distance so\n"
        "// near and coarse wave-free far tiles meet with zero vertical step or pop.\n"
        "float wpoFade = (WpoEnabled > 0.5)\n"
        "    ? (1.0 - smoothstep(FarSeaRange.x, max(FarSeaRange.y, FarSeaRange.x + 1.0), CamDist))\n"
        "    : 0.0;\n"
        "// Level the last row of sea vertices with the terrain. Keep a small\n"
        "// positive clearance even at the lowest permitted wave trough.\n"
        "float lift = lerp(0.15, RaiseCm, seaGate * swellWeight);\n"
        "return float3(geoXY + surfXY, geo + surfZ) * (swellWeight * wpoFade) + float3(0.0, 0.0, lift);")

WATER_SURFACE_FIELDS_HLSL = (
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

WATER_FOAM_NORMAL_HLSL = """
float typeW = lerp(1.0, saturate(TypeWeight), saturate(TypeWeightEnabled));
float seaGate = smoothstep(0.32, 0.42, typeW);
[branch] if (seaGate * SeaExposure <= 1e-4 || ClassGate <= 0.0)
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
    surfFoam = AcSeaFoamSheet(washXY, BreakerWash.z, 0.0, BreakerWash.w) * seaGate * sqrt(SeaExposure);
}

// Wind-scaled open-sea whitecaps + gale spindrift advected along live wind drift.
float capGate = SeaExposure * smoothstep(0.85, 1.0, saturate(ClassGate)) * smoothstep(0.48, 0.95, typeW)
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
"""

WATER_FOAM_COLOR_HLSL = f"""
float3 whiteFoam = float3({WATER_FOAM_COLOR[0]}, {WATER_FOAM_COLOR[1]}, {WATER_FOAM_COLOR[2]});
float3 swampFroth = float3({WATER_SWAMP_FROTH_COLOR[0]}, {WATER_SWAMP_FROTH_COLOR[1]}, {WATER_SWAMP_FROTH_COLOR[2]});
float3 wakeCol = lerp(whiteFoam, swampFroth, saturate(Marsh) * 0.78);
float f = saturate(ShoreFoam);
float3 aquaFroth = lerp(BaseCol, float3(0.24, 0.46, 0.48), 0.72);
float3 aeratedCol = lerp(aquaFroth, whiteFoam, smoothstep(0.22, 0.86, f));
float fCurve = f * f * (0.42 + 0.58 * f);
float3 col = lerp(BaseCol, aeratedCol, saturate(f * 0.42 + fCurve * 0.58));
return lerp(col, wakeCol, saturate(WakeFoam));
"""
