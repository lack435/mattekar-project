struct WeepingTreeNoise {
 float hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
 float noise(float2 p) {
  float2 i=floor(p),f=frac(p); f=f*f*(3-2*f);
  return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
              lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);
 }
 float hash3(float3 p) { return frac(sin(dot(p,float3(127.1,311.7,74.7)))*43758.5453); }
 float noise3(float3 p) {
  float3 i=floor(p),f=frac(p); f=f*f*(3-2*f);
  float a=lerp(lerp(hash3(i),hash3(i+float3(1,0,0)),f.x),
               lerp(hash3(i+float3(0,1,0)),hash3(i+float3(1,1,0)),f.x),f.y);
  float b=lerp(lerp(hash3(i+float3(0,0,1)),hash3(i+float3(1,0,1)),f.x),
               lerp(hash3(i+float3(0,1,1)),hash3(i+float3(1,1,1)),f.x),f.y);
  return lerp(a,b,f.z);
 }
};
WeepingTreeNoise n;
if(UV.x<1.5) {
 float2 L=float2(UV.x,1-UV.y);
 float rib=1-smoothstep(.009,.045,abs(L.x-.5));
 float veins=1-smoothstep(.02,.07,abs(frac(L.y*7-abs(L.x-.5)*1.8)-.5));
 float mottling=n.noise(L*float2(12,24));
 float edge=smoothstep(.34,.49,abs(L.x-.5));
 return Color.rgb*(.80+.26*mottling)*(1-.10*veins)*lerp(1.0,1.13,edge)+rib*float3(.004,.007,.0006);
}
// The unioned fork uses one continuous instance-space field. Independent limb
// UV charts cannot meet without a visible seam in their grain or bump relief.
if(MotionMask<.5) {
 float3 P=LocalPosition*.01;
 float spread=4.0*smoothstep(2.7,8.4,P.z);
 P.x-=tanh(P.x*1.5)*spread;
 P.y-=1.5*smoothstep(4.0,10.0,P.z)*exp(-P.x*P.x*.33);
 float3 Q=P*float3(3.8,3.8,.42);
 float warp=n.noise3(Q*float3(.45,.45,1.1));
 Q.xy+=(warp-.5)*1.4;
 float broad=n.noise3(P*float3(1.3,1.3,.27));
 float fiber=n.noise3(Q*float3(14,14,3.2));
 float crack=n.noise3(Q*float3(5.4,5.4,.45));
 float fissure=(1-smoothstep(.19,.34,crack))*smoothstep(.20,.60,n.noise3(P*float3(4,4,1.2)));
 float broken=n.noise3(P*float3(28,28,10.0));
 float3 gray=lerp(float3(.075,.065,.049),float3(.225,.200,.157),broad);
 gray*=.62+.38*fiber+.23*broken;
 return lerp(gray,float3(.028,.023,.017),fissure*.58);
}
// Fine boughs retain their own periodic tube coordinates and follow the wind.
float angle=(UV.x-2)*6.283185307;
float3 C=float3(cos(angle),sin(angle),UV.y);
float warp=(n.noise3(C*float3(3,3,.8))-.5)*2.0;
float grain=n.noise3(C*float3(6,6,1.8));
float groove=(1-smoothstep(.16,.32,grain))*smoothstep(.22,.72,n.noise3(C*float3(8,8,1.6)));
float broad=n.noise3(C*float3(2.8,2.8,.25));
float fiber=n.noise3(C*float3(36,36,1.2));
float chips=n.noise3(C*float3(12,12,5));
float3 gray=lerp(float3(.070,.062,.047),float3(.175,.156,.122),broad);
gray*=.84+.14*fiber+.10*chips;
return lerp(gray,float3(.035,.028,.020),groove*.18);
