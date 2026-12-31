struct Bed {
    float hash(float3 x) {
        uint3 h=asuint(int3(x));
        uint w=(h.x*1597334677u)^(h.y*3812015801u)^(h.z*2798796415u);
        w=(w^(w>>16))*2246822519u;
        w=(w^(w>>13))*3266489917u;
        return float(w^(w>>16))*2.3283064e-10;
    }
    float3 slope(float3 x){
        float3 p=floor(x),t=frac(x),weight=6.*t*(1.-t);
        t=t*t*(3.-2.*t);
        float3 a=float3(1,0,0),b=a.zxy,c=a.yzx;
        float4 low=float4(hash(p),hash(p+b),hash(p+c),hash(p+b+c));
        float4 high=float4(hash(p+a),hash(p+a+b),hash(p+a+c),hash(p+1.));
        float4 h=lerp(low,high,t.x),d=high-low;
        float2 u=lerp(d.xz,d.yw,t.y);
        return weight*float3(lerp(u.x,u.y,t.z),lerp(h.y-h.x,h.w-h.z,t.z),lerp(h.z-h.x,h.w-h.y,t.y));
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
float pixel=max(length(ddx(p)),length(ddy(p)));
float coarse=B.noise(p*.25);
float mid=B.noise(p*1.6);

#if FALLEN
// Length and transverse distance in cm. Frond leaflets start at U=40,
// petioles and the palm's main stalk use negative U.
float fine=B.noise(p*7.3);
mid=B.noise(p*1.3);
float mottling=B.noise(p*.37);
float lift=1.-smoothstep(.042,.29,pixel);
float dist=abs(Flow.y);
bool palm=Flow.x>30.;
bool stem=Flow.x<0.;
float vein=1.-smoothstep(.014,.087,dist);
float links=Flow.x*.81-dist*.59+.14*mid+.11*mottling;
float crossVeins=pow(saturate(cos(6.28*links)),9.)*smoothstep(.02,.41,dist);
float strings=B.noise(float3(Flow.x*.6,Flow.y*16.+.42*mid,.68));
float freckles=smoothstep(.72,.91,.64*fine+.34*mid+.16*mottling);
float grain=palm||stem? (strings-.5)*.42:.25*crossVeins+.1*(strings-.5);
float crack=pow(max(0.,cos(12.*links+.87*fine)),6.)*smoothstep(.58,.84,mid);
float3 Pigment=Tint.rgb*(.63+.19*mid+.37*mottling+lift*(grain+.21*vein-.48*freckles-.29*crack+.22*(fine-.5)));
Pigment+=float3(.048,.042,.03)*smoothstep(.71,.93,fine)*lift;
float3 Normal=normalize(N+float3((fine-.5)*.26,(strings-.5)*.22,.14)*lift);
float Gloss=.86+fine*.1;

#elif MYRRH
float grain=B.noise(p*6.4);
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

// Centimetres along and across the branch. Warp the fibres around small
// knots, then fade the splits before they get narrower than a pixel.
float2 bark = float2(-Flow.x, Flow.y) * 64.;
float blur = pixel;
float fade = 1. - smoothstep(.052, .24, blur);
float bend = B.noise(float3(bark * float2(.28, 1.03), 1.));
float knot = smoothstep(.68, .95, bend * .8 + coarse * .24);
float v = bark.y + .15 * bend + .18 * knot + .048 * mid;
float layer = B.noise(float3(bark.x * .42, v * 4.1, 3.));
float fibres = B.noise(float3(bark.x * .83, v * 14., 9.));
float split = smoothstep(.63, .84, layer * .83 + fibres * .26) * smoothstep(.24, .73, coarse);
float peel = smoothstep(.53, .74, 1. - layer) * smoothstep(.39, .73, bend);
float scale = (fibres - .5) * .72 - split * .58 + peel * .34 - .24 * knot;
float3 barkTone = Pigment * (1. + scale * fade * .76);
barkTone += float3(.065, .055, .04) * peel * fade;
float rib = 1. - smoothstep(.0, .077, abs(bark.y));
float vein = pow(saturate(cos(bark.x * 17. + abs(bark.y) * 12. + mid)), 6.);
Pigment = wood ? barkTone : Pigment * (1. + fade * (.21 * rib + .12 * vein));
float3 ridges = float3(layer - .5, fibres - .5, 0.);
Normal = wood ? normalize(N + ridges * (.48 * fade) + float3(0.,0.,.34)) : normalize(N + float3(0., 0., .64));

#else
float grain=B.noise(p*6.4);
float3 Pigment=Tint.rgb;
float dust=B.noise(p*.056+coarse*.31);
float Gloss;
float band=floor(Flow.x*.5+.25);
float blade=saturate(Flow.x-2.*band);
float rib=exp(-abs(Flow.y)*29.);
float edge=smoothstep(.65,.96,abs(Flow.y));
float vein=pow(saturate(cos(blade*42.+abs(Flow.y)*9.+.91*coarse)),8.);
float rash=smoothstep(.68,.85,.58*mid+.34*coarse+.2*dust);
float pits=smoothstep(.71,.93,.68*grain+.42*mid);
Pigment*=.82+.17*coarse+.14*grain+.21*mid+.22*rib+.14*edge+.06*vein-.36*pits;
Pigment=lerp(Pigment,Pigment*float3(1.27,.92,.62),rash);
float heel=1.-smoothstep(.14,.9,blade);
Pigment*=1.-.11*heel;
Pigment*=.91+.09*smoothstep(-.2,3.8,p.z);
float3 Normal=normalize(N+float3(0.,0.,.38)+B.slope(p*1.31)*.058);
Gloss=.93;

#if BLOOMS
// A head changes to a dry casing when its own petals have gone.
if(band>=16.) {
    float flowers=8.+3.*Spring-6.*Autumn-8.*Winter;
    float seed=1.-step(band-16.+.5,flowers);
    Pigment=lerp(Pigment,float3(.284,.167,.052)*(.78+.39*grain),seed);
}
if(band<.5) {
    Pigment=lerp(Pigment, Pigment*float3(1.61,.91,.64),.59*Autumn+Winter);
}
#else
Pigment*=1.+Spring*float3(-.018,.036,-.022)+Autumn*float3(.063,-.023,-.065)+Winter*float3(.084,-.035,-.08);
#endif
#endif

// Cover is the sample under this instance. Do not frost bare desert sand.
float deposit=saturate(Winter*Cover)*smoothstep(.62,.97,normalize(WorldSurf).z)*smoothstep(.24,.8,coarse);
Pigment=lerp(Pigment,float3(.67,.695,.72),deposit);
#if MYRRH
float3 Subsurface = Pigment * (wood ? .5 : 1.33);
float Thickness = wood ? .59 : .27;
#else
float3 Subsurface = Pigment * 1.18;
float Thickness = .32;
#endif
