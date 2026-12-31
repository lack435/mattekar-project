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
float3 stone=lerp(float3(.266,.157,.091),float3(.142,.092,.070),glaze);
stone=lerp(stone,float3(.315,.177,.088),fracture*.65);
stone*=1.+.12*(band-.5)+.074*(striation-.5)*detail;
float3 face=lerp(float3(.154,.074,.036),float3(.354,.177,.076),saturate(Tint.g*.52+Tint.b));
float3 Pigment=lerp(face,stone,exposure);
Pigment*=.62+.41*saturate(p.z*.44);
Pigment*=.80+.21*mid+.19*grain;
Pigment*=1.-.24*smoothstep(.75,.91,mid+.13*grain);
float chips=smoothstep(.48,.85,coarse+.17*mid);
float grit=smoothstep(.62,.84,grain)*smoothstep(.46,.74,mid);
Pigment*=.6+.35*coarse+.31*mid+.21*grain+.08*dust;
Pigment+=float3(.12,.065,.022)*chips*chips*(1.-saturate(N.z));
Pigment+=float3(.102,.079,.041)*grit;
float Gloss=.73+.135*mid;

float3 slope=B.slope(p*.43)*.11+B.slope(p*1.6)*.124+B.slope(p*5.9)*(.115*saturate(1.-pixel*4.));
float3 Normal=normalize(N-(slope-N*dot(N,slope))*detail);
