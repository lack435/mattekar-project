{
    // Anchor the whole study before demoting world position. Every tile samples the same metre grid.
    float3 p=WSDemote(WSSubtract(LWCWorldCm,WSPromote(float3(1881600.,-422400.,0.))))*.01;
    float2 kinds=float2(round(BaseType),round(OverType));
    float sed=lerp((float)(kinds.x==13.),(float)(kinds.y==13.),saturate(OverWeight));
    float hard=lerp((float)(kinds.x==0.),(float)(kinds.y==0.),saturate(OverWeight));
    float2 secondary=float2(kinds.x==8. || kinds.x==9. || kinds.x==11. || kinds.x==2.,
                            kinds.y==8. || kinds.y==9. || kinds.y==11. || kinds.y==2.);
    float2 pageXY=p.xy*float2(1.,-1.)/192.;
    float2 contextUV=(frac(pageXY)*64.+1.)/66.;
    float4 field=Texture2DSampleLevel(RidgeContext,RidgeContextSampler,contextUV,0.);
    float4 mountainSurface=Texture2DSampleLevel(RidgeBank,RidgeBankSampler,contextUV,0.);
    float weight=field.a*saturate(Strength)*(1.-saturate(max(max(Road,RoadCoverage),max(Wear,Volcanic))));
    float3 viewPosition=GetTranslatedWorldPosition(Parameters);
    float3 dx=ddx(viewPosition)*.01,dy=ddy(viewPosition)*.01;
    [branch] if(weight>.002)
    {
        struct RidgeField {
            float hash(int2 k) {
                uint a=uint(k.x)*1597334677u ^ uint(k.y)*3812015801u;
                a=(a^(a>>16))*2246822519u;
                return float((a^(a>>13))&65535u)/65535.;
            }
            float noise(float2 q) {
                int2 k=int2(floor(q)); float2 f=frac(q); f=f*f*(3.-2.*f);
                return lerp(lerp(hash(k),hash(k+int2(1,0)),f.x),
                            lerp(hash(k+int2(0,1)),hash(k+1),f.x),f.y);
            }
            float3 flakes(float2 q) {
                int2 k=int2(floor(q)); float2 f=frac(q);
                float3 best=0.;
                [unroll] for(int j=-1;j<=1;j++) {
                    [unroll] for(int i=-1;i<=1;i++) {
                        int2 ij=int2(i,j), key=k+ij;
                        float h=hash(key),u=hash(key+19),v=hash(key-27);
                        float2 d=f-ij-lerp(.17,.83,float2(h,v));
                        float2 axis=normalize(float2(.43+u*.62,v*1.74-.85));
                        float2 s=float2(dot(d,axis),dot(d,float2(-axis.y,axis.x))*(1.55+.85*u));
                        float edge=max(max(abs(s.x),abs(s.y)),abs(.73*s.x+.70*s.y))+.16*abs(s.x+.4*s.y);
                        float radius=.12+.35*h*v;
                        float top=saturate((radius-edge)*11.)*(.81-.24*s.x+.19*s.y);
                        if(top>best.x) best=float3(top,u,v);
                    }
                }
                return best;
            }
            float4 slab(float3 q) {
                int3 k=int3(floor(q)); float3 f=frac(q);
                float first=12.,second=12.,seed=0.; float3 v1=0.,v2=0.;
                [unroll] for(int z=-1;z<=1;z++){
                    [unroll] for(int y=-1;y<=1;y++){
                        [unroll] for(int x=-1;x<=1;x++){
                            int3 offset=int3(x,y,z), cell=k+offset;
                            int2 key=cell.xy+int2(313,-57)*cell.z;
                            float h=hash(key);
                            float3 d=float3(offset)+.10+.80*float3(h,hash(key+97),hash(key+211))-f;
                            float dd=dot(d,d);
                            if(dd<first){second=first;v2=v1;first=dd;v1=d;seed=h;}
                            else if(dd<second){second=dd;v2=d;}
                        }
                    }
                }
                float3 edge=v2-v1;
                return float4(.5*(second-first)/max(.001,length(edge)),seed,
                              edge.z/max(.001,length(edge)),v1.z);
            }
        };
        RidgeField rock;
        float3 n=normalize(Parameters.TangentToWorld[2]); float hardness=hard/max(sed+hard,.001);
        float3 triCross=cross(dx,dy);
        float triLen2=dot(triCross,triCross);
        float geomUp=(triLen2>1.e-18)?abs(triCross.z)*rsqrt(triLen2):abs(n.z);
        float flatFloor=smoothstep(.84,.97,geomUp);
        float smoothUp=abs(n.z);
        float smoothSteep=1.-smoothstep(.72,.967,smoothUp);
        float up=max(smoothUp,geomUp*flatFloor);
        float steep=1.-smoothstep(.72,.967,up);
        float along=dot(p.xy,float2(.82,.5724)), across=dot(p.xy,float2(-.5724,.82));
        float2 strike=float2(along,across);
        float macro=rock.noise(strike/72.+16.4);
        float flow=rock.noise(float2(along*.048,across*.015+p.z*.033));
        float worn=rock.noise(strike/18.+macro*1.7);
        float2 drift=float2(flow-.5,macro-.5)*26.+float2(worn-.5,flow-.5)*7.;
        // Both charts carry elevation on V. A top chart on pitched stone turns the
        // bedding ninety degrees; the scree below supplies the crown's top projection.
        float2 sides=pow(abs(n.xy),3.);
        float sideA=sides.x/max(1.e-6,sides.x+sides.y);
        float3 q=float3(p.xy*.033,(p.z+.079*along-.047*across)*.048+.31*macro+.11*worn);
        float3 gx=float3(dx.xy*.033,dx.z*.048),gy=float3(dy.xy*.033,dy.z*.048);
        float4 tx=Texture2DSampleGrad(RidgeBeds,RidgeBedsSampler,q.yz+float2(.33,.28),gx.yz,gy.yz);
        float4 ty=Texture2DSampleGrad(RidgeBeds,RidgeBedsSampler,q.xz*float2(-.81,1.12),gx.xz*float2(-.81,1.12),gy.xz*float2(-.81,1.12));
        float4 bed=lerp(ty,tx,sideA);
        float2 wallUV=lerp(q.xz*float2(-.81,1.12),q.yz+float2(.33,.28),sideA);
        float2 altUV=float2(-1.34*wallUV.x+.13*wallUV.y,.08*wallUV.x+1.32*wallUV.y)+float2(.27,.47);
        float4 brokenBed=Texture2DSampleGrad(RidgeBeds,RidgeBedsSampler,altUV,ddx(altUV),ddy(altUV));
        bed=lerp(bed,brokenBed,.22+.50*smoothstep(.33,.72,worn+.12*(macro-.5)));
        float grain=dot(bed.rgb,float3(.30,.59,.11));
        float z=p.z+.068*along-.041*across+6.5*(macro-.5)+1.35*(worn-.5);
        float level=z/6.8+.21*sin(z*.115+1.8*macro);
        float course=floor(level), phase=frac(level);
        float breakUp=rock.noise(float2(along/33.+across*.006+.9*macro,course*3.73+.6*flow));
        float exposure=steep*smoothstep(.31,.64,.48*breakUp+.34*flow+.18*worn);
        float lip=exp(-pow((phase-.52)/.16,2.));
        float recess=exp(-pow((phase-.33)/.12,2.));
        float jointCoord=(.067*along+.041*across)+p.z*.037+1.3*macro+.5*worn+.18*course;
        float joint=1.-smoothstep(.016,.070,abs(frac(jointCoord)-.5));
        joint*=smoothstep(.30,.65,flow+.40*(breakUp-.5))*(1.-smoothstep(.78,.98,phase));
        float facet=rock.noise(float2(along*.064+p.z*.027,across*.047+.12*z)+macro);
        float toe=(1.-smoothstep(.30,.86,steep))*(.53+.47*smoothstep(.20,.76,worn+.38*(flow-.5)));
        float2 ground=strike+float2(11.3,-7.1);
        float foot=max(length(dx),length(dy));
        float wallClose=1.-smoothstep(.01,.08,foot);
        float2 microUV=wallUV*4.5;
        float2 microDx=ddx(microUV),microDy=ddy(microUV);
        float wallMicro=.22;
        [branch] if(wallClose>.001 && steep>.001) {
            float3 microSample=Texture2DSampleGrad(RidgeBreccia,RidgeBrecciaSampler,microUV,microDx,microDy).rgb;
            wallMicro=dot(microSample,float3(.30,.59,.11));
        }
        float chipWeight=(1.-smoothstep(.10,.45,foot))*toe;
        float3 chip=0.,largeFlake=0.;
        [branch] if(chipWeight>.001) {
            chip=rock.flakes(ground*2.55);
            largeFlake=rock.flakes(float2(ground.x*.74+.22*ground.y,ground.y*.80)+17.4);
        }
        float coarseGrit=rock.noise(ground*1.35);
        float fine=(rock.noise(ground*15.)-.5)*(1.-smoothstep(.015,.074,foot));
        float3 coords=float3((along+.34*z)/24.,(across-.21*z)/19.,z/4.);
        coords.xy+=float2(1.1*macro,-.60*worn);
        // Weathering interrupts the fractures and blends cell pigment into the host rock.
        float weather=rock.noise(strike*.31+float2(.11*z,-.08*z));
        coords+=float3(.16*(facet-.5),.12*(worn-.5),.24*(weather-.5));
        float4 block=rock.slab(coords);
        float interior=smoothstep(.025,.24,block.x);
        float exposurePatch=smoothstep(.37,.72,.50*facet+.32*weather+.18*flow);
        block.y=lerp(.57*worn+.43*facet,block.y,.32*interior);
        block.w*=.32*interior;
        // Isolated groups of tilted slabs. Fractures die into matrix between exposures.
        float cluster=smoothstep(.24,.70,.50*flow+.27*worn+.23*facet);
        float plateWeight=steep*(.12+.75*cluster)*smoothstep(.12,.65,.52*block.y+.48*flow);
        float directed=smoothstep(-.23,.72,block.z);
        float crack=(1.-smoothstep(.005,.046,block.x))*lerp(.16,.82,directed)*exposurePatch;
        float rim=smoothstep(.018,.060,block.x)*(1.-smoothstep(.060,.12,block.x))*directed*exposurePatch;
        float plane=clamp(.70+.40*block.y-.22*block.w,.46,1.23);
        float3 matrix=lerp(float3(.054,.049,.044),float3(.155,.131,.099),macro*.54+flow*.46);
        float3 ribs=lerp(float3(.102,.087,.075),float3(.238,.194,.147),.58*macro+.42*facet);
        float3 dark=lerp(float3(.046,.043,.047),float3(.124,.106,.094),.51*macro+.49*facet);
        float3 face=lerp(ribs,dark,hardness);
        float textureValue=clamp(grain/.213,.30,2.40);
        face*=lerp(1.,textureValue,.29+.39*cluster);
        face*=lerp(1.,clamp(bed.rgb/max(grain,.015),.7,1.3),.24);
        face*=lerp(1.,clamp(wallMicro/.213,.70,1.35),.24*wallClose);
        face*=1.+exposure*(.24*lip-.22*recess)-steep*.13*joint+.34*(facet-.5);
        face*=lerp(1.,plane*(1.-.58*crack)+rim*(.24+.26*saturate(block.z)),plateWeight);
        float outcrop=smoothstep(.57,.79,flow*.56+facet*.26+worn*.18);
        face*=.81+.39*outcrop+.18*smoothstep(.65,.86,block.y)*cluster;
        float2 ds=float2(dot(dx.xy,float2(.82,.5724)),dot(dx.xy,float2(-.5724,.82)));
        float2 dt=float2(dot(dy.xy,float2(.82,.5724)),dot(dy.xy,float2(-.5724,.82)));
        float3 deposit=Texture2DSampleGrad(RidgeBreccia,RidgeBrecciaSampler,ground/6.7,ds/6.7,dt/6.7).rgb;
        float3 patch=Texture2DSampleGrad(RidgeBreccia,RidgeBrecciaSampler,(ground.yx+1.9)/7.2,ds.yx/7.2,dt.yx/7.2).rgb;
        deposit=lerp(deposit,patch,smoothstep(.32,.72,worn));
        float3 gravel=Texture2DSampleGrad(RidgeTalus,RidgeTalusSampler,(ground+1.)/2.8,ds/2.8,dt/2.8).rgb;
        float fans=toe*saturate(smoothstep(.43,.70,worn*.51+flow*.32+coarseGrit*.17)+.75*smoothSteep);
        float3 soil=lerp(matrix,dark*.85,hardness)*(.90+.20*worn);
        float depositValue=dot(deposit,float3(.30,.59,.11));
        soil*=clamp(.89+.68*(depositValue-.18),.76,1.16);
        float3 toeRock=lerp(ribs,dark,hardness)*clamp(.78+.65*(depositValue-.18),.68,1.15);
        soil=lerp(soil,toeRock,.55*smoothSteep*(1.-steep));
        float gravelValue=dot(gravel,float3(.30,.59,.11));
        soil=lerp(soil,deposit*float3(.63,.61,.60),.26);
        soil=lerp(soil,clamp(gravel,.025,.57)*float3(.60,.59,.58),.54*fans);
        soil*=.78+.40*smoothstep(.30,.78,worn*.58+flow*.42);
        float3 shaleLight=float3(.33,.25,.18),shaleDark=float3(.048,.039,.035);
        soil=lerp(soil,lerp(shaleDark,shaleLight,chip.y),.35*chipWeight*chip.x);
        float islands=smoothstep(.32,.65,worn+.19*(coarseGrit-.5));
        float buried=smoothstep(.13,.66,largeFlake.x);
        soil=lerp(soil,lerp(shaleDark,shaleLight,.22+.70*largeFlake.z),.57*chipWeight*islands*buried);
        float wall=smoothstep(.19,.83,steep)*(.84+.16*cluster);
        float3 pigment=lerp(soil,face,wall);
        // A broken top projection supplies shelf pavement with no vertical stretch.
        float pavement=smoothstep(.42,.70,flow*.49+worn*.32+macro*.19)*(1.-wall);
        float topSeam=(1.-smoothstep(.012,.08,block.x))*exposurePatch;
        float3 top=lerp(float3(.076,.067,.059),float3(.225,.194,.151),block.y*.52+worn*.48);
        top*=(.84+.27*plane)*(1.-.34*topSeam)*clamp(.90+.55*(depositValue-.20),.72,1.30);
        pigment=lerp(pigment,top,pavement*.68);
        // Class transitions follow the original valley, with rock debris shared
        // by the pasture fringe, the aprons and the low gravel shore.
        float apronWear=.49*worn+.33*flow+.18*macro;
        float grass=smoothstep(.12,.82,field.g+.25*(flow-.5)+.13*(worn-.5));
        float3 earth=lerp(float3(.072,.056,.042),float3(.170,.139,.105),apronWear);
        earth*=clamp(.68+.56*gravelValue+.91*depositValue,.66,1.2);
        float3 turf=lerp(float3(.020,.027,.019),float3(.082,.094,.052),.58*flow+.42*worn);
        float3 apron=lerp(earth,turf,grass);
        // Break up the exposed soil along the slope with short rock and gravel pockets.
        float2 fanUV=float2(.56*along+.82*across, -.82*along+.56*across);
        float2 bend=float2(rock.noise(fanUV/26.+8.7),rock.noise(fanUV/19.-13.2))-.5;
        float2 pocket=fanUV+7.*bend;
        float drainage=.62*rock.noise(pocket*float2(.071,.047)+4.1)
                      +.38*rock.noise(float2(pocket.y*.082+pocket.x*.025,pocket.x*.063)-11.7);
        float wash=smoothstep(.45,.71,apronWear+steep*.08+.21*(drainage-.5));
        apron=lerp(apron,soil*.79,wash*(.74-.47*grass));
        apron*=.84+.25*smoothstep(.24,.76,.55*worn+.45*drainage)+.07*macro;
        float braid=rock.noise(pocket*float2(.14,.093)+3.4*bend);
        float fanField=.39*drainage+.27*flow+.22*braid+.12*worn;
        float ribsBelow=smoothstep(.43,.72,fanField)*(.36+.64*steep)*(1.-.80*grass);
        float edgeOfSpur=(1.-smoothstep(.012,.115,block.x))*exposurePatch;
        float3 splinter=lerp(float3(.055,.049,.044),float3(.23,.201,.161),
                             saturate(.49*block.y+.40*braid+.16*(facet-.5)));
        splinter*=clamp(.72+.34*plane+.40*(grain-.22)-.34*edgeOfSpur,.44,1.24);
        apron=lerp(apron,splinter,.69*ribsBelow);
        float beach=1.-smoothstep(.68,1.,mountainSurface.r);
        float3 shingle=lerp(float3(.058,.066,.065),float3(.145,.151,.139),.48*macro+.52*flow);
        shingle*=clamp(.74+1.07*gravelValue+.35*depositValue,.66,1.36);
        apron=lerp(apron,shingle,beach);
        float toeBreak=smoothstep(.26,.82,smoothSteep+.24*(worn-.5)+.14*(flow-.5));
        float rockCover=max(smoothstep(.16,.78,field.r+.28*(flow-.5)+.15*(facet-.5)+.16*smoothSteep),
                            toeBreak*.92);
        pigment=lerp(apron,pigment,rockCover);
        // Low, wind-matted turf across the river hillside. The patch edges cross terrain faces.
        float2 hillXY = p.xy * float2(1., -1.);
        float hillExtent=mountainSurface.a;
        [branch] if (hillExtent > .001) {
            float2 meadowUV = float2(.84*hillXY.x+.54*hillXY.y,-.54*hillXY.x+.84*hillXY.y);
            float2 warp = float2(rock.noise(meadowUV/20.+13.),rock.noise(meadowUV/18.-7.))-.5;
            float2 swale = meadowUV + 9.*warp;
            float spread = rock.noise(swale*float2(.044,.062)+8.3);
            float lobes = rock.noise(swale*float2(.13,.18)-9.6);
            float tufts = rock.noise(meadowUV*.73+2.9);
            float mantle = smoothstep(.36,.64,.58*spread+.27*lobes+.15*tufts);
            float straw = saturate(.49*lobes+.33*tufts+.18*worn);
            float3 matColor = lerp(float3(.033,.042,.016),float3(.103,.099,.044),straw);
            matColor *= .77+.42*tufts+.34*depositValue+.11*fine;
            // Deepen the rooted olive centers while preserving the dry tips.
            matColor *= lerp(float3(1.,1.,1.), float3(.76,.88,.68), mantle);
            pigment=lerp(pigment,matColor,hillExtent*mantle*.88*(1.-.78*rockCover));
        }
        // Mineral river beach. Both chart channels are distances in metres on the native XY grid.
        float bankCover=0., bankRelief=0., bankWet=0.;
        float2 bankXY=p.xy*float2(1.,-1.);
        [branch] if(mountainSurface.r<.997) {
            float2 bankData=mountainSurface.rg;
            float reach=1.;
            float shore=bankData.r*47.-8.;
            float footDistance=bankData.g*39.;
            float sandClass=lerp(float(kinds.x==11.),float(kinds.y==11.),saturate(OverWeight));
            bankCover=(1.-smoothstep(25.,38.,shore))*max(.55,sandClass);
            float bankWorn=rock.noise(bankXY*.16+13.9);
            float scatter=rock.noise(bankXY*.63-5.8);
            float grit=rock.noise(bankXY*3.1+scatter);
            float strand=shore+.85*(scatter-.5)+2.2*(bankWorn-.5);
            bankWet=(1.-smoothstep(.55,3.65,strand))*(1.-smoothstep(.65,2.1,p.z));
            float washBar=(1.-smoothstep(1.0,3.25,abs(strand-(4.8+1.6*(worn-.5)))))
                         *(.40+.60*smoothstep(.26,.70,bankWorn+.23*(scatter-.5)));
            float slopeFoot=(1.-smoothstep(2.5,15.,footDistance))*smoothstep(3.7,9.0,strand);
            float drifts=smoothstep(.40,.73,.49*bankWorn+.32*scatter+.19*worn+.14*slopeFoot);
            float coarse=saturate(.96*washBar+.80*slopeFoot*drifts+.57*drifts);
            float2 bedUV=bankXY*.78+float2(6.4,-11.2);
            float3 gritTile=Texture2DSampleGrad(RidgeTalus,RidgeTalusSampler,bedUV,
                                 dx.xy*float2(.78,-.78),dy.xy*float2(.78,-.78)).rgb;
            float gritValue=dot(gritTile,float3(.30,.59,.11));
            float3 fines=lerp(float3(.115,.103,.081),float3(.204,.176,.134),
                              .45*worn+.34*bankWorn+.21*scatter);
            fines*=clamp(.73+.85*gritValue+.31*depositValue+.14*(grit-.5),.65,1.18);
            float3 lag=lerp(float3(.057,.055,.051),float3(.132,.120,.100),.62*scatter+.38*bankWorn);
            float3 gravelBed=lerp(fines,lag*(.84+.91*gritValue),coarse*.88);
            float detail=1.-smoothstep(.035,.21,foot);
            [branch] if(detail>.001 && bankCover>.001) {
                struct BankGravel {
                    float3 pebble(float2 q) {
                        int2 cell=int2(floor(q));
                        float2 f=frac(q);
                        float3 best=0.;
                        RidgeField field;
                        [unroll] for(int j=-1;j<=1;j++) {
                            [unroll] for(int i=-1;i<=1;i++) {
                                int2 offset=int2(i,j), key=cell+offset;
                                float a=field.hash(key),b=field.hash(key+73),tone=field.hash(key-39);
                                float2 d=f-offset-float2(.12+.76*a,.13+.74*b);
                                float sn,cs;sincos(6.28318*b,sn,cs);
                                float2 uv=float2(dot(d,float2(cs,sn)),dot(d,float2(-sn,cs)))/
                                          float2(.27+.33*tone,.20+.24*a);
                                float shape=dot(uv,uv)+.20*abs(uv.x*.62+uv.y)+.10*uv.x*uv.y;
                                float mask=1.-smoothstep(.73,1.02,shape);
                                float h=mask*(.44+.48*saturate(1.-shape)+.08*uv.x);
                                if(h>best.x)best=float3(h,mask,tone);
                            }
                        }
                        return best;
                    }
                } stones;
                float2 grainXY=bankXY+.026*float2(scatter,grit);
                float3 pea=stones.pebble(grainXY*9.5);
                float3 cobble=stones.pebble(float2(.85*grainXY.x+.52*grainXY.y,
                                                    -.52*grainXY.x+.85*grainXY.y)*3.65-13.);
                float cobbles=coarse*smoothstep(.25,.77,.62*scatter+.38*grit);
                float3 stone=lerp(float3(.063,.061,.057),float3(.243,.228,.197),pea.z);
                stone=lerp(stone,stone*float3(1.15,.94,.79),smoothstep(.73,.95,pea.z));
                gravelBed=lerp(gravelBed,stone*(.83+.40*grit),detail*pea.y*(.18+.72*coarse));
                float3 clast=lerp(float3(.071,.076,.074),float3(.254,.233,.195),cobble.z);
                gravelBed=lerp(gravelBed,clast*(.84+.36*grit),detail*cobble.y*cobbles);
                bankRelief=detail*(.009*pea.x*(.18+.72*coarse)+.024*cobble.x*cobbles);
            }
            gravelBed*=lerp(float3(1.,1.,1.),float3(.48,.52,.55),bankWet);
            pigment=lerp(pigment,gravelBed,bankCover);
        }

        float shaleNear=0.,shaleHeight=0.;
        // A shale fan fed by the cleft above the river; all relief is painted on the native slope.
        float riverNorth=-p.y;
        if(mountainSurface.b>.001) {
            float drop=-p.z;
            float travel=1.-steep;
            float lateral=along*.83+across*.31;
            float2 section=float2(lateral,drop);
            float drift=rock.noise(section*float2(.091,.054)+9.);
            float rubble=rock.noise(section*.23-.7);
            float ray=lateral*.03;
            float tongue=rock.noise(float2(lateral*.113,drop*.045)+.65*drift);
            float shoulder=1.-mountainSurface.b;
            float cover=mountainSurface.b*(1.-.65*mountainSurface.a)*(1.-flatFloor);
            float ribbons=smoothstep(.28,.71,.73*tongue+.27*drift);
            float fines=rock.noise(section*float2(.76,.38)+11.6);
            float3 shale=lerp(float3(.048,.049,.052),float3(.142,.141,.135),
                              .51*ribbons+.31*rubble+.18*fines);
            shale*=clamp(.78+.76*depositValue+.64*gravelValue,.79,1.29);
            float tail=smoothstep(.37,.94,travel);
            float3 fragments=rock.flakes(float2(.25*lateral+.058*drop,.21*drop)+7.6);
            float3 splinters=rock.flakes(float2(.57*lateral-.14*drop,.43*drop)-13.);
            float lanes=smoothstep(.40,.72,.44*drift+.36*tongue+.20*fines);
            float3 shard=lerp(float3(.085,.079,.070),float3(.41,.369,.301),.18+.82*fragments.y);
            shale=lerp(shale,shard,smoothstep(.06,.64,fragments.x)*(.56+.38*tail)*(.45+.55*lanes));
            shale+=float3(.125,.114,.097)*splinters.x*(.32+.68*lanes);
            // Broken trains of light shale interrupt the darker material in the chute.
            float train=rock.noise(float2(ray*9.1+1.2*drift,drop*.070)+19.);
            float lag=smoothstep(.46,.71,train+.13*(rubble-.5));
            shale*=.78+.32*ribbons+.34*lag*tail;
            float margin=smoothstep(.66,.79,shoulder)*(1.-smoothstep(.79,.96,shoulder));
            shale+=float3(.060,.050,.037)*margin*smoothstep(.34,.65,tongue)*tail;
            float bank=smoothstep(.56,.85,shoulder)*(1.-smoothstep(.88,1.07,shoulder));
            shale+=float3(.030,.024,.015)*bank*ribbons*tail;
            float distanceM=.01*GetPixelDepth(Parameters);
            float closeWeight=1.-smoothstep(24.,76.,distanceM);
            [branch] if(closeWeight>.001 && cover>.001) {
                // Metres across and up the face. Triplanar side chart avoids degeneracy on any facing.
                float2 surface=lerp(float2(p.x,p.z),float2(riverNorth,p.z),sideA);
                float2 jitter=float2(rock.noise(surface*1.13),rock.noise(surface*1.27+4.2))-.5;
                float2 atlas=surface*float2(.48,.55)+.16*jitter;
                float2 atlasDx=lerp(float2(dx.x,dx.z),float2(-dx.y,dx.z),sideA)*float2(.48,.55);
                float2 atlasDy=lerp(float2(dy.x,dy.z),float2(-dy.y,dy.z),sideA)*float2(.48,.55);
                float3 finesBed=Texture2DSampleGrad(RidgeBreccia,RidgeBrecciaSampler,atlas,atlasDx,atlasDy).rgb;
                float bedLuma=dot(finesBed,float3(.30,.59,.11));
                struct ShaleDebris {
                    // The strongest exposed flake owns a pixel. A sloping top, chipped corner
                    // and narrow bevel share one height profile for both color and lighting.
                    float4 clasts(float2 q) {
                        int2 cell=int2(floor(q));
                        float2 f=frac(q);
                        float4 best=0.;
                        RidgeField field;
                        [unroll] for(int j=-1;j<=1;j++) {
                            [unroll] for(int i=-1;i<=1;i++) {
                                int2 offset=int2(i,j),key=cell+offset;
                                float a=field.hash(key), b=field.hash(key+23), tint=field.hash(key-61);
                                float2 delta=f-float2(offset)-float2(.08+.84*a,.10+.80*b);
                                float angle=6.28318*field.hash(key+137);
                                float sn,cs;sincos(angle,sn,cs);
                                float2 uv=float2(dot(delta,float2(cs,sn)),dot(delta,float2(-sn,cs)));
                                uv/=float2(.14+.34*tint,.105+.19*field.hash(key-59));
                                // Intersect tilted cleavage planes; their corners break at different depths.
                                float edge=min(.98-abs(uv.x+.11*uv.y),.96-abs(uv.y+.21*uv.x));
                                edge=min(edge,.91-.77*uv.x-(.54+.37*b)*uv.y);
                                edge=min(edge,.87+(.57+.39*a)*uv.x+.75*uv.y);
                                edge=min(edge,.99-.68*uv.x+.74*uv.y);
                                edge=min(edge,.94+.70*uv.x-.61*uv.y);
                                edge-=.046*abs(frac(uv.x*2.3+.54*uv.y+b)-.5);
                                float face=smoothstep(-.12,.19,edge);
                                float relief=face*(.52+.18*uv.y+.12*uv.x+.22*smoothstep(.02,.40,edge));
                                if(relief>best.x) best=float4(relief,face,tint,uv.y);
                            }
                        }
                        return best;
                    }
                } debris;
                float2 planeUV=surface+.045*jitter;
                float4 chips=debris.clasts(planeUV*4.35);
                float4 plates=debris.clasts(float2(.84*planeUV.x+.54*planeUV.y,
                                                   -.54*planeUV.x+.84*planeUV.y)*1.72+23.4);
                float pavement=smoothstep(.23,.71,.64*rubble+.36*rock.noise(surface*.68));
                float largeMask=plates.y*pavement;
                float coarsePatch=smoothstep(.10,.72,fragments.x);
                float3 closeBed=lerp(float3(.051,.049,.047),float3(.127,.125,.121),
                                     .47*ribbons+.32*rubble+.21*fines);
                closeBed*=clamp(.60+1.50*bedLuma+.36*gravelValue,.59,1.29);
                closeBed*=.88+.16*lag+.12*coarsePatch;
                float3 chipColor=lerp(float3(.069,.065,.062),float3(.186,.182,.172),chips.z);
                float3 plateColor=lerp(float3(.082,.080,.079),float3(.208,.203,.191),plates.z);
                float cleavage=rock.noise(float2(surface.x*18.+surface.y*3.,surface.y*7.)+2.1*jitter);
                float split=.78+.29*cleavage+.34*(bedLuma-.16);
                closeBed=lerp(closeBed,chipColor*split*(.90+.17*chips.w),chips.y*.90);
                closeBed=lerp(closeBed,plateColor*split*(.87+.20*plates.w),largeMask*.93);
                shale=lerp(shale,closeBed,closeWeight);
                shaleNear=cover*closeWeight;
                float shaleFilter=1.-smoothstep(.02,.12,foot);
                shaleHeight=(lerp(.006*chips.x,.012*plates.x,pavement*plates.y)+.005*bedLuma)*shaleFilter;
            }
            pigment=lerp(pigment,shale,cover*lerp(.78,.97,ribbons));
        }

        // Fine grass lies along the slope. Let rock, shale and the mineral bank
        // keep their own relief wherever those surfaces break through the turf.
        // Fade out on steep walls and past mid-range where combed blades alias.
        float fiberWeight=hillExtent*(.78+.22*grass)*(1.-rockCover)*(1.-bankCover)*(1.-shaleNear)
                         *smoothstep(.52,.82,smoothUp)
                         *(1.-smoothstep(6.,18.,GetPixelDepth(Parameters)*.01));
        float fiberHeight=0.;
        [branch] if(fiberWeight>.001) {
            float2 slopeUV=float2(along,across+.45*p.z);
            float2 warp=float2(rock.noise(slopeUV*.48+17.),rock.noise(slopeUV*.51-8.))-.5;
            float2 tile=(slopeUV+.32*warp)/1.48;
            float2 ux=float2(dot(dx.xy,float2(.82,.5724)),dot(dx.xy,float2(-.5724,.82))+.45*dx.z)/1.48;
            float2 uy=float2(dot(dy.xy,float2(.82,.5724)),dot(dy.xy,float2(-.5724,.82))+.45*dy.z)/1.48;
            float3 fiber=Texture2DSampleGrad(RidgeTurf,RidgeTurfSampler,tile,ux,uy).rgb;
            float2x2 turn=float2x2(.64,-.77,.77,.64);
            float3 crossed=Texture2DSampleGrad(RidgeTurf,RidgeTurfSampler,mul(turn,tile)*1.13+3.78,
                                               mul(turn,ux)*1.13,mul(turn,uy)*1.13).rgb;
            fiber=lerp(fiber,crossed,smoothstep(.30,.68,rock.noise(slopeUV*.84+5.7)));
            float3 moss=lerp(float3(.033,.043,.017),float3(.093,.100,.049),.56*worn+.44*flow);
            float3 litter=float3(.129,.099,.055);
            float3 leaf=lerp(moss,litter,.69*smoothstep(.23,.82,fiber.g));
            leaf*=clamp(.64+.72*fiber.r,.64,1.32);
            // Centimetre-scale blades resolve at the foot. The larger flattened fans
            // group them into readable straw tips and darker bases at follow distance.
            float2 layUV=(slopeUV+.42*warp)/4.8;
            float2 lx=ux*(1.48/4.8), ly=uy*(1.48/4.8);
            float fan=Texture2DSampleGrad(RidgeTurf,RidgeTurfSampler,layUV,lx,ly).a;
            float fanCross=Texture2DSampleGrad(RidgeTurf,RidgeTurfSampler,mul(turn,layUV)*.91+1.64,
                                               mul(turn,lx)*.91,mul(turn,ly)*.91).a;
            float lay=lerp(fan,fanCross,smoothstep(.41,.58,rock.noise(slopeUV*.82+3.9)));
            float cover=.66*rock.noise(slopeUV*1.65+warp)+.34*rock.noise(slopeUV*4.25-9.8);
            float earthGap=(1.-smoothstep(.28,.49,cover))*(1.-smoothstep(.45,.70,lay));
            leaf=lerp(leaf,float3(.070,.049,.029)*(.67+.64*fiber.r),.86*earthGap);
            float tips=smoothstep(.47,.80,lay)*(.53+.47*cover);
            leaf*=.64+.53*smoothstep(.21,.48,lay)+.26*(cover-.5);
            leaf=lerp(leaf,float3(.152,.135,.067)*(.78+.50*fiber.r),.78*tips);
            pigment=lerp(pigment,leaf,fiberWeight);
            float fiberFilter=1.-smoothstep(.02,.10,foot/max(.22,up));
            fiberHeight=(.0032*(fiber.b-.48)+.009*(lay-.41))*fiberFilter;
        }
        float heathShale=0., heathShaleRelief=0.;
        // Grassy mountain flanks expose the tips of a dipping bed. Break the
        // bed into rafts at several scales; intervening soil carries the heath.
        float host=smoothstep(.12,.68,field.g)*(1.-smoothstep(.12,.62,field.b))
                  *(1.-smoothstep(.77,.965,up))*(1.-bankCover);
        [branch] if(host>.005) {
            // An invertible ground chart avoids stretching into long streaks
            // where the slope falls in the same direction as the bedding.
            float2 section=float2(.91*along+.41*across,-.41*along+.91*across);
            float2 warped=section+float2(1.9*(flow-.5),2.7*(worn-.5));
            float lens=.52*rock.noise(warped*float2(.076,.23)+9.7)
                      +.29*rock.noise(warped*float2(.18,.42)-3.1)
                      +.19*rock.noise(warped*.76+16.2);
            // Wind heath follows intermittent bedding breaks. The same world
            // chart is sampled at each candidate root in the mountain bake.
            float run=dot(p.xy,float2(.87,.49)),crossBed=dot(p.xy,float2(-.49,.87));
            float fold=crossBed+1.24*sin(run*.18+crossBed*.083)+.43*sin(run*.53-crossBed*.16);
            float fissureDist=abs(frac(fold/12.7+.5)-.5)*12.7;
            float reach=.5+.31*sin(run*.32+crossBed*.22)+.19*sin(run*.65-crossBed*.17);
            float gritBreak=rock.noise(section*2.6);
            float colonized=.50*rock.noise(section*.82+11.3)+.32*gritBreak
                           +.18*rock.noise(section*5.2-3.);
            float tongueWidth=.34*smoothstep(.43,.78,reach)*(.32+.94*colonized);
            float heathSeam=(1.-smoothstep(tongueWidth,tongueWidth+.19,fissureDist))
                           *smoothstep(.43,.62,reach)*smoothstep(.31,.67,colonized);
            float bedding=(crossBed+.46*sin(run*.18+crossBed*.083))*.86
                         +.78*rock.noise(section*.49)+.22*(gritBreak-.5);
            float phaseInBed=frac(bedding);
            float distanceToBed=min(phaseInBed,1.-phaseInBed);
            float blockRun=rock.noise(float2(run*.41+.17*bedding,bedding*1.36)+7.2);
            float opened=smoothstep(.40,.68,blockRun);
            float bedFoot=foot/max(.18,abs(n.z));
            float bedFilter=1.-smoothstep(.04,.22,bedFoot);
            float blur=clamp(bedFoot*.75,.02,.38);
            float joint=(1.-smoothstep(.025,.08+blur,distanceToBed))*opened*bedFilter;
            float lip=smoothstep(.02,.06+blur,phaseInBed)*(1.-smoothstep(.06,.20+blur,phaseInBed))*opened*bedFilter;
            float crossFracture=abs(frac(run*.24+.23*bedding+.60*rock.noise(section*.53))-.5);
            joint=max(joint,.73*(1.-smoothstep(.008,.028+blur*.5,crossFracture))
                      *smoothstep(.50,.76,weather)*smoothstep(.30,.73,phaseInBed)*bedFilter);
            float top=1.-joint;
            float tone=lerp(blockRun,rock.noise(float2(run*.34+1.7,floor(bedding)*2.13)),.74*opened);
            float body=lerp(.42,.94,tone)*(.83+.27*weather+.22*grain);
            float3 stone=lerp(float3(.056,.053,.047),float3(.184,.171,.148),body);
            float2 flakeUV=section*float2(.52,.88)+.16*float2(flow,worn);
            float3 splitFace=Texture2DSampleGrad(RidgeBreccia,RidgeBrecciaSampler,flakeUV,
                                                  ddx(flakeUV),ddy(flakeUV)).rgb;
            float chips=dot(splitFace,float3(.30,.59,.11));
            float split=rock.noise(float2(run*1.7,fold*6.4)+tone);
            float edgeWeather=smoothstep(.46,.71,weather+.28*(tone-.5));
            float3 scales=rock.flakes(float2(run*.97+.12*fold,fold*2.45)+19.);
            stone*=(.64+.36*top+.16*lip)*clamp(.49+1.65*chips+.46*lerp(.5,split,bedFilter),.52,1.36)
                  *(.87+.26*tone+.42*scales.x*edgeWeather*bedFilter);
            float fleck=.50*rock.noise(section*.68+31.)+.31*rock.noise(section*2.8)
                       +.19*rock.noise(section*8.1-7.);
            float crust=smoothstep(.54,.68,fleck+.18*(worn-.5)+.29*(chips-.18))*top;
            stone=lerp(stone,float3(.161,.118,.041)*(.53+.57*fleck+chips),crust*.70);
            heathShale=host*smoothstep(.49,.58,lens+.065*(tone-.5)+.085*(chips-.18));
            float rooted=heathShale*heathSeam;
            heathShale*=1.-heathSeam;
            pigment=lerp(pigment,stone,heathShale);
            float3 seamTurf=lerp(float3(.022,.024,.012),float3(.085,.083,.041),
                                 saturate(.68*gritBreak+1.35*(chips-.12)));
            pigment=lerp(pigment,seamTurf,rooted*(.63+.32*gritBreak));
            heathShaleRelief=(.028*top+.014*lip+.009*tone+.004*weather)*bedFilter;
        }
        // Frost fills sheltered bowls and survives in runnels down the steep faces.
        float groove=smoothstep(.35,.72,rock.noise(float2(along*.073+across*.031+p.z*.013,p.z*.018)+macro));
        float ice=smoothstep(.13,.76,field.b+(groove-.5)*.31+(worn-.5)*.13-.12*steep);
        float3 frost=lerp(float3(.205,.241,.268),float3(.57,.59,.59),.49+.28*flow+.17*worn-.24*steep);
        frost*=.93+.12*groove+.09*(coarseGrit-.5)*(1.-smoothstep(.06,.34,foot));
        pigment=lerp(pigment,frost,ice);
        // Different cells and bedding courses can have different pigments. Keep the height
        // signal continuous across their borders before taking screen-space derivatives.
        float bedWave=sin(level*6.2831853-.90);
        float macroGrainWeight=smoothstep(.03,.14,foot);
        float faceHeight=.12*bedWave*(.45+.55*flow)+.17*(grain-.22)*macroGrainWeight+.025*(wallMicro-.22)*wallClose+.12*(facet-.5);
        float slabHeight=-.045*exposurePatch*(1.-smoothstep(.012,.14,block.x));
        float gritHeight=.062*(coarseGrit-.5)+.012*fine+.065*depositValue;
        float relief=lerp(gritHeight,faceHeight+slabHeight,steep);
        relief=relief*(.18+.82*rockCover)*(1.-.83*ice)+(.029*gravelValue+.034*depositValue)*(1.-ice)*(1.-steep)
                     +.10*drainage*steep*(1.-rockCover)*(1.-ice);
        relief=lerp(relief,shaleHeight+.18*relief,shaleNear*(1.-ice));
        relief=lerp(relief,.23*relief+bankRelief,bankCover*(1.-ice));
        relief=lerp(relief,fiberHeight,fiberWeight*(1.-ice));
        relief=lerp(relief,heathShaleRelief,heathShale*(1.-ice));
        float3 rx=cross(dy,n),ry=cross(n,dx); float det=dot(dx,rx);
        float3 slope=(rx*ddx(relief)+ry*ddy(relief))/(abs(det)>1e-12?det:(det<0.?-1e-12:1e-12));
        float3 wn=normalize(n-slope*min(1.,.72/max(.001,length(slope))));
        float3 tn=normalize(float3(dot(wn,Parameters.TangentToWorld[0]),dot(wn,Parameters.TangentToWorld[1]),dot(wn,n)));
        MkOutNormal=normalize(lerp(IncomingNormal,tn,weight));
        MkOutNormalCoverage=lerp(IncomingNormalCoverage,1.,weight);
        MkOutCoverage=lerp(IncomingCoverage,1.,weight);
        MkOutRoughness=lerp(IncomingRoughness,lerp(.91-.13*exposure-.18*ice,.84-.48*bankWet,bankCover*(1.-ice)),weight);
        MkOutReflectance=.16*weight;
        return lerp(IncomingColor,pigment,weight);
    }
}
