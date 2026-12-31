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
// The relief and its normal turn with the instance. Wind and snow stay world-aligned.
float3 N=normalize(Surf);
float3 WorldN=normalize(WorldSurf);
#if FRAGMENTS

float3 p=Position;
float pixel=max(length(ddx(p)),length(ddy(p)));
float grain=B.noise(p*6.4);
float coarse=B.noise(p*.25);
float mid=B.noise(p*1.6);
float dust=B.noise(p*.056+coarse*.31);

float3 Pigment=Tint.rgb;
float Gloss=.83;
float detail=saturate(1.-pixel*.8);

    float seam=B.noise(p*float3(.09,.13,.43)+.23*coarse+.065*mid);
    float vein=1.-smoothstep(.018,.065,abs(seam-.442+.021*grain));
    float crystals=smoothstep(.65,.91,.47*grain+.52*B.noise(p*float3(4.9,8.2,6.1)+mid*.76)+.08*mid);
    float rust=smoothstep(.37,.67,.68*coarse+.19*dust+.13*mid);
    Pigment*=.41+coarse*.71+mid*.44+grain*.26;
    Pigment=lerp(Pigment,Pigment*float3(1.43,.87,.63),rust);
    Pigment*=lerp(.51,1.,smoothstep(-.043,.53,p.z));
    Pigment+=float3(.198,.149,.115)*detail*(vein*(.34+.38*mid)+crystals*.41);

    Gloss=.62+.24*rust-.13*crystals;
    if(Flow.x>.5){
        float veil=B.noise(p*.84+mid*.27);
        Pigment=Tint.rgb*(.76+.24*veil+.08*mid+.09*grain)+.11*vein;
        Gloss=.45+.21*veil;
    }
    float wind=saturate(.44+.56*dot(WorldN,float3(-.81,.58,0.)));
    float drift=wind*(.19+.33*coarse)+.083*(grain-.5)+.12*(mid-.5);
    float cover=(.18+.68*wind)*(1.-smoothstep(-.03,drift+.12,p.z));
    Pigment=lerp(Pigment,float3(.487,.288,.114)*(.64+.44*grain+.30*mid),cover);

float3 slope=B.slope(p*.43)*.11+B.slope(p*1.6)*.124+B.slope(p*5.9)*(.115*saturate(1.-pixel*4.));
float3 Normal=normalize(N-(slope-N*dot(N,slope))*detail);
#else
if(Tint.r<.91) {
    // Dampen long triangles meeting at the centre, leave the lip broken.
    float top=smoothstep(.65,.96,Tint.b)*(1.-smoothstep(.02,.39,Tint.g));
    N=normalize(lerp(N,float3(0,0,1),.74*top));
}
float3 p=Position;
float pixel=max(length(ddx(p)),length(ddy(p)));
float grain=B.noise(p*6.4);
float coarse=B.noise(p*.25);
float mid=B.noise(p*1.6);
float dust=B.noise(p*.056+coarse*.31);

// Work in centimetres in this instance's frame. Bedding crosses the
// detached flakes in the same direction as the parent bed.
float detail=saturate(1.-pixel*.8);
float2 axis=normalize(float2(1.,Tint.r*1.64-.83));
float2 q=float2(dot(p.xy,axis),dot(p.xy,float2(-axis.y,axis.x)));
float seed=Tint.r*43.;
float field=B.noise(float3(q*float2(.032,.048),seed));
float fleck=B.noise(float3(q*float2(.082,.125),seed+7.));
float band=B.noise(float3(q*float2(.015,.55),seed+2.));
float striation=B.noise(float3(q*float2(.024,1.28),seed+9.));
float exposure=smoothstep(.50,.94,Tint.b);
float weather=smoothstep(.26,.83,field*.66+fleck*.26+coarse*.08);
float high=smoothstep(3.,7.,p.z-.027*p.x+.016*p.y);
float glaze=saturate(weather*.73+.44*high);
float fracture=smoothstep(.60,.83,.59*fleck+.41*coarse);
float3 stone=lerp(float3(.357,.227,.121),float3(.242,.152,.089),glaze);
float broken=fracture*smoothstep(.37,.76,Tint.g);
stone=lerp(stone,float3(.424,.231,.113),broken*.7);
stone*=1.+.15*(band-.5)+.091*(striation-.5)*detail;
float3 Pigment=stone*(.94+.06*exposure);
float crack=dot(q,float2(.045,.036))+.32*B.noise(p*.099)+.053*coarse+.014*mid;
float fissure=(1.-smoothstep(.002,.012,abs(frac(crack)-.5)))*smoothstep(.45,.64,dust);
Pigment*=.87+.12*mid+.17*grain-.42*fissure*detail;
Pigment*=1.-.23*smoothstep(.75,.91,mid+.13*grain);
float grit=smoothstep(.62,.84,grain)*smoothstep(.46,.74,mid);
Pigment*=.6+.35*coarse+.31*mid+.21*grain+.08*dust;
Pigment+=float3(.102,.079,.041)*grit;
float wind=saturate(dot(WorldN.xy,float2(-.83,.54)));
float deposit=.61*dust+.21*mid+.14*grain+.26*wind+.39*(1.-smoothstep(.21,3.6,p.z));
float3 sand=float3(.532,.349,.182)*(.72+.31*grain+.22*mid);
Pigment=lerp(Pigment,sand,.84*smoothstep(.56,.84,deposit));
float Gloss=.73+.135*mid;

float3 slope=B.slope(p*.43)*.11+B.slope(p*1.6)*.124+B.slope(p*5.9)*(.115*saturate(1.-pixel*4.));
float3 Normal=normalize(N-(slope-N*dot(N,slope))*detail);

if (Tint.r > .91) {
    float seedQ=floor((Flow.y+.25)*.25);
    float region=round(Flow.y-4.*seedQ);
    float shoulder=step(1.5,region);
    float broken=step(2.5,region);
    float3 Q=p+seedQ*float3(.48,1.93,3.61);
    float milk=B.noise(Q*.65+mid*.26);
    float skin=B.noise(Q*2.45+grain*.28);
    float speck=B.noise(Q*11.2);
    float edgeDist=min(Flow.x,1.-Flow.x);
    float bevel=max(1.-smoothstep(.009,.098,edgeDist+.075*(skin-.5)),step(.6,region)*(1.-shoulder));
    bevel*=smoothstep(.08,.72,milk+.09*skin);
    float chip=smoothstep(.52,.89,.72*skin+.48*grain)*bevel;
    float bruised=smoothstep(.51,.78,milk+.19*(mid-.5))*bevel;
    float3 plane=normalize(float3(sin(seedQ+1.43),cos(seedQ+1.43),.76));
    float fault=dot(Q,plane)+.55*milk+.093*skin+.026*grain;
    float inner=abs(frac(.49*fault+.14*coarse)-.5);
    float veil=(1.-smoothstep(.01,.16,inner))*smoothstep(.38,.77,mid*.37+milk*.63);
    float white=(1.-smoothstep(.003,.027,inner))*smoothstep(.31,.58,skin)*detail;
    float mass=1.-smoothstep(.12,.97,Tint.b);
    float mist=(milk-.48)*(.18+.18*mass)+.086*(mid-.5)+.11*(skin-.5);
    float stain=1.-smoothstep(.29,.50,Tint.b+.102*(skin-.5));
    float film=smoothstep(.54,.88,skin*.56+grain*.31+mid*.31)*saturate(.75-1.2*Tint.b+.3*bevel);
    float polished=smoothstep(.44,.73,mid*.56+milk*.44);
    float3 quartz=float3(.695,.674,.646)*(1.+mist+.056*(grain-.5)+.095*(Tint.g-.81));
    quartz+=float3(.22,.23,.25)*(white+.32*veil+.22*bruised)*(.54+.52*mass);
    quartz*=1.-.11*chip-.033*bevel-.086*shoulder-.32*broken*skin;
    float dustQ=saturate(stain+.74*film+.38*bruised*mass);
    Pigment=clamp(lerp(quartz,float3(.732,.578,.409)*(.80+.33*grain),dustQ),.28,.81);
    // The growth ridges affect only the response to light.
    float3 layers=float3(Q.xy*.51, Q.z*5.3+.33*milk+.092*skin);
    float lines=B.slope(layers).z*smoothstep(.28,.63,mid*.32+milk*.68)*(1.-shoulder);
    float3 stepN=B.slope(Q*1.06+milk*.29)*.096+B.slope(Q*3.81)*(.057+.151*chip+.24*broken);
    stepN.z+=lines*.062;
    stepN+=B.slope(Q*9.3)*(.03+.14*bevel+.06*broken)*saturate(1.-pixel*6.);
    Normal=normalize(N-(stepN-N*dot(N,stepN))*saturate(1.-pixel*1.94));
    Gloss=clamp(.65-.31*polished-.14*Tint.b+.19*film+.17*bruised+.11*broken+.09*(speck-.5),.28,.87);
}

#endif
float snow=saturate(Winter*Cover)*smoothstep(.62,.97,WorldN.z)*smoothstep(.24,.8,coarse);
Pigment=lerp(Pigment,float3(.67,.695,.72),snow);
