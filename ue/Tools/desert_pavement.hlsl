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
float3 dx=ddx(Place);
float3 dy=ddy(Place);
dx.z*=1.-Tint.r;
dy.z*=1.-Tint.r;
float2 tx=ddx(UV);
float2 ty=ddy(UV);
float3 tangent=normalize((dx*ty.y-dy*tx.y)*sign(tx.x*ty.y-ty.x*tx.y));
float3 bitangent=normalize((dy*tx.x-dx*ty.x)*sign(tx.x*ty.y-ty.x*tx.y));
float3 plane=normalize(cross(tangent,bitangent));
float3 profile=normalize((Facet.xyz*2.-1.)*float3(1.39,1.39,1.));
float3 rockN=normalize(tangent*profile.x+bitangent*profile.y+plane*max(.055,profile.z));
float3 Normal=normalize(lerp(rockN,normalize(Slope),(.23+.52*(1.-saturate(Slope.z)))*Tint.r));
float atRange=smoothstep(430.,2500.,Range);
float3 p=float3(UV*960.,Height*2.55);
float detail=1.-smoothstep(135.,430.,Range);
float grain=B.noise(p*6.4);
float coarse=B.noise(p*.32);
float mid=B.noise(p*1.9);
float seam=B.noise(p*float3(.18,.16,.65)+.23*coarse+.065*mid);
float vein=1.-smoothstep(.018,.065,abs(seam-.442+.021*grain));
float crystals=smoothstep(.65,.91,.47*grain+.52*B.noise(p*float3(4.9,8.2,6.1)+mid*.76)+.08*mid);
float rust=smoothstep(.55,.76,.82*coarse+.18*mid);
float3 Pigment=Rock.rgb*Cavity*(.786+.168*smoothstep(0.,.24,Height));
Pigment*=1.+detail*(-.54+coarse*.19+mid*.25+grain*.64);
Pigment*=lerp(float3(1.,1.,1.),float3(1.15,.94,.79),rust*detail*.71);
Pigment+=float3(.115,.086,.062)*detail*(vein*(.34+.38*mid)+crystals*.52);
Pigment=lerp(Pigment,float3(.49,.319,.162),.22*atRange);
float3 fracture=B.slope(p*2.71)*.11+B.slope(p*8.2)*.154;
Normal=normalize(Normal+detail*fracture);
float Gloss=.81-.11*Height-.13*crystals;
