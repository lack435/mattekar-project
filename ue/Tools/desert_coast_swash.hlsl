{
    float2 local = WSDemote(WSSubtract(LWCWorldCm, WSPromote(float3(CoastPage.xy, 0)))).xy * .01;
    float2 uv = (local + .75) / 193.5;
    float4 coast = Texture2DSampleLevel(CoastField, CoastFieldSampler, uv, 0);
    float shore = coast.r * 20. - 8.;
    float tide = .35 * sin(dot(local, float2(.41,.28)) + CoastPhase.x)
        + .27 * sin(dot(local, float2(-.22,.67)) + CoastPhase.y)
        + .12 * sin(dot(local, float2(.90,2.2)) + CoastPhase.z);
    float damp = CoastLayers.r*(1.-smoothstep(4.30,7.95,shore+tide))*coast.a*(1.-saturate(max(Road,max(RoadCoverage,Wear))));
    [branch] if (damp > .001)
    {
        struct SwashGrain
        {
            float hash(int2 cell)
            {
                uint v=uint(cell.x)*1597334677u ^ uint(cell.y)*3812015801u ^ 37927u;
                v=(v^(v>>16))*2246822519u;
                return float((v^(v>>13)) & 65535u)/65535.;
            }
            float value(float2 p, int2 origin, int2 rate)
            {
                // Split the integer world lattice from the local fraction before
                // asking for millimetre-scale grain. Also keeps tile seams exact.
                int2 scaled=origin*rate, base=scaled/100;
                float2 q=(p*rate+(scaled-base*100))*.01;
                int2 i=base+int2(floor(q));
                float2 f=frac(q); f=f*f*(3.-2.*f);
                return lerp(lerp(hash(i),hash(i+int2(1,0)),f.x),
                    lerp(hash(i+int2(0,1)),hash(i+int2(1,1)),f.x),f.y);
            }
        };
        SwashGrain n;
        int2 origin=int2(round(CoastPage.xy*.01));
        float2 inland=coast.gb*2.-1.;
        inland*=rsqrt(max(dot(inland,inland),.0001));
        float2 along=float2(-inland.y,inland.x);
        float2 delta=max(abs(ddx(local)),abs(ddy(local)));
        float footprint=max(delta.x,delta.y);
        float coarse=n.value(local,origin,int2(68,68));
        float grain=(n.value(local,origin,int2(9200,9200))-.5)*(1.-smoothstep(.003,.018,footprint));
        float grit=(n.value(local,origin,int2(910,910))-.5)*(1.-smoothstep(.03,.16,footprint));
        float wash=sin(shore*16.+n.value(local,origin,int2(140,92))*6.+coarse*4.);
        float lamination=wash*(1.-smoothstep(.05,.19,footprint))*(.3+.7*coarse);
        float sheen=1.-smoothstep(1.35,5.5,shore+.45*tide);
        float mottle=(coarse-.5)*.10+grit*.055+grain*.075+lamination*.017;
        float3 compressed=lerp(CoastalColor*float3(.34,.30,.26),float3(.158,.085,.045),.78)*(1.+mottle);
        float2 slope=inland*(.057*lamination+.040*grit)+along*(.034*grain+.024*grit);
        MkOutNormal=normalize(lerp(CoastalNormal,normalize(float3(slope,1.)),damp*.98));
        MkOutNormalCoverage=lerp(CoastalNormalCoverage,1.,damp);
        MkOutCoverage=lerp(CoastalCoverage,1.,damp);
        MkOutRoughness=lerp(CoastalRoughness,lerp(.58,.245,sheen)+.05*grit+.027*lamination,damp);
        MkOutReflectance=lerp(CoastalReflectance,lerp(.25,.49,sheen),damp);
        CoastalColor=lerp(CoastalColor,compressed,damp);
        CoastalWeight=max(CoastalWeight,damp);
    }
}
