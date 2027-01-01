"""Build the shared living mat and strand finish for the Sanctuary trial roofs."""

import unreal as u

import authored_roof_weather as weather
import import_sanctuary_fort as fort


def roof_material(*, save=False, bank=None):
    root = fort.ROOT
    name = "M_TowerGrowth" if bank else "M_LivingSward"
    mat, node, connect, tex, custom, _ = fort.make_mat_builder(name)
    lp, _, _ = fort.make_local_pos(node, connect, custom)
    vc = node("VertexColor")
    vn = node("VertexNormalWS")
    mat.set_editor_property("two_sided", True)

    coords = node("TextureCoordinate")

    def sample(t, kind, uv="", chan="RGB"):
        if uv:
            uv = custom(
                """float2 p=SurfaceUV*100.;
            """
                + uv,
                dict(SurfaceUV=(coords, "")),
                u.CustomMaterialOutputType.CMOT_FLOAT2,
            )
        else:
            uv = node("TextureCoordinate")
        asset = u.load_asset(t if t.startswith("/Game/") else root + t)
        assert asset, t
        tap = tex(asset, kind)
        tap.set_editor_property(
            "sampler_source", u.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS
        )
        connect(uv, "", tap, "UVs")
        return (tap, chan)

    mm = "Site/Shared/T_SanctuaryMoss"
    a = "return float2(.91*p.x+.41*p.y,.91*p.y-.41*p.x)/35.;"
    k = "return float2(.32*p.x-.95*p.y,.32*p.y+.95*p.x)/52.;"
    fine = sample("T_FDetail", "LINEAR_COLOR", "return p/22.;")
    plant = (
        "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Guardian/T_GuardianMoss"
    )
    mix = "p+=float2(2.88*sin(.075*p.y+.043*p.x),3.3*cos(.089*p.x-.013*p.y)); return float2(.86*p.x-.51*p.y,.86*p.y+.51*p.x)/float2(44.,39.);"
    leaves = sample(plant, "COLOR", mix)
    wild = "return float2(.342*p.x+.94*p.y,.94*p.x-.342*p.y)/55.;"
    other = sample(plant, "COLOR", wild)
    inputs = dict(
        Leaf=other,
        OtherTips=(other[0], "A"),
        Growth=leaves,
        Tips=(leaves[0], "A"),
        P=lp,
        Grade=(vc, ""),
        Flag=(vc, "A"),
        Tuft=sample(mm, "COLOR", a),
        Bed=sample(mm, "COLOR", k),
        Soil=sample("Site/Shared/T_SanctuaryCarvedRock", "COLOR", "return p/60.;"),
        Fine=fine,
        Floor=sample("Site/Fort/T_FortFloor", "COLOR", "return p/260.;"),
    )
    common = """
    float3 green=lerp(float3(.028,.072,.012),float3(.156,.225,.056),Grade.g);
    float3 dry=float3(.191,.132,.043);
    float pit=clamp(3.8*(Fine.b-.57),-.26,.29);
    float3 frond=lerp(green*1.27,dry,step(.904,Grade.b));
    """
    tips = """
    if(Flag>.76)return frond*Grade.r*(1.+.46*pit);
    """
    leaves_color = """
    float mixLeaf=smoothstep(.12,.35,Bed.r+Tuft.g+.21*pit);
    float3 top=lerp(Growth,Leaf,mixLeaf);
    float tips=lerp(Tips,OtherTips,mixLeaf);
    float3 sod=lerp(top,dot(top,float3(.27,.59,.14)).xxx,.19);
    sod*=float3(.67,.91,.57)*clamp(.96+1.52*(tips-.47)+pit,.38,1.68);
    float3 grass=sod*.60+float3(.032,.067,.011)*saturate(Tuft.g*6.7+.22);
    float3 earth=(Soil*float3(.91,.68,.45)+float3(.016,.009,.002))*clamp(.97+(Fine.r-.5)*1.3,.64,1.44);
    """
    bed = """
    if(Flag<.06){
        float damp=smoothstep(.3,.79,Grade.g+(Tips-.55)*1.08+pit);
        float joint=saturate(.68-Floor.g*4.2);
        return lerp(Floor*.85,lerp(earth,grass,.72),saturate(damp+joint*max(.12,Tips+.22)));
    }
    if(Flag>.27){
        float lichen=smoothstep(.35,.55,Grade.g+.73*(Tips-.5)+pit*.63);
        return lerp(earth*1.23,grass,lichen)*Grade.r;
    }
    float cover=smoothstep(.23,.57,Grade.b+.76*(Tips-.45)+pit*.79);
    return Grade.r*lerp(earth,grass*lerp(.86,1.2,Grade.g),cover);
    """
    if bank:
        tips, bed = bank(mat, custom, inputs)
    color = custom(common + tips + leaves_color + bed, inputs)
    normal = custom(
        """
    float3 n=normalize(V);
    float3 t=abs(n.z)>.8 ? float3(1.,0.,0.) : normalize(cross(float3(0,0,1),n));
    float2 d=Flag<.06 ? Tile.xy : lerp(Growth.xy,Other.xy,smoothstep(.12,.35,Mask.r+Mask.g))*.74+Na.xy*.23+(Fine.rg-.5)*1.43;
    if(Flag>.76) d=float2(0.,0.);
    return normalize(n+t*d.x+cross(n,t)*d.y);
    """,
        dict(
            Other=sample(plant + "Normal", "NORMAL", wild),
            Mask=sample(mm, "COLOR", k),
            V=(vn, ""),
            Flag=(vc, "A"),
            Na=sample(mm + "N", "NORMAL", a),
            Growth=sample(plant + "Normal", "NORMAL", mix),
            Tile=sample("Site/Fort/T_FortFloorN", "NORMAL", "return p/260.;"),
            Fine=fine,
        ),
    )
    rough = custom("return .918;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
    # Mask high tufts at the scale of the whole cluster. The hanging
    # roots remain green even when the shoulder above them retains snow.
    exposed = custom(
        """
        float bank=smoothstep(.545,.606,Patch.b+(Fibre.g-.12)*.32+(Vigour.g-.5)*.073);
        float edge=smoothstep(.125,.23,Part);
        float tip=smoothstep(.45,.82,Vigour.r);
        float clear=Part>.76 ? max(tip,bank) : max(bank,edge);
        // Snow packs between the stems sooner than on stone. The weather
        // graph multiplies by (1 - override), then caps final cover at one.
        return 1.-4.9*(1.-clear);
        """,
        dict(
            Patch=sample("T_FDetail", "LINEAR_COLOR", "return p/210.;"),
            Fibre=sample(mm, "COLOR", k),
            Vigour=(vc, ""),
            Part=(vc, "A"),
        ),
        u.CustomMaterialOutputType.CMOT_FLOAT1,
    )
    mel = u.MaterialEditingLibrary
    for source, channel in (
        (color, "BASE_COLOR"),
        (normal, "NORMAL"),
        (rough, "ROUGHNESS"),
    ):
        assert mel.connect_material_property(
            source, "", getattr(u.MaterialProperty, "MP_" + channel)
        )
    if bank:
        response = dict(
            weather.STONE,
            SurfaceWetRoughnessTarget=0.66,
            SurfaceWetSpecularTarget=0.27,
            SurfaceWetDarkeningTarget=0.79,
        )
        # Bank, loose ground and the tufts between them share snow catch.
        # Indoor return, flagging and the chamber floor receive no outside
        # packing gain. Slope and shelter are still evaluated by weather.
        caught = custom(
            """
            if (Part < .06 || (Part > .16 && Part < .28)) return 1.;
            float tip = smoothstep(.47,.87,Vigour.r);
            float drift = Patch.b + .28*(Fibre.g-.12) + .07*(Vigour.g-.49);
            float bare = smoothstep(.534,.587,drift + .039*tip);
            float steep = 1.-smoothstep(.32,.76,Face.z);
            float tuft = Part>.76 ? tip : .0;
            return 1.-4.0*(1.-max(tuft,bare))*(1.-.92*steep);
            """,
            dict(
                Patch=sample("T_FDetail", "LINEAR_COLOR", "return p/176.;"),
                Fibre=sample(mm, "COLOR", k),
                Vigour=(vc, ""),
                Part=(vc, "A"),
                Face=(vn, ""),
            ),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        # The bank descends below the native weather proxy by roughly half
        # a metre. Limit the allowance to this material, keeping roof cover.
        weather.compose_exterior(
            mat,
            dict(
                response=response,
                allow_snow=True,
                snow_override_weight=caught,
                coverage_height_bias_m=0.8,
            ),
        )
    else:
        weather.compose_exterior(
            mat,
            dict(response=weather.STONE, allow_snow=True, snow_override_weight=exposed),
        )
    mel.recompile_material(mat)
    if not save:
        return mat
    saved = fort.lib.promote_holtburg_material(
        mat, (fort.ROOT + "Site/Shared/" if bank else fort.HILL) + name
    )
    if not saved or fort.lib.verify_material_shader_maps(saved):
        raise ValueError("Roof weather material failed to compile")
    fort.assets.save_loaded_asset(saved)
    return saved
