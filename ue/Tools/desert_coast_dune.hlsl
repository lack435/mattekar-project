[branch] if (CoastPage.b > .5)
{
    float2 p = WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(CoastPage.xy,0.)))).xy*.01;
    float4 edge = Texture2DSampleLevel(DuneContact,DuneContactSampler,(p+1.5)/195.,0);
    float cover = edge.a*(1.-saturate(max(Road,max(RoadCoverage,Wear))));
    [branch] if (cover>.002)
    {
        // Integer periods repeat across rebased landblock frames. Blend the two
        // shore aspects in texture space so wind changes never stretch the blades.
        float2 t = p*(6.28318530718/192.);
        float2 warp = .08*float2(sin(dot(t,float2(17,13))),sin(dot(t,float2(-11,23))));
        float2 east = float2(dot(p,float2(30,95)),dot(p,float2(95,-30)))/192.+warp;
        float2 west = float2(dot(p,float2(-95,-30)),dot(p,float2(-30,95)))/192.+warp;
        float3 f = lerp(Texture2DSampleGrad(DuneBlade,DuneBladeSampler,west,ddx(west),ddy(west)).rgb,
                        Texture2DSampleGrad(DuneBlade,DuneBladeSampler,east,ddx(east),ddy(east)).rgb,edge.b);
        float fleck = .55*sin(dot(t,float2(31,12)))+.45*sin(dot(t,float2(-16,27)));
        float blade = saturate(f.r*1.35);
        float nativeSand=lerp(1.-saturate(abs(BaseType-10.)),1.-saturate(abs(OverType-10.)),saturate(OverWeight));
        float3 dry=lerp(DuneNativeSand*(1.+.043*fleck),CoastalColor,smoothstep(.64,.98,nativeSand)*.68);
        float3 grass=lerp(lerp(float3(.072,.067,.024),DuneNativeGrass,.69)*(1.+.14*fleck),
                          IncomingColor,(1.-smoothstep(.04,.52,nativeSand))*.86);
        float strandMix=saturate(edge.r+(blade-.42)*edge.g*.58+.075*fleck*edge.g);
        float3 ground=lerp(grass,dry,strandMix);
        float3 litter=lerp(float3(.165,.126,.052),float3(.62,.47,.235),saturate(f.g/max(.16,f.r)));
        ground=lerp(ground,litter,edge.g*saturate(blade*1.19+f.b*.15)*.94);
        float2 down=normalize(lerp(float2(-.954,-.30),float2(.30,.954),edge.b));
        float e=dot(t,float2(148,470)),w=dot(t,float2(-470,-148));
        float relief=lerp(cos(w)*(1.-smoothstep(.55,2.3,fwidth(w))),
                          cos(e)*(1.-smoothstep(.55,2.3,fwidth(e))),edge.b)*strandMix;
        CoastalColor=lerp(CoastalColor,ground*(1.+.047*relief),cover);
        MkOutNormal=normalize(lerp(MkOutNormal,normalize(float3(down*.20*relief,1.)),cover*.74));
        MkOutNormalCoverage=lerp(MkOutNormalCoverage,1.,cover);
        MkOutRoughness=lerp(MkOutRoughness,.85,cover);
        MkOutCoverage=lerp(MkOutCoverage,1.,cover);
        MkOutReflectance=lerp(MkOutReflectance,.11,cover);
        CoastalWeight=max(CoastalWeight,cover);
    }
}
