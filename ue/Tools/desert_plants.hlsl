struct Bed {
    float hash(float3 x) {
        uint3 h=asuint(int3(x));
        uint w=(h.x*1597334677u)^(h.y*3812015801u)^(h.z*2798796415u);
        w=(w^(w>>16))*2246822519u;
        w=(w^(w>>13))*3266489917u;
        return float(w^(w>>16))*2.3283064e-10;
    }
    float noise(float3 x){
        float3 p=floor(x),t=frac(x); t=t*t*(3.-2.*t);
        float3 a=float3(1,0,0),b=a.zxy,c=a.yzx;
        return lerp(lerp(lerp(hash(p),hash(p+a),t.x),lerp(hash(p+b),hash(p+a+b),t.x),t.y),
            lerp(lerp(hash(p+c),hash(p+c+a),t.x),lerp(hash(p+c+b),hash(p+1.),t.x),t.y),t.z);
    }
};
Bed B;
float3 N=normalize(Surf);
float3 p=Position;
float grain=B.noise(p*6.4);
float coarse=B.noise(p*.25);
float mid=B.noise(p*1.6);
// Flow is in 64 cm units. Negative U identifies a woody stem.
bool wood = Flow.x < 0.;
float fibre = .5 + .5 * sin(Flow.y * 1840. + .74 * mid + Flow.x * 7.);
float3 Pigment = Tint.rgb * (wood ? .81 * (.63 + .26 * coarse + .27 * mid + .15 * grain)
    : .82 * (.76 + .19 * coarse + .18 * mid + .09 * grain + .08 * fibre));
float3 Normal = N;
float Gloss = .92;
if (!wood)
{
    float live = smoothstep(.65, 1.08, Tint.g / max(.01, Tint.r));
    Pigment *= 1. + live * (Spring * float3(-.065, .062, -.025)
        + Autumn * float3(.065, -.054, -.085) + Winter * float3(.018, -.018, .008));
}
// Use the dressing component's terrain load. Dry sand stays free of snow.
float deposit = saturate(Winter * Cover) * smoothstep(.62, .97, N.z) * smoothstep(.24, .8, coarse);
Pigment = lerp(Pigment, float3(.67, .695, .72), deposit);
#if WOODY_FAMILY
// Centimetres along and across the branch. Warp the fibres around small
// knots, then fade the splits before they get narrower than a pixel.
float2 bark = float2(-Flow.x, Flow.y) * 64.;
float blur = max(length(ddx(p)), length(ddy(p)));
float fade = 1. - smoothstep(.052, .24, blur);
float bend = B.noise(float3(bark * float2(.28, 1.03), 1.));
float knot = smoothstep(.68, .95, bend * .8 + coarse * .24);
float v = bark.y + .15 * bend + .18 * knot + .048 * mid;
float layer = B.noise(float3(bark.x * .42, v * 4.1, 3.));
float fibres = B.noise(float3(bark.x * .83, v * 14., 9.));
float split = smoothstep(.63, .84, layer * .83 + fibres * .26) * smoothstep(.24, .73, coarse);
float peel = smoothstep(.53, .74, 1. - layer) * smoothstep(.39, .73, bend);
float scale = (fibres - .5) * .72 - split * .58 + peel * .34 - .24 * knot;
float3 barkTone = Pigment * (1. + scale * fade);
barkTone += float3(.065, .055, .04) * peel * fade;
float rib = 1. - smoothstep(.0, .077, abs(bark.y));
float vein = pow(saturate(cos(bark.x * 17. + abs(bark.y) * 12. + mid)), 6.);
Pigment = wood ? barkTone : Pigment * (1. + fade * (.21 * rib + .12 * vein));
float3 ridges = float3(layer - .5, fibres - .5, 0.);
Normal = wood ? normalize(N + ridges * (.69 * fade)) : normalize(N + float3(0., 0., .64));
float3 Subsurface = Pigment * (wood ? .09 : 1.33);
float Thickness = wood ? 1. : .27;
#else
float3 Subsurface = Pigment * .24;
float Thickness = 1.;
#endif
