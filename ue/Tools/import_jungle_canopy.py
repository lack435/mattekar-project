"""Rebuild the tropical umbrella from public SourceArt outside PIE."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tree_spray_material import build


build('/Game/Mattekar/Rendition/WorldArt/JungleCanopy', ('jungle-canopy',),
      'M_JungleCanopy', 'Umbrella', 'Fresh canopy sprays and pale fissured lichen bark', r"""
float3 N = normalize(NormalWS);
float3 dPdx = ddx(WorldPos);
float3 dPdy = ddy(WorldPos);
float2 dUVdx = ddx(UV);
float2 dUVdy = ddy(UV);

OutSubsurface = float3(0, 0, 0);
OutRoughness = 0.84;
OutSpecular = 0.07;
OutNormalWS = N;
OutTangentWS = normalize(cross(abs(N.z) < 0.9 ? float3(0, 0, 1) : float3(1, 0, 0), N));
OutBitangentWS = normalize(cross(N, OutTangentWS));
OutAO = 1.0;

[branch] if (UV.x < 1.5)
{
 // Fresh tropical green with slight sunlit-tip desaturation (~8%, preserving luminance)
 // so bright tips sit cleanly beside the original without turning lime.
 float3 Summer = Spray * Color.rgb * float3(.76, .96, .58);
 float sLum = dot(Summer, float3(0.2126, 0.7152, 0.0722));
 float tipWt = smoothstep(0.12, 0.32, sLum);
 Summer = lerp(Summer, float3(sLum, sLum, sLum), 0.08 * tipWt);
 float3 leaf = Summer * lerp(float3(1, 1, 1), float3(.135, .31, .18), saturate(Winter) * saturate(Cover));

 // Leaf cards were authored with downward winding (-0.91 Z); with tangent_space_normal=False
 // UE does not apply TwoSidedSign, so invert and tilt gently outward (median N.z ~ +0.71).
 float3 Nup = normalize(float3(-N.x * 1.45, -N.y * 1.45, -N.z * 0.78));
 float3 S = cross(dPdy, Nup);
 float3 T = cross(Nup, dPdx);
 float D = dot(dPdx, S);
 float3 A = S * dUVdx.x + T * dUVdy.x, B = S * dUVdx.y + T * dUVdy.y;
 float inv = rsqrt(max(max(dot(A, A), dot(B, B)), 1e-16));
 float3 Fold = (A * (Blade.r - 0.5) + B * (Blade.g - 0.5)) * sign(D) * inv * 2.05;
 OutNormalWS = normalize(Nup + Fold);
 OutSubsurface = leaf * (0.82 - 0.22 * Blade.b + 0.09 * length(Blade.rg - 0.5));
 OutRoughness = 0.84;
 OutSpecular = 0.20;
 OutAO = lerp(0.54, 0.96, smoothstep(0.0, 0.42, Sky.x));
 return leaf;
}

// Accepted T_TwinElmWood pale fissured bark (seamless integer wraps: 2 on trunk, 1 on limbs).
float uWraps = (UV.y > -16.0) ? 2.0 : 1.0;
float2 P = float2((UV.x - 2.0) * uWraps, UV.y * 0.42);
float2 dP_u = float2(dUVdx.x * uWraps, dUVdx.y * 0.42);
float2 dP_v = float2(dUVdy.x * uWraps, dUVdy.y * 0.42);
float2 Origin = float2(64.0, 64.0) / 4096.0;
float2 Span = 1920.0 / 4096.0;
float2 Dx = dP_u * Span;
float2 Dy = dP_v * Span;
float3 Wood = Texture2DSampleGrad(Page, PageSampler, Origin + Span * frac(P), Dx, Dy).rgb;
float3 Relief = Texture2DSampleGrad(Page, PageSampler, Origin + float2(0.5, 0.0) + Span * frac(P), Dx, Dy).rgb;
float H = 1.055 * pow(saturate(Relief.b), 1.0 / 2.4) - 0.055;

// Retone T_TwinElmWood to pale grey-tan with a subtle dull yellow-green cast (candB average),
// using a soft shoulder so pale plates stay crisp and never blow out chalky.
float3 baseBark = Wood * float3(3.60, 4.15, 2.95);
baseBark = baseBark / (1.0 + 0.18 * baseBark);

// Broad, non-repeating rest-space modulation breaks any vertical repeat up the 15 m trunk
// and adds patchy dull yellow-green lichen and subtle lower-trunk olive tint.
float3 pM = Local * 0.01;
float cloudA = 0.5 + 0.25 * sin(pM.x * 1.15 + pM.z * 0.72 + 0.4) * cos(pM.y * 1.05 - pM.z * 0.58 + 1.3)
                   + 0.25 * sin(pM.x * 2.4 - pM.y * 2.1 + pM.z * 1.45 - 0.8);
float cloudB = 0.5 + 0.28 * cos(pM.x * 1.7 + pM.y * 1.9 + pM.z * 0.95 + 2.1)
                   + 0.22 * sin(pM.y * 3.1 - pM.z * 1.8 + 0.7);
float macro = lerp(0.88, 1.12, saturate(cloudA));
float lichenPatch = smoothstep(0.50, 0.82, cloudB) * smoothstep(0.60, 0.84, H);
baseBark = lerp(baseBark, baseBark * float3(0.92, 1.06, 0.74), lichenPatch * 0.40) * macro;

float baseFade = 1.0 - smoothstep(0.8, 5.2, pM.z + (cloudA - 0.5) * 2.2);
float fissure = smoothstep(0.80, 0.54, H);
float mossW = baseFade * smoothstep(0.36, 0.78, cloudB * 0.65 + fissure * 0.45) * 0.36;
baseBark = lerp(baseBark, float3(0.22, 0.28, 0.09) * (0.80 + 0.35 * cloudA), mossW);

// Real tangent-space normal from T_TwinElmWood Relief.rg with deep vertical fissures.
float2 XY = (Relief.rg * 2.0 - 1.0) * float2(1.0, -1.0) * 1.30;
float3 nTS = normalize(float3(XY, sqrt(saturate(1.0 - dot(XY, XY)))));
float detUV = dP_u.x * dP_v.y - dP_u.y * dP_v.x;
float3 Tws = OutTangentWS;
float3 Bws = OutBitangentWS;
if (abs(detUV) > 1e-10)
{
 float3 rawT = (dPdx * dP_v.y - dPdy * dP_u.y) / detUV;
 float3 rawB = (-dPdx * dP_v.x + dPdy * dP_u.x) / detUV;
 rawT -= N * dot(rawT, N);
 float tl2 = dot(rawT, rawT);
 if (tl2 > 1e-10)
 {
  Tws = rawT * rsqrt(tl2);
  float handed = dot(cross(N, Tws), rawB) < 0.0 ? -1.0 : 1.0;
  Bws = normalize(cross(N, Tws)) * handed;
 }
}
OutTangentWS = Tws;
OutBitangentWS = Bws;
OutNormalWS = normalize(Tws * nTS.x + Bws * nTS.y + N * nTS.z);
OutRoughness = clamp(0.94 - 0.14 * H, 0.74, 0.96);
OutSpecular = 0.07;
OutAO = lerp(0.62, 0.98, smoothstep(0.54, 0.86, H));
return baseBark;
""")
