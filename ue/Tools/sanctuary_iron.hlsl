float3 StableP=GetTranslatedWorldPosition(Parameters);
// Original generated oxide plate. Three metric projections, correlated PBR.
struct RustSurface {
    float hash(float3 p) {p=frac(p*.1031);p+=dot(p,p.yzx+33.33);return frac((p.x+p.y)*p.z);}
    float noise(float3 p) {
        float3 i=floor(p),f=frac(p);f=f*f*(3-2*f);
        return lerp(lerp(lerp(hash(i),hash(i+float3(1,0,0)),f.x),lerp(hash(i+float3(0,1,0)),hash(i+float3(1,1,0)),f.x),f.y),
                    lerp(lerp(hash(i+float3(0,0,1)),hash(i+float3(1,0,1)),f.x),lerp(hash(i+float3(0,1,1)),hash(i+1),f.x),f.y),f.z);
    }
};
RustSurface S;
float3 N=normalize(cross(ddx(StableP),ddy(StableP)));N*=dot(N,Camera)<0?-1:1;
float3 mn=normalize(cross(ddx(Model),ddy(Model))),blend=pow(abs(mn),4);blend/=max(dot(blend,1),.0001);
// Continuous oxide islands. The two grain samples have no common axis.
// Derivatives of the undisturbed coordinates keep the plate edges stable.
float3 s=Model/80;
float3 q=s*.57;
float2 bend=float2(S.noise(q+3.17),S.noise(q*1.21+8.47))-.5;
float3 warp=s + .66*bend.xyx;
float2 uv0=warp.yz;
float2 uv1=float2(.774*s.y-.715*s.z,.715*s.y+.774*s.z)+.43*bend.yx+float2(.31,.76);
float3 a=Texture2DSampleGrad(StoneBase,StoneBaseSampler,uv0,ddx(uv0),ddy(uv0)).rgb;
float3 b=Texture2DSampleGrad(StoneBase,StoneBaseSampler,uv1,ddx(uv1),ddy(uv1)).rgb;
float mixWeight=smoothstep(.335,.665,S.noise(s*.81+12.3));
float3 grains=lerp(a,b,.04+.92*mixWeight);
float3 plate=grains*blend.x
            +Texture2DSampleGrad(StoneBase,StoneBaseSampler,warp.xz,ddx(warp.xz),ddy(warp.xz)).rgb*blend.y
            +Texture2DSampleGrad(StoneBase,StoneBaseSampler,warp.xy,ddx(warp.xy),ddy(warp.xy)).rgb*blend.z;
float cloud=FineDetail>.5?S.noise(Model*.008):.5;
// Narrow mineral runs below the two upper rails.
float fall=frac((1350-Model.z)/525)*525;
float run=smoothstep(.56,.87,S.noise(float3(s.x,s.y*11,s.z*.88)+.9));
float streak=saturate(1-fall/82);
float seam=frac((1350-Model.z)/105);
plate*=1-.17*run*max(streak,.55*saturate(1-3.6*seam))*blend.x;
plate*=clamp(1+.42*(Vertex-.88),.94,1.04);
float role=Kind>.5?floor((UV.x+8)/16):0;
float oxide=saturate((plate.r-plate.g)*13+.22);
float value=dot(plate,float3(.30,.59,.11));
float3 Colour=plate*float3(1.12,.69,.57)*(.76+cloud*.42)*(Kind>.5?Vertex:1);
if(role>.5)Colour*=1.12;
float pits=1-smoothstep(.017,.065,value);
// Artistic shallow height estimate from the same plate; no painted light added.
float height=value*.58+oxide*.10-pits*.11;
float3 rx=cross(ddy(StableP),N),ry=cross(N,ddx(StableP));float area=dot(ddx(StableP),rx);
float3 relief=abs(area)>1e-8?(rx*ddx(height)+ry*ddy(height))/area:float3(0,0,0);
float3 Normal=normalize(N-relief);
float Roughness=clamp(.72+oxide*.19+pits*.06,.68,.98);
float Metallic=lerp(.68,.01,oxide),AO=1-pits*.14;
