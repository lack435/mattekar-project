struct TwinTreeNoise {
 float hash(float3 p) { return frac(sin(dot(p,float3(127.1,311.7,74.7)))*43758.5453); }
 float noise(float3 p) {
  float3 i=floor(p),f=frac(p);f=f*f*(3-2*f);
  float a=lerp(lerp(hash(i),hash(i+float3(1,0,0)),f.x),
               lerp(hash(i+float3(0,1,0)),hash(i+float3(1,1,0)),f.x),f.y);
  float b=lerp(lerp(hash(i+float3(0,0,1)),hash(i+float3(1,0,1)),f.x),
               lerp(hash(i+float3(0,1,1)),hash(i+1),f.x),f.y);
  return lerp(a,b,f.z);
 }
};
TwinTreeNoise n;
if(UV.x<1.5) {
 float2 L=float2(UV.x,1-UV.y);
 float rib=1-smoothstep(.009,.028,abs(L.x-.5));
 float side=1-smoothstep(.018,.050,abs(frac(L.y*6.0-abs(L.x-.5)*2.1)-.5));
 float grain=n.noise(float3(L*float2(27,35),4));
 float mottling=n.noise(float3(L*float2(7,13),1));
 float edge=smoothstep(.30,.48,abs(L.x-.5));
 return Color.rgb*(.83+.21*mottling+.10*grain)*(1-.12*side)*lerp(1,1.10,edge)
       +rib*float3(.004,.006,.001);
}
float3 P;
float height=LocalPosition.z*.01;
if(MotionMask<.5) {
 P=LocalPosition*.01;
 // A continuous field crosses the organic fork without limb UV chart seams.
 P.x-=tanh(P.x*.40)*2.3*smoothstep(8,18,P.z);
} else {
 float a=(UV.x-2)*6.283185307;
 P=float3(cos(a),sin(a),UV.y);
}
// Corky, broken plates replace the long pale streaks. All large wood uses
// one local field so the swollen old forks have no independent UV seams.
float warp=(n.noise(P*float3(1.2,1.2,.65))-.5)*1.1;
float3 Q=P*float3(5.6,5.6,1.35);Q.xy+=warp;
float plate=n.noise(Q);
float breaks=n.noise(P*float3(2.1,2.1,2.8));
float fissure=(1-smoothstep(.19,.34,plate))*(.55+.45*breaks);
float chips=n.noise(P*float3(24,24,17));
float age=n.noise(P*float3(.78,.78,.55));
float3 bark=lerp(float3(.032,.022,.014),float3(.150,.105,.066),age);
bark*=.65+.39*chips+.20*plate;
bark=lerp(bark,float3(.015,.012,.008),fissure*.86);
float flake=smoothstep(.59,.82,plate)*smoothstep(.38,.70,breaks);
bark=lerp(bark,float3(.185,.161,.119)*(.7+.3*chips),flake*.48);
float anchored=1-step(.5,MotionMask);
float damp=(1-smoothstep(.3,5.5,height))*anchored;
bark*=1-.40*damp;
// Patchy moss climbs the wet lower bole and the recessed bark, with sparse
// old lichen higher up. This is pigment and relief, never emitted light.
float mossField=n.noise(P*float3(1.35,1.35,1.1)+float3(13,2,7));
mossField+=.25*n.noise(P*float3(5.2,5.2,4.3));
float moss=smoothstep(.43,.73,mossField)*(damp*.92+.12*anchored);
moss*=.62+.38*smoothstep(.15,.6,plate);
float3 mossColor=lerp(float3(.015,.028,.006),float3(.067,.102,.022),chips);
bark=lerp(bark,mossColor,moss);
float lichen=smoothstep(.76,.91,n.noise(P*float3(2.8,2.8,1.9)))
             *(1-fissure)*(1-moss)*anchored;
return lerp(bark,float3(.160,.170,.113),lichen*.48);
