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
float grain=B.noise(p*6.4);
float coarse=B.noise(p*.25);
float mid=B.noise(p*1.6);


float3 Pigment=Tint.rgb;
float Gloss=.83;
float detail=saturate(1.-pixel*.8);
#if CLAY_PAN
// Blue encodes the floor, turning lip and dished interior. The clay's
// colouring follows a continuous three-dimensional mineral field.
Pigment.b=Tint.r*.289;
float rim=3.*Tint.b;
float lip=1.-smoothstep(.08,.69,abs(rim-1.));
float trough=1.-smoothstep(.11,.91,rim);
float3 drift=float3(.019*p.x-.014*p.y,.128*p.y+.081*p.x,.021*p.z);
float lee=B.noise(drift+.39*coarse+.097*mid);
float dish=smoothstep(1.15,2.8,rim);
float scour=saturate(dot(N.xy,float2(-.79,.61)));
float wind=.60*lee+.19*mid+.18*grain+.18*dish+.15*scour+.16*trough;
float filled=smoothstep(.59,.85,wind)*(1.-.72*lip);
float st=dot(float2(.082,.069),p.xy)+.44*B.noise(p*.26)+.08*mid;
float fracture=1.-smoothstep(.003,.023,abs(frac(st)-.48));
fracture*=smoothstep(.44,.7,B.noise(p*.176))*(1.-smoothstep(1.4,2.88,rim));
float pit=smoothstep(.75,.96,.77*mid+.38*grain);
float flakes=smoothstep(.62,.92,.81*mid+.31*grain)*lip;
float3 silt=float3(.49,.319,.162)*(.75+.22*grain+.13*mid+.05*coarse);
Pigment*=.73+.14*coarse+.18*mid+.23*grain-.34*pit-.52*fracture-.27*flakes;
Pigment=lerp(Pigment,silt,filled*.9);
float3 relief=B.slope(p*.48)*.09+B.slope(p*2.4)*(.12+.055*lip);
float3 Normal=normalize(N-(relief-N*dot(N,relief))*detail);
Gloss=.96;
#else
float dust=B.noise(p*.056+coarse*.31);
float blade=Flow.x>=2.?frac(Flow.x*.5)*2.:Flow.x;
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
#endif

// A bare desert winter must not create snow where there is none beneath the instance.
float deposit=saturate(Winter*Cover)*smoothstep(.62,.97,N.z)*smoothstep(.24,.8,coarse);
Pigment=lerp(Pigment,float3(.67,.695,.72),deposit);
