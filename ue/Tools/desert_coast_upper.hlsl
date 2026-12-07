{
    float2 sandLocal=WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(CoastPage.xy,0)))).xy*.01;
    float2 uv=(sandLocal+1.5)/195.;
    float4 bed=Texture2DSampleLevel(UpperBeach,UpperBeachSampler,uv,0);
    float coverage=bed.a*CoastLayers.b*(1.-saturate(max(Road,max(RoadCoverage,Wear))));
    [branch] if(coverage>.002)
    {
        // Integer wave vectors repeat continuously across 192 m pages. The
        // baked wind lanes and the lee of each catch break up their crests.
        float2 t=sandLocal*(6.28318530718/192.);
        float windWarp=1.73*sin(dot(t,float2(-14,27)))+1.12*sin(dot(t,float2(7,19)))+.47*sin(dot(t,float2(-4,57)));
        float tongue=sin(dot(t,float2(5,-9))+.7*sin(dot(t,float2(2,6))));
        float2 waveUv=float2(dot(sandLocal,float2(-32,-10)),dot(sandLocal,float2(10,-32)))/192.;
        waveUv+=float2(windWarp*.048+.065*bed.g,.077*sin(dot(t,float2(3,8))));
        float4 relief=Texture2DSampleGrad(WindRipples,WindRipplesSampler,waveUv,ddx(waveUv),ddy(waveUv));
        float2 wideUv=float2(dot(sandLocal,float2(-19,-6)),dot(sandLocal,float2(-6,19)))/192.+float2(.43,.17);
        wideUv+=float2(.036*windWarp,.031*tongue);
        float4 wide=Texture2DSampleGrad(WindRipples,WindRipplesSampler,wideUv,ddx(wideUv),ddy(wideUv));
        wide.g=1.-wide.g;
        relief=lerp(relief,wide,smoothstep(.32,.84,bed.g*.91+.30*bed.r+.18*tongue));
        float ripple=(.29+.71*smoothstep(.11,.80,bed.r))*(1.-.64*bed.b);
        float lip=smoothstep(.26,.82,bed.r)*(.67+.33*tongue);
        float3 saltSand=lerp(float3(.468,.296,.147),float3(.62,.437,.253),saturate(.18+.59*lip+.55*bed.g));
        float3 loose=lerp(CoastalColor,saltSand,.82+.13*bed.g);
        loose*=.96+.10*lip+.10*bed.g+ripple*(.37*(relief.b-.46)+.32*(relief.a-.50));
        float3 packed=lerp(CoastalColor,float3(.302,.194,.103),.54)*(.86+.18*relief.a);
        float3 dry=lerp(loose,packed,saturate(bed.b*.82+(1.-bed.r)*.14));
        float2 wind=float2(-.954,-.30);
        float2 grad=float2(ddx(bed.g),ddy(bed.g));
        float3 tx=ddx(float3(sandLocal,0)),ty=ddy(float3(sandLocal,0));
        float det=tx.x*ty.y-tx.y*ty.x;
        float2 leeSlope=abs(det)>1.e-7 ? float2(ty.y*grad.x-tx.y*grad.y,tx.x*grad.y-ty.x*grad.x)/det : 0.;
        float2 slope=(wind*(relief.r-.5)+float2(-wind.y,wind.x)*(relief.g-.5))*(2.95*ripple);
        float3 normal=normalize(float3(-slope-.41*clamp(leeSlope,-1.,1.),1.));
        CoastalColor=lerp(CoastalColor,dry,coverage);
        MkOutNormal=normalize(lerp(MkOutNormal,normal,coverage));
        MkOutNormalCoverage=lerp(MkOutNormalCoverage,1.,coverage);
        MkOutRoughness=lerp(MkOutRoughness,.88,coverage);
        MkOutCoverage=lerp(MkOutCoverage,1.,coverage);
        MkOutReflectance=lerp(MkOutReflectance,.105,coverage);
        CoastalWeight=max(CoastalWeight,coverage);
    }
}
