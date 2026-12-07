float3 surface=AcBiomeGrassSurface(ExistingColor,ExistingNormal,UV,Tip,Grass,BladeNormal);
float4 data=Texture2DSample(MicroAtlas,MicroAtlasSampler,UV);
float2 detail=(data.gb-.5)*2.;
BladeNormal=normalize(float3(BladeNormal.xy+detail*.86,max(.16,BladeNormal.z)));
float pigment=(data.r-.5)*1.14;
float3 inclusion=(UV.y<.5)?float3(.137,.116,.083):float3(.068,.059,.033);
return max(.001,surface*(1.+pigment)+inclusion*data.a);
