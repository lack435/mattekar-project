// World-space surface evaluation for Forked Weeping Broadleaf V0 + V1 (0x020004BE green / 0x020012FF olive):
// - UV.x < 1.5: 4-column botanical hanging willow strand atlas + Fields (matte roughness,
//   Voronoi-padded per-leaflet normal perturbation, subtle paler underside, soft backlit SSS).
//   Green (Olive=0): warmer, deeper meadow green; Olive (Olive=1): warm golden-olive matched
//   to the original's own sunlit average in the same light.
// - UV.x >= 1.5: accepted T_TwinElmWood bark + continuous 0.92 m V-collar fork blend + patchy
//   hollow-loving root moss (bare warm bark on proud root ridges). On Olive (Olive=1): damp dark
//   umber-brown bark wrapped with sinuous climbing vines readable at 1 m and 5 m.
float3 N = normalize(NormalWS);
float3 dPdx = ddx(WorldPos);
float3 dPdy = ddy(WorldPos);

float2 P = float2(UV.x, (UV.y - 1.0) * 1.282);
float2 Origin = float2(64.0, 64.0) / 4096.0;
float2 Span = 1920.0 / 4096.0;
float2 Dx = ddx(P) * Span;
float2 Dy = ddy(P) * Span;
float2 Tx = ddx(ParentUV) * Span;
float2 Ty = ddy(ParentUV) * Span;

float3 S = cross(dPdy, N);
float3 T = cross(N, dPdx);
float D = dot(dPdx, S);

OutSubsurface = float3(0, 0, 0);
OutRoughness = 0.88;
OutSpecular = 0.06;
OutNormalWS = N;
OutTangentWS = normalize(cross(abs(N.z) < 0.9 ? float3(0, 0, 1) : float3(1, 0, 0), N));
OutBitangentWS = normalize(cross(N, OutTangentWS));

[branch] if (UV.x < 1.5) {
    // Preserve woody twig tan/brown warmth where SprayRGB.r > SprayRGB.g * 0.88
    float twigMask = saturate((SprayRGB.r / max(SprayRGB.g, 1e-4) - 0.88) / 0.22);
    float3 greenLeafTint = float3(0.585, 0.893, 0.323);
    // Warm golden-olive matched to 0x020012FF original's sunlit crown average with real interior depth:
    // keep the green tree (Olive < 0.5) 100% untouched, and deepen Olive's inner/shaded strands
    // while keeping sunlit outer tips bright (targeting original's p10~26-32, p90~82-88).
    float3 oliveLeafTint = float3(1.880, 1.560, 0.255);
    float3 targetTint = lerp(greenLeafTint, oliveLeafTint, Olive);
    float3 twigTint = lerp(float3(0.92, 0.88, 0.75), float3(0.68, 0.54, 0.40), Olive);
    float3 leafTint = lerp(targetTint, twigTint, twigMask);

    float3 oliveCol = Color.rgb;
    float oliveSssScale = 1.0;
    [branch] if (Olive > 0.5) {
        float aoVal = saturate(dot(Color.rgb, float3(0.30, 0.59, 0.11)));
        float aoExp = smoothstep(0.42, 0.84, aoVal);
        float skyExp = smoothstep(-0.15, 0.65, N.z);
        float sprayLum = dot(SprayRGB, float3(0.30, 0.59, 0.11));
        float leafBri = smoothstep(0.08, 0.38, sprayLum);
        float bf = step(Parameters.TwoSidedSign, 0.0);
        float hi = saturate(aoExp * 0.52 + skyExp * 0.28 + leafBri * 0.28 - bf * 0.16);
        // Strong interior-to-tip contrast ONLY on Olive 0x020012FF: deep dark olive-umber inner
        // crevices (p10 ~ 26-32) paired with bright sunlit golden-olive outer tips (p90 ~ 86-102).
        float lumCurve = lerp(0.19, 2.38, pow(hi, 1.82));
        float3 depthHue = lerp(float3(0.80, 0.96, 1.12), float3(1.06, 1.00, 0.88), hi);
        oliveCol = Color.rgb * lumCurve * depthHue;
        oliveSssScale = lerp(0.05, 1.35, hi * hi);
    }
    float3 baseCol = SprayRGB * lerp(Color.rgb, oliveCol, Olive) * leafTint;

    // Subtle paler sage underside on backfaces (proportional so deep shadows never wash out)
    float backFace = step(Parameters.TwoSidedSign, 0.0);
    float3 underMul = lerp(float3(1.08, 1.14, 1.18), float3(1.05, 1.06, 0.92), Olive);
    float3 underAdd = lerp(float3(0.003, 0.005, 0.002), float3(0.0, 0.0, 0.0), Olive);
    float3 underCol = baseCol * underMul + underAdd;
    float3 leaf = lerp(baseCol, underCol, backFace * 0.30 * (1.0 - twigMask));

    // Per-leaflet normal variation from Voronoi-padded Fields.rg
    float2 U = ddx(UV);
    float2 V = ddy(UV);
    float3 A = S * U.x + T * V.x;
    float3 B = S * U.y + T * V.y;
    float inv = rsqrt(max(max(dot(A, A), dot(B, B)), 1e-16));
    float3 Perturb = (A * (Fields.r - 0.5) + B * (Fields.g - 0.5)) * sign(D) * inv * 1.85;
    OutNormalWS = normalize(N + Perturb);

    float3 sssTint = lerp(float3(1.02, 1.05, 0.44), float3(1.08, 0.96, 0.22), Olive);
    // At night (NightBlend -> 1), suppress sunlit backlit transmission and match neighbouring
    // forest foliage reflectance so the bright meadow-green canopy never glows under moonlight.
    float nightDim = saturate(NightBlend);
    leaf = lerp(leaf, leaf * float3(0.42, 0.36, 0.50), nightDim);
    OutSubsurface = leaf * sssTint * lerp(0.02, lerp(0.26, 0.24, Olive), Fields.b) * oliveSssScale * lerp(1.0, 0.12, nightDim);
    OutRoughness = Fields.a;
    OutSpecular = 0.05;
    return leaf;
}

// Accepted T_TwinElmWood bark + continuous 0.92 m V-collar fork blend (LOD0 & bare-LOD0 carry UV3/UV4;
// distant 3-UV LODs read Collar.y != -32 and cleanly skip the collar blend with zero seam).
float3 Wood = Texture2DSampleGrad(Page, PageSampler, Origin + Span * frac(P), Dx, Dy).rgb;
float3 Parent = Wood;
float Weight = abs(Collar.y + 32.0) < 0.05 ? saturate(1.12 * Collar.x - 0.04) : 0.0;
[branch] if (Weight > 0.0) {
    Parent = Texture2DSampleGrad(Page, PageSampler, Origin + Span * frac(ParentUV), Tx, Ty).rgb;
    float Bias = clamp(dot(Wood - Parent, float3(0.2126, 0.7152, 0.0722)) * 1.4, -0.15, 0.15);
    Weight += Bias * saturate(3.0 * min(Weight, 1.0 - Weight));
}
bool OnParent = Weight > 0.56;
float2 Plate = OnParent ? ParentUV : P;
float2 ReliefOrigin = Origin + float2(0.5, 0.0);
float3 Relief = Texture2DSampleGrad(Page, PageSampler, ReliefOrigin + Span * frac(Plate),
                                    OnParent ? Tx : Dx, OnParent ? Ty : Dy).rgb;
[branch] if (Weight > 0.0) {
    float H = 1.055 * pow(saturate(Relief.b), 1.0 / 2.4) - 0.055;
    float Blend = saturate((Weight - 0.50) * 1.65 + (0.76 - H) * 1.05 + 0.5) * saturate(2.5 * Weight);
    Wood = lerp(Wood, Parent, smoothstep(0.0, 1.0, Blend));
}

Wood *= lerp(float3(1.36, 1.30, 1.24), float3(0.84, 0.66, 0.50), Olive);

// Patchy, hollow-loving root moss: thick in concave inter-root hollows (Color.g < 0.45) and on the
// shaded/uphill side, bare warm bark on proud root ridges (Color.g > 0.62), uneven upper edge 10-75 cm.
float3 pM = LocalPos * 0.01;
float angM = atan2(pM.y, pM.x);
float nCoarse = 0.5
    + 0.24 * sin(angM * 3.0 + pM.z * 1.7 + 0.6) * cos(angM * 2.0 - pM.z * 1.1 + 1.2)
    + 0.18 * sin(angM * 5.0 - pM.z * 2.4 + 2.1)
    + 0.12 * cos(pM.x * 2.6 + pM.y * 2.1 - pM.z * 1.9);
float nFine = 0.5
    + 0.22 * sin(pM.x * 7.3 + pM.z * 6.1 + 0.4) * cos(pM.y * 6.9 - pM.z * 5.3 + 1.7)
    + 0.18 * sin(angM * 11.0 + pM.z * 8.5 - 0.9)
    + 0.14 * cos(pM.x * 13.7 - pM.y * 12.1 + pM.z * 9.8);
float patchN = saturate(nCoarse * 0.65 + nFine * 0.35);

float hollow = smoothstep(0.54, 0.16, Color.g);
float proudRidge = smoothstep(0.56, 0.78, Color.g);
float shadeSide = saturate(-dot(normalize(N.xy + float2(1e-4, 0.0)), float2(0.45, 0.89)) * 0.5 + 0.5);
float mossTopZ = lerp(0.10, 0.78, saturate(patchN * 0.65 + hollow * 0.50 + shadeSide * 0.30 - 0.14)) + Olive * 0.35;
float heightFade = 1.0 - smoothstep(mossTopZ - 0.22, mossTopZ + 0.12, pM.z);
float allowMoss = saturate((0.08 + 0.92 * hollow + 0.38 * shadeSide) * (1.0 - 0.90 * proudRidge));
float fissure = smoothstep(0.72, 0.22, Relief.b);
float mossMask = heightFade * smoothstep(0.30, 0.62, patchN * 0.65 + fissure * 0.32 + hollow * 0.28) * allowMoss;
float3 mossCol = lerp(float3(0.046, 0.088, 0.017), float3(0.036, 0.062, 0.015), Olive) * (0.72 + 0.50 * nFine);
Wood = lerp(Wood, mossCol, saturate(mossMask * 0.90));

// Olive 0x020012FF sinuous climbing vines wrapping trunk and fork arms -- readable at 1 m AND 5 m!
float vineBump = 0.0;
[branch] if (Olive > 0.5 && pM.z < 9.5) {
    float vReach = 1.0 - smoothstep(6.5, 9.4, pM.z);
    float vU = frac(Plate.x);
    float vV = Plate.y;
    float vineMask = 0.0;
    float leafMask = 0.0;
    // 4 climbing vine runners at uneven bearings, ~2.6-3.4 cm wide with alternating olive-green leaf clusters
    [unroll] for (int vi = 0; vi < 4; vi++) {
        float fvi = (float)vi;
        float phase = frac(fvi * 0.271 + 0.09);
        float freq = 1.25 + 0.28 * fvi;
        float pathU = frac(phase + vV * (0.16 + 0.045 * fvi)
                           + 0.048 * sin(vV * freq * 2.9 + phase * 19.0)
                           + 0.020 * cos(vV * freq * 6.3 - phase * 11.0));
        float sU = vU - pathU;
        sU = sU - round(sU);
        float dU = abs(sU);
        // Dark woody-green climbing runner (~2.6 cm wide on bole -> clearly legible at 5 m!)
        float stem = 1.0 - smoothstep(0.0085, 0.0165, dU);
        // Alternating leafy vine offshoots budding cleanly along both sides of the runner
        float nodePhase = vV * 6.8 + phase * 23.0;
        float sideSign = (frac(floor(nodePhase) * 0.5) > 0.25) ? 1.0 : -1.0;
        float dLeafU = sU - sideSign * 0.029;
        float dLeafV = frac(nodePhase) - 0.5;
        float leafD = length(float2(dLeafU / 0.020, dLeafV / 0.30));
        float bud = (1.0 - smoothstep(0.45, 0.96, leafD)) * smoothstep(0.20, 0.62, nCoarse);
        vineMask = max(vineMask, stem);
        leafMask = max(leafMask, bud);
    }
    float vFade = vReach * smoothstep(-0.25, 0.22, pM.z);
    vineMask *= vFade;
    leafMask *= vFade * (1.0 - vineMask);
    // Distinct mossy-olive vine stems & bright sage-olive vine leaves readable cleanly at 1 m and 5 m!
    float3 vineStemCol = float3(0.038, 0.062, 0.020) * (0.82 + 0.38 * nFine);
    float3 vineLeafCol = float3(0.118, 0.172, 0.036) * (0.80 + 0.42 * nFine);
    Wood = lerp(Wood, vineStemCol, vineMask * 0.92);
    Wood = lerp(Wood, vineLeafCol, leafMask * 0.90);
    vineBump = max(vineMask * 0.85, leafMask * 0.55);
}

float2 XY = (Relief.rg * 2.0 - 1.0) * float2(1.0, -1.0);
if (OnParent) {
    float2 Axis = Dx * Ty.y - Dy * Tx.y;
    float Delta = Tx.x * Ty.y - Ty.x * Tx.y;
    if (abs(Delta) > 1e-16 && dot(Axis, Axis) > 1e-32) {
        Axis = normalize(Axis) * sign(Delta);
        float Parity = sign((Dx.x * Dy.y - Dy.x * Dx.y) * Delta);
        XY = Axis * XY.x + Parity * float2(-Axis.y, Axis.x) * XY.y;
    }
}
XY *= saturate((0.085 + 3.2 * abs(Weight - 0.56)) / 0.88);
float3 nTS = normalize(float3(XY, sqrt(saturate(1.0 - dot(XY, XY)))));

float2 dP_u = ddx(P);
float2 dP_v = ddy(P);
float detUV = dP_u.x * dP_v.y - dP_u.y * dP_v.x;
float3 Tws = OutTangentWS;
float3 Bws = OutBitangentWS;
if (abs(detUV) > 1e-10) {
    float3 rawT = (dPdx * dP_v.y - dPdy * dP_u.y) / detUV;
    float3 rawB = (-dPdx * dP_v.x + dPdy * dP_u.x) / detUV;
    rawT -= N * dot(rawT, N);
    float tl2 = dot(rawT, rawT);
    if (tl2 > 1e-10) {
        Tws = rawT * rsqrt(tl2);
        float handed = dot(cross(N, Tws), rawB) < 0.0 ? -1.0 : 1.0;
        Bws = normalize(cross(N, Tws)) * handed;
    }
}
OutTangentWS = Tws;
OutBitangentWS = Bws;
float3 barkN = normalize(Tws * nTS.x + Bws * nTS.y + N * nTS.z);
// Prevent a small isolated snow dot on the front/back trunk V-ridge below the fork
// crotch (rotation-invariant in local tree space; crotch trough & upper limbs untouched).
if (pM.z < 3.65 && N.z < 0.84) {
    barkN = normalize(float3(barkN.x, barkN.y, min(barkN.z, 0.28)));
}
[branch] if (vineBump > 0.001) {
    float3 Gv = (S * ddx(vineBump) + T * ddy(vineBump)) * sign(D) / max(abs(D), 1e-4);
    barkN = normalize(barkN - Gv * 0.42 * rsqrt(1.0 + dot(Gv, Gv)));
}
OutNormalWS = barkN;
OutRoughness = clamp(0.94 - 0.14 * Relief.b - vineBump * 0.10, 0.74, 0.96);
OutSpecular = lerp(0.075, 0.115, vineBump);
return Wood;
