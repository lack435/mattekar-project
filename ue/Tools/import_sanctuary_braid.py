"""Transfer Lighthouse cord relief and tool marks onto the trial mesh."""

import unreal as u
import authored_roof_weather as weather
import import_sanctuary_fort as fort
from import_sanctuary_group4 import MASONS, quarry, required

BRAID = """
// Coarse crystal pits and chipped margins are independent of dirt.
    float3 wp=Point*.21+Fine*.9+Coarse.brg*1.39;
    float3 cell=floor(wp);
    float3 m=frac(wp)-.5+.48*(frac(cell*.701+cell.yzx*.417)-.5);
    float coarse=frac(dot(frac(cell*.1031),frac(cell.yzx*.2377+12.73))*78.77);
    float weather=(1.-smoothstep(.12,.48,length(m)))*(coarse-.54);
    float speck=dot(Mineral,float3(.27,.62,.11));
    float ridge=smoothstep(.41,.98,Grade.r);
    float minute=smoothstep(.19,.75, Fine.b-.18*abs(.5-Coarse.r));
    float pit=smoothstep(.04,.23,.54-Fine.b+(.61-Coarse.b)*.48);
    float dry=smoothstep(.52,.725, Streak.b+.28*(Coarse.b-.57));
    float3 rockBase=lerp(float3(.065,.048,.033),float3(.110,.086,.060),ridge);
    float3 granite=rockBase*Grade.r*(1.-.32*dry)*(1.-.42*pit);
    float fleck=clamp(1.+3.1*(speck-.14)+3.8*(Fine.b-.58)+1.45*(Coarse.b-.57),.41,1.86);
    float run=1.-.19*smoothstep(.65,.9,Streak.r+Streak.g*.44);
    granite*=clamp(.93+weather*1.05+(Fine.r-.5)*2.2+(Streak.g-.5)*1.35,.44,1.6);
    if(Grade.g<.16){
        float phase=UV.x*.314+5.4*UV.y+.29*sin(.081*UV.x);
        float border=smoothstep(.06,.32,min(UV.y,1.-UV.y));
        granite=float3(.161,.085,.036)*(.46+border*(.53-.34*smoothstep(.1,.85,cos(phase))));
    }
    if(Grade.g>.75){
        float t=UV.y, u=UV.x;
        float across=min(u,1.-u)*(1.-t)*282.8427;
        float d=(across-13.)/9.;
        float twist=cos(t*169.7+2.8*d+1.23*weather+.31*sin(t*66.));
        float rope=smoothstep(-.12,.20,1.-abs(d))*(.91-.5*smoothstep(.35,1.,twist));
        float beds=min(min(abs(t-.21+.06*u),abs(t-.50-.038*u)),abs(t-.79+.028*u));
        float patina=smoothstep(21.,30.,across+3.*weather);
        granite*=lerp(.32+rope*1.22,.73,patina);
        granite*=.46+.54*smoothstep(.00065,.0034,beds+weather*.0015);
    }
    if(Grade.g>.25 && Grade.g<.72){
        // Rain travels down the face from the two tracks of crossings.
        float3 warm=float3(.161,.085,.036);
        float h=Point.z>3800. ? Point.z-6000. : Point.z-3600.;
        float along=h/68.+(Point.z>3800. ? 3.84 : 2.68)+.052*sin(h*.031);
        float x=(abs(Point.x)-abs(Point.y))*.707107+.32*weather;
        float lane=abs(abs(x)-31.+3.*sin(.015*h)+1.6*(Fine.r-.5));
        float wash=smoothstep(.18,.82,.5+.5*cos(along*3.+sign(x)*1.57+1.3));
        float drip=(1.-smoothstep(2.,18.,lane))*wash*smoothstep(.23,.65,Streak.g);
        drip*=1.-smoothstep(32.,184.,-h);
        // Only the deepest third of the baked contact darkens the cut.
        // The actual profile casts the wider shadow.
        float sheltered=1.-smoothstep(.075,.29,Grade.r);
        float cavity=.765+.155*ridge-.34*sheltered;
        granite=warm*cavity;

        granite*=(1.-.53*drip-.15*dry*sheltered)*(1.-(.46-.31*ridge)*pit)*(1.+(.47-.31*ridge)*weather);
        granite*=1.+.042*ridge*minute-.085*sheltered*pit;
        fleck=lerp(1.,fleck,lerp(.91,.34,ridge));
    }
    return Cut.z*granite*fleck*run*lerp(.88,1.09,minute);
"""

PAVING = """
float lum = clamp(1.+.91*(Fine.b-.57)+.49*(Coarse.b-.57)+.32*(Streak.b-.57),.68,1.25);
lum *= clamp(1.+3.05*(dot(Mineral,float3(.28,.59,.13))-.135),.69,1.36);
float3 stone = float3(.1447,.1246,.092)*lum * Grade.r/.82;
if(Grade.b>.28){
    float tint=Grade.g*2.-1.;
    stone*=float3(1.+.096*tint,1.-.018*abs(tint),1.-.096*tint);
    {
        float wear=smoothstep(.53,.745,Coarse.b+.21*(Fine.b-.57));
        float cut=1.-smoothstep(.3,.54,Grade.r);
        stone*=1.+cut*(1.33*wear-.14);
    }
}
else stone*=lerp(float3(.948,.975,1.07),float3(1.06,1.,.94),smoothstep(.55,.94,Grade.r));
return stone;
"""


def finish(name, atlas=None):
    mat, node, connect, tex, custom, _ = fort.make_mat_builder(name)
    vc = node("VertexColor")
    vn = node("VertexNormalWS")
    local = node("TransformPosition")
    local.set_editor_property(
        "transform_source_type",
        u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local.set_editor_property(
        "transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL
    )
    connect(node("WorldPosition"), "", local, "")
    point = (local, "")
    uv = node("TextureCoordinate")
    grade = (vc, "")
    normal = (vn, "")
    if atlas:
        profile = tex(atlas, "LINEAR_COLOR")
        connect(uv, "", profile, "UVs")
        # Only the main band and return have a chart in the relief map.
        baked = custom("return normalize(2.*R-1.);", dict(R=(profile, "RGB")))
        world = node("Transform")
        world.set_editor_property(
            "transform_source_type",
            u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL,
        )
        world.set_editor_property(
            "transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD
        )
        connect(baked, "", world, "")
        normal = (
            custom(
                "return G>.25 && G<.72 ? normalize(R) : V;",
                dict(G=(vc, "G"), R=(world, ""), V=normal),
            ),
            "",
        )
        grade = (
            custom(
                "return float3(C.g>.25 && C.g<.72 ? A : C.r,C.gb);",
                dict(C=grade, A=(profile, "A")),
            ),
            "",
        )
        # Interpolate chart projections only above cosine 0.625, so the grain
        # stretches at most 1.6x. A fourth chart covers the cube diagonals.
        face = custom("return normalize(cross(ddx(P),ddy(P)));", dict(P=point))
        weights = custom(
            """
float3 w=smoothstep(.625,.76,abs(N));
float d=1.-max(w.x,max(w.y,w.z));
return float4(w,d)/(w.x+w.y+w.z+d);
""",
            dict(N=(face, "")),
            u.CustomMaterialOutputType.CMOT_FLOAT4,
        )

    def sample(scale, texture="T_FDetail", kind="LINEAR_COLOR"):
        def layer(code, inputs):
            coord = custom(code, inputs, u.CustomMaterialOutputType.CMOT_FLOAT2)
            t = tex(required(MASONS + texture), kind)
            t.set_editor_property(
                "sampler_source", u.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS
            )
            connect(coord, "", t, "UVs")
            return t, "RGB"

        if not atlas:
            return layer(
                "float3 n=abs(normalize(cross(ddx(P),ddy(P))));float2 p=n.z>.65?P.xy:float2(abs(P.x)-abs(P.y),-P.z);"
                + scale,
                dict(P=point),
            )
        planes = [
            "float2 p=float2(P.y,-P.z);",
            "float2 p=float2(P.x,-P.z);",
            "float2 p=P.xy;",
            "float3 d=P*sign(N);float2 p=float2(dot(d,float3(.707107,-.707107,0)),dot(d,float3(.408248,.408248,-.816497)));",
        ]
        taps = {
            key: layer(code + scale, dict(P=point, N=(face, "")))
            for key, code in zip("ABCD", planes)
        }
        return custom(
            "return A*W.x+B*W.y+C*W.z+D*W.w;", dict(W=(weights, ""), **taps)
        ), ""

    fine = sample(
        "return float2(.84*p.x+.54*p.y,-.54*p.x+.84*p.y)/114.;"
        if atlas
        else "return p*(6.75/360.);"
    )
    coarse = sample("return p/105.;" if atlas else "return p/215.;")
    streak = sample(
        "return p/float2(65.,580.);" if atlas else "return p/float2(74.,360.);"
    )
    frequency = "return p/92.;" if atlas else "return p*.0091;"
    seed = sample(frequency, "Site/Shared/T_SanctuaryCarvedRock", "COLOR")
    grain = sample(frequency, "Site/Shared/T_SanctuaryCarvedRockFineN", "NORMAL")
    cut = None
    if atlas:
        # Tool planes are local to the high stone. They fade before the braid
        # projects to a few pixels. Use the grain sample to fracture the edge
        # of each stroke, without extending it along the strand.
        cut = custom(
            """
float nearWeight=1.-smoothstep(270.,1120.,Range);
if (nearWeight<.001 || Grade.g<.25 || Grade.g>.72) return float3(0.,0.,1.);
float3 q=Point*.245;
float2 plane=float2((abs(q.x)-abs(q.y))*.7071,q.z+.37*(abs(q.x)+abs(q.y)));
float2 pos=mul(float2x2(.82,-.57,.57,.82),plane)+float2(.12,.18)*sin(plane.yx*1.5);
pos+=.053*(Coarse.rg-.5)+.058*(Fine.rg-.5);
float2 origin=floor(pos);
float best=5., nextBest=5.;
float3 selected=float3(.5,.5,.5);
float2 centre=0.;
[unroll] for(int y=-1;y<=1;y++){
    [unroll] for(int x=-1;x<=1;x++){
        float2 id=origin+float2(x,y);
        float3 seed=frac(id.xyx*float3(.1031,.11369,.13787));
        seed+=dot(seed,seed.yzx+19.19);
        float3 h=frac((seed.xxy+seed.yxx)*seed.zyx);
        float2 offset=id+.16+.68*h.xy-pos;
        float e=dot(offset,offset);
        if(e<best){nextBest=best;best=e;selected=h;centre=offset;}
        else nextBest=min(nextBest,e);
    }
}
float ridge=smoothstep(.53,.94,Grade.r);
float worn=smoothstep(.38,.88,Coarse.b+.13*Fine.g);
float peck=smoothstep(.055,.197,(.57-Fine.b)*1.8+(.5-Fine.g)*.51);
// Feather each tool plane back to stone before the next stroke.
float edge=smoothstep(0.,.23,nextBest-best);
float2 tool=(selected.xy-.5)*(.173-.101*worn)*edge;
tool+=(Fine.rg-.5)*peck*.54*(1.-ridge);
float margin=smoothstep(.27,.42,Grade.r)*(1.-smoothstep(.78,.93,Grade.r));
float bevel=max(abs(dot(centre,float2(.88,.47))),abs(dot(centre,float2(-.23,1.2))));
float bite=step(.953,selected.z)*margin*edge*(1.-smoothstep(.166,.202,bevel));
float2 planeCut=float2(.54,.36)*sign(centre)*float2(1.,.57);
tool+=bite*planeCut;
float stain=-.094*peck*(1.-ridge)+.071*bite;
return float3(nearWeight*tool,1.+nearWeight*stain);
""",
            dict(
                Point=point,
                Grade=grade,
                Range=(node("PixelDepth"), ""),
                Fine=fine,
                Coarse=coarse,
            ),
        )
    inputs = dict(Mineral=seed, Grade=grade, Fine=fine, Coarse=coarse, Streak=streak)
    if atlas:
        color = custom(BRAID, dict(Point=point, UV=(uv, ""), Cut=(cut, ""), **inputs))
    else:
        color = custom(PAVING, inputs)
    relief = custom(
        """
float3 n=normalize(V);
float3 t=abs(n.z)>.8 ? float3(1.,0.,0.) : normalize(cross(float3(0,0,1),n));
float3 b=cross(n,t);
"""
        + (
            """
float p=smoothstep(.045,.21,.54-Fine.b+(.61-Coarse.b)*.48);
float wear=smoothstep(.32,.97,Grade.r);
float2 d=Grain.xy*.85+(Fine.rg-.5)*(2.25+1.31*p)+(Coarse.rg-.5)*.42;
d=d*(1.-.27*wear)+Cut.xy;
if (Grade.g<.16) d.y+=.18*sin(UV.x*.314+5.4*UV.y);
// Keep the stone grain in the mesh frame. Rotating it with each
// baked groove made the two sides of a cut look like fibres.
float nearWeight=1.-smoothstep(270.,1120.,Range);
if (nearWeight>0. && Grade.g>.25 && Grade.g<.72) {
    float3 base=normalize(Surface);
    float3 axis=abs(base.z)>.9 ? float3(0.,1.,0.) : float3(0.,0.,1.);
    float3 side=normalize(cross(axis,base));
    float3 up=cross(base,side);
    float flank=smoothstep(.65,.97,dot(base,n));
    float crest=smoothstep(.32,.87,Grade.r);
    float2 tooth=Grain.xy*.31+(Fine.rg-.5)*(.85+.4*p);
    float2 mark=Cut.xy*lerp(.28,.79,flank)+tooth*(.36+.64*flank)*(1.-.35*crest);
    float3 detail=side*mark.x+up*mark.y;
    float3 dressed=normalize(n+(n-base)*(.19*flank)+detail-n*dot(detail,n));
    return normalize(lerp(normalize(n+t*d.x+b*d.y),dressed,nearWeight));
}
"""
            if atlas
            else """
float2 d=Grain.xy*.24+(Fine.rg-.5)*1.33+(Coarse.rg-.5)*.46;
"""
        )
        + "return normalize(n+t*d.x+b*d.y);",
        dict(
            Grain=grain,
            Fine=fine,
            Coarse=coarse,
            V=normal,
            Grade=grade,
            UV=(uv, ""),
            **(
                dict(Cut=(cut, ""), Surface=(vn, ""), Range=(node("PixelDepth"), ""))
                if atlas
                else {}
            ),
        ),
    )
    rough = custom(
        "return .95;" if atlas else "return .89;",
        {},
        u.CustomMaterialOutputType.CMOT_FLOAT1,
    )
    for obj, slot in [(color, "BASE_COLOR"), (relief, "NORMAL"), (rough, "ROUGHNESS")]:
        assert fort.mel.connect_material_property(
            obj, "", getattr(u.MaterialProperty, "MP_" + slot)
        )
    weather.compose_exterior(mat, dict(response=weather.STONE, allow_snow=True))
    fort.mel.recompile_material(mat)
    saved = fort.lib.promote_holtburg_material(mat, quarry.SHARED + name)
    if not saved or fort.lib.verify_material_shader_maps(saved):
        raise ValueError(f"{name} failed to compile")
    fort.assets.save_loaded_asset(saved)
    return saved


def import_profile(source):
    previous = quarry.ap.ROOT
    try:
        quarry.ap.ROOT = quarry.SHARED
        atlas = quarry.ap.import_texture(
            source / "T_LightBraid.png",
            "T_LightBraid",
            True,
            # Preserve the three normal axes independently of contact.
            u.TextureCompressionSettings.TC_BC7,
            max_size=4096,
        )
        return atlas
    finally:
        quarry.ap.ROOT = previous


def materials(source):
    atlas = import_profile(source)
    return {
        "M_LampFlags": finish("M_LampFlags"),
        "M_LightBraid": finish("M_LightBraid", atlas),
    }
