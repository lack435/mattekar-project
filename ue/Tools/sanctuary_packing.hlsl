// The upper part of the platform map contains exposed limestone. Its
// grass foot belongs on the platform only. Stagger the layer joins and
// sample the two sides with continuous gradients across each wrap.
// At a shelf the vertex normal can point almost along the wall below
// it. Fade the grazing projection out before its texels turn into lines.
float3 facet = abs(cross(ddx(P),ddy(P)));
facet /= max(length(facet),1e-10);
float3 weights = (pow(abs(N),4.0)+.17*facet)*smoothstep(.29,.65,facet)+1e-6;
weights /= dot(weights,1.0.xxx);
float3 p = P;
p += 4.8*sin(P.yzx*.014+P.zxy*.009) + 2.4*cos(P.zxy*.024);
float2 axis[3] = {
    float2(p.y/229.,.82-p.z*.0039),
    float2(p.x/229.,.82-p.z*.0039),
    p.xy/220.
};
float3 samples[3];
[unroll]
for(int i=0;i<3;i++)
{
    float2 uv = axis[i];
    uv.y += uv.x*.085;
    float2 du = ddx(uv);
    float2 dv = ddy(uv);
    float layer = floor(uv.y/.402);
    uv += float2(.381,-.402)*layer;
    float f = smoothstep(.001,.074,uv.y);
    float3 a = Texture2DSampleGrad(Rock,RockSampler,uv,du,dv).rgb;
    float3 b = Texture2DSampleGrad(Rock,RockSampler,uv+float2(-.381,.402),du,dv).rgb;
    samples[i] = lerp(b,a,f);
}
float3 sx = samples[0];
float3 sy = samples[1];
float3 sz = samples[2];
