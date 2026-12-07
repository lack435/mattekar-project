{
    float3 p=WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(2448000.,-2448000.,0.))))*.01;
    float2 page=WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(CoastPage.xy,0)))).xy*.01;
    [branch] if (all(page >= -.75) && all(page <= 192.75))
    {
        float4 site=Texture2DSampleLevel(BluffSite,BluffSiteSampler,(page+1.5)/195.,0);
        float cover=CoastLayers.g*site.r*(1.-saturate(max(Road,max(RoadCoverage,Wear))));
        [branch] if (cover>.002)
        {
            struct BluffField
            {
                float hash(float2 v)
                {
                    float3 a=frac(v.xyx*float3(.1031,.1030,.0973));
                    a+=dot(a,a.yzx+33.33);
                    return frac((a.x+a.y)*a.z);
                }
                float noise(float2 v)
                {
                    float2 i=floor(v), f=frac(v);
                    f=f*f*(3.-2.*f);
                    return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
                        lerp(hash(i+float2(0,1)),hash(i+1.),f.x),f.y);
                }
                // One loose polygonal chip for each displaced seed. Finite bevels
                // and an asymmetric top plane keep the talus from reading as dots.
                float3 spall(float2 uv)
                {
                    float2 cell=floor(uv),f=frac(uv);
                    float3 best=0.;
                    [unroll] for(int j=-1;j<=1;++j) {
                        [unroll] for(int i=-1;i<=1;++i) {
                            float2 ij=float2(i,j), k=cell+ij;
                            float a=hash(k),b=hash(k+9.7),c=hash(k-8.3);
                            float2 v=f-ij-float2(.17+.66*b,.17+.66*c);
                            float angle=6.28*a;float2 dir=float2(cos(angle),sin(angle));
                            float2 q=float2(dot(v,dir),dot(v,float2(-dir.y,dir.x)));
                            q.y*=1.38+.52*c;
                            float dist=max(max(abs(q.x),abs(q.y)),abs(q.x*.71+q.y*.92))+.22*abs(q.x-.36*q.y);
                            float r=.12+.48*b*c;
                            float height=saturate((r-dist)*9.)*(.68+.26*q.y/r-.21*q.x/r);
                            if(height>best.x) best=float3(height,a,b);
                        }
                    }
                    return best;
                }
            };
            BluffField b;
            float3 tx=ddx(p),ty=ddy(p);
            float3 N=normalize(Parameters.TangentToWorld[2]);
            float3 w=pow(abs(N),4.);
            w/=max(dot(w,1.),.001);
            float3 q=p/3.7;
            float4 mx=Texture2DSampleGrad(BluffRelief,BluffReliefSampler,q.yz,ddx(q.yz),ddy(q.yz));
            float4 my=Texture2DSampleGrad(BluffRelief,BluffReliefSampler,q.xz,ddx(q.xz),ddy(q.xz));
            float4 mz=Texture2DSampleGrad(BluffRelief,BluffReliefSampler,q.xy,ddx(q.xy),ddy(q.xy));
            float4 mat=mx*w.x+my*w.y+mz*w.z;
            float3 mineral=Texture2DSampleGrad(BluffBase,BluffBaseSampler,q.yz,ddx(q.yz),ddy(q.yz)).rgb*w.x+
                Texture2DSampleGrad(BluffBase,BluffBaseSampler,q.xz,ddx(q.xz),ddy(q.xz)).rgb*w.y+
                Texture2DSampleGrad(BluffBase,BluffBaseSampler,q.xy,ddx(q.xy),ddy(q.xy)).rgb*w.z;
            float stoneValue=dot(mineral,float3(.299,.587,.114));
            float2 xy=p.xy;
            float along=dot(xy,float2(.74,.673));
            float across=dot(xy,float2(-.673,.74));
            float drift=b.noise(xy*.063+5.);
            float weather=b.noise(float2(along*.075+.014*across,p.z*.118+.033*across));
            float middle=b.noise(float2(along*.36+.06*across,.78*p.z)+3.*drift);
            float large=b.noise(xy*.029-5.);
            float face=smoothstep(.25,.59,site.g+(.5-drift)*.19)*(1.-.83*site.a);
            // Interpolate the projections around the stone, keeping bedding
            // level where the face turns and letting it dip into shoulders.
            float sideA=dot(N.xy,float2(-.673,.74));
            float sideB=dot(N.xy,float2(.74,.673));
            float projection=smoothstep(.14,.90,abs(sideB)-.42*abs(sideA));
            float rz=p.z+1.60*(drift-.5)+.035*along+.49*(weather-.5);
            float2 ua=float2(along*.063,-rz*.085)+float2(.13,.24);
            float2 ub=float2(-across*.069,-rz*.082)+float2(.48,.77);
            float zone=smoothstep(.36,.63,b.noise(xy*.078+float2(24,18))*.70+.30*weather);
            float4 a1=Texture2DSampleGrad(BluffBeds,BluffBedsSampler,ua,ddx(ua),ddy(ua));
            float2 va=ua*float2(-1.31,1.22)+float2(.31,.53);
            float4 a2=Texture2DSampleGrad(BluffBeds,BluffBedsSampler,va,ddx(va),ddy(va));
            float4 b1=Texture2DSampleGrad(BluffBeds,BluffBedsSampler,ub,ddx(ub),ddy(ub));
            float2 vb=ub*float2(-1.22,1.27)+float2(.79,.17);
            float4 b2=Texture2DSampleGrad(BluffBeds,BluffBedsSampler,vb,ddx(vb),ddy(vb));
            float4 beds=lerp(lerp(a1,a2,zone),lerp(b1,b2,zone),projection);
            float flat=smoothstep(.87,.996,N.z)*(1.-.80*face);
            float2 topUv=float2(along*.09,across*.095-rz*.05);
            float4 top=Texture2DSampleGrad(BluffBeds,BluffBedsSampler,topUv,ddx(topUv),ddy(topUv));
            beds=lerp(beds,top,flat);
            // Interbedded sandstone and friable sandy beds. Thickness and continuity
            // vary by bed as well as along the outcrop.
            float z=p.z+.064*along-.038*across+2.8*(drift-.5)+.42*(middle-.5);
            float level=z/5.7+.30*sin(z*.186)+.11*sin(z*.47);
            float layer=floor(level);
            float part=frac(level);
            float2 bandKey=float2(along*.062+across*.012,layer*2.9);
            float endBlend=smoothstep(.19,.74,b.noise(bandKey)+.22*(drift-.5));
            float ledge=exp(-pow((part-.57)/.175,2.))*endBlend;
            float under=exp(-pow((part-.36)/.088,2.))*endBlend;
            float recess=exp(-pow((part-.38)/.195,2.))*endBlend;
            float phase=along/6.7+.093*p.z+.39*b.noise(xy*.16)+.34*sin(p.z*.17+large*2.);
            float jointDist=abs(frac(phase)-.5)*6.7;
            float joint=exp(-jointDist*jointDist/.031)*smoothstep(.61,.79,weather+.17*ledge)*.22;
            float weathered=smoothstep(.34,.72,weather*.56+drift*.26+middle*.18);
            float runoff=b.noise(float2(along*.24+.032*p.z+.2*drift,across*.068+p.z*.044));
            float apron=saturate(1.-face);
            float grit=b.noise(xy*.43+drift*1.3);
            float3 chips=b.spall(float2(along/.68,across/.68)+.22*float2(drift,grit));
            chips.x*=smoothstep(.23,.61,grit*.64+drift*.36);
            float stain=saturate(.28+.64*weathered+.21*(runoff-.5)-.23*site.b);
            float3 rock=lerp(float3(.41,.316,.218),float3(.212,.147,.090),stain);
            rock*=.89+.19*large+.14*(middle-.5)+.18*ledge-.24*under-.08*joint;
            rock=lerp(rock,float3(.433,.341,.242),.29*site.b);
            float3 fan=lerp(float3(.254,.183,.111),float3(.385,.290,.183),drift*.60+grit*.40);
            fan=lerp(fan,lerp(float3(.212,.158,.10),float3(.44,.355,.246),chips.y),chips.x);
            float3 fineChips=b.spall(float2(along,across)*5.4+2.7);
            float gravel=site.a*(.40+.60*smoothstep(.26,.75,drift*.55+grit*.45));
            float3 gravelBed=lerp(float3(.265,.184,.109),float3(.385,.292,.187),grit);
            gravelBed=lerp(gravelBed,lerp(float3(.146,.109,.075),float3(.43,.352,.238),fineChips.y),fineChips.x);
            fan=lerp(fan,gravelBed,gravel*.83);
            float3 stone=lerp(fan,rock,face);
            float capDust=site.b*(.27+.54*smoothstep(.34,.69,large+.20*(weather-.5)))*(1.-.30*face);
            float reliefCover=saturate(.26+.79*face+.31*smoothstep(.42,.76,grit+drift*.15)-.17*site.b)*(1.-.58*capDust)*(1.-.48*site.a);
            float3 bedsLinear=pow(max(beds.rgb,.003),2.2);
            float bedValue=dot(bedsLinear,float3(.299,.587,.114));
            float3 strataTint=lerp(bedValue.xxx,bedsLinear,.36);
            stone*=lerp(1.,clamp(strataTint/.30,.22,2.1),reliefCover);
            stone*=clamp(.85+.64*stoneValue,.78,1.22)*(.94+.06*mat.a);
            stone=lerp(stone,float3(.42,.32,.212)*(.89+.18*drift+.10*(middle-.5)),.36*capDust);
            // Gradient in surface space; both the macro shelves and the kit's
            // triplanar relief follow the actual rake of the ground.
            float height=face*(.24*ledge-.15*recess-.055*joint+.095*middle+.16*weathered)
                +apron*(.038*chips.x+.045*grit+.012*gravel*fineChips.x)+.25*(beds.a-.5)*reliefCover;
            float2 sx=(mx.rg*255.-128.)/127.,sy=(my.rg*255.-128.)/127.,sz=(mz.rg*255.-128.)/127.;
            float3 grad=float3(0.,sx.x,sx.y)*w.x+float3(sy.x,0.,sy.y)*w.y+float3(sz,0.)*w.z;
            float3 rx=cross(ty,N),ry=cross(N,tx);
            float denom=dot(tx,rx);
            float3 slope=(rx*(ddx(height)+.65*dot(grad,tx))+ry*(ddy(height)+.65*dot(grad,ty)))/
                (abs(denom)>.000001?denom:1.);
            float3 wn=normalize(N-slope*min(1.,.86/max(.001,length(slope))));
            float3 tn=normalize(float3(dot(wn,Parameters.TangentToWorld[0]),dot(wn,Parameters.TangentToWorld[1]),dot(wn,N)));
            MkOutNormal=normalize(lerp(IncomingNormal,tn,cover));
            MkOutNormalCoverage=lerp(IncomingNormalCoverage,1.,cover);
            MkOutCoverage=lerp(IncomingCoverage,1.,cover);
            MkOutRoughness=lerp(IncomingRoughness,clamp(.62+.27*mat.b+.065*apron,.68,.96),cover);
            MkOutReflectance=lerp(MkOutReflectance,.13,cover);
            CoastalColor=lerp(IncomingColor,stone,cover);
            CoastalWeight=max(CoastalWeight,cover);
        }
    }
}
