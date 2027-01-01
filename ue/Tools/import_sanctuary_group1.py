"""Import the first Sanctuary group from the paired art-lab build into the editor."""

import json
import sys
import unreal as u
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402 - loaded from the checkout above
import authored_roof_weather as weather  # noqa: E402

root = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
site = root + "Site/Holtburg/"
d = base / "out/sanctuary/replay/village"


def finish(ts, name, tiling):
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(name):
        return mel.create_material_expression(
            mat, getattr(u, "MaterialExpression" + name)
        )

    def connect(src, out, dest, arg):
        assert mel.connect_material_expressions(src, out, dest, arg), arg

    def tex(name, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", ts[name])
        t.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return t

    coord = node("TextureCoordinate")
    for k in ("u_tiling", "v_tiling"):
        coord.set_editor_property(k, tiling)

    vertex = node("VertexColor")

    def custom(code, inputs):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
        c.set_editor_property("code", code)
        for k, (n, s) in inputs.items():
            connect(n, s, c, k)
        return c

    if name in ("M_ShelteredMineralSeal", "M_FortCrownSeal"):
        albedo = tex("MineralSeal", "COLOR")
        normal = tex("MineralSealN", "NORMAL")
        uv = node("TextureCoordinate")
        blockid = node("VertexColor")

        def local_grain(scale):
            result = custom(
                """
                float k=round(Face.r*255.);
                float sn,cs;
                sincos(2.39996*k,sn,cs);
                float2 p=(Primary-.5)*float2(660.,851.)/61.;
                return float2(cs*p.x-sn*p.y,sn*p.x+cs*p.y)*"""
                + str(scale)
                + """+frac(k*float2(.447,.317));
                """,
                dict(Face=(blockid, ""), Primary=(uv, "")),
            )
            result.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
            )
            return result

        fine_uv = local_grain(3.47)
        near_uv = local_grain(1.0)
        fine = tex("FDetail", "LINEAR_COLOR")
        tooth = tex("FDetail", "LINEAR_COLOR")
        connect(fine_uv, "", fine, "UVs")
        connect(near_uv, "", tooth, "UVs")
        projected = custom(
            """
            float3 wall = abs(Parameters.TangentToWorld[2]);
            return (wall.x>wall.y ? WP.yz : WP.xz)/61.0;
            """,
            dict(WP=(node("WorldPosition"), "")),
        )
        projected.set_editor_property(
            "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
        )
        side = tex("FDetail", "LINEAR_COLOR")
        connect(projected, "", side, "UVs")
        shared = dict(
            Grain=(fine, "RGB"), Rock=(tooth, "RGB"), PosUV=(uv, ""), Side=(side, "RGB")
        )
        normal = custom(
            """
            float seal=1-smoothstep(.37,.38,length(PosUV-.5));
            float shelf=smoothstep(.38,.80,abs(Parameters.TangentToWorld[2].z));
            float2 tooth=(Rock.rg-.5)*3.7+(Grain.rg-.5)*1.16;
            return normalize(lerp(float3((Side.rg-.5)*3.2,1.),N+float3(seal*tooth,0),shelf));
            """,
            dict(N=(normal, "RGB"), **shared),
        )
        albedo = custom(
            """
            float seal=1-smoothstep(.37,.38,length(PosUV-.5));
            float grit=clamp(4.78*(Rock.b-.57)+.87*(Grain.b-.57),-.33,.36);
            float shelf=smoothstep(.38,.80,abs(Parameters.TangentToWorld[2].z));
            float3 worn=float3(.061,.040,.027)*clamp(1+4.4*(Side.b-.57),.54,1.4);
            return lerp(Stone,lerp(worn,Stone*(1+grit),shelf),seal);
            """,
            dict(Stone=(albedo, "RGB"), **shared),
        )
        if name == "M_FortCrownSeal":
            moss = tex("SanctuaryMoss", "COLOR")
            fibres = tex("SanctuaryMossN", "NORMAL")
            height = tex("SanctuaryMossH", "LINEAR_GRAYSCALE")
            moss_uv = node("TextureCoordinate")
            for channel in ("u_tiling", "v_tiling"):
                moss_uv.set_editor_property(channel, 11.66)
            for sample in (moss, fibres, height):
                connect(moss_uv, "", sample, "UVs")
            # Use the cut stone before adding any ground cover. The texture
            # height breaks the edge across chips and deep joints only.
            growth = custom(
                """
                float2 p = PosUV - .5;
                float sector = 1 - smoothstep(.085,.19,length(p-float2(-.22,.20)));
                float cut = 1 - smoothstep(.026,.148,dot(Stone,float3(.3,.6,.1)));
                float bed = sector * cut * (1 - smoothstep(.36,.393,length(p)));
                return smoothstep(.56,.89,bed * (.64 + .83 * HeightMask));
                """,
                dict(Stone=(albedo, ""), PosUV=(uv, ""), HeightMask=(height, "R")),
            )
            growth.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1
            )
            albedo = custom(
                "return lerp(Stone,Plant,Cover);",
                dict(Stone=(albedo, ""), Plant=(moss, "RGB"), Cover=(growth, "")),
            )
            normal = custom(
                "return normalize(lerp(Slab,Fibres,Cover));",
                dict(Slab=(normal, ""), Fibres=(fibres, "RGB"), Cover=(growth, "")),
            )
        spec = custom(
            "return lerp(.09,.5,smoothstep(.32,.8,abs(Parameters.TangentToWorld[2].z)));",
            dict(U=(uv, "")),
        )
        spec.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT1)
        rough = node("Constant")
        rough.set_editor_property("r", 0.86)
        for obj, pout, slot in [
            (normal, "", "NORMAL"),
            (spec, "", "SPECULAR"),
            (albedo, "", "BASE_COLOR"),
            (rough, "", "ROUGHNESS"),
        ]:
            assert mel.connect_material_property(
                obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
            )

    else:
        marks = tex("PierCuts", "LINEAR_COLOR")
        stone = tex("Fsettled", "COLOR")
        normal = tex("FFaceN", "NORMAL")
        detail = tex("FDetail", "LINEAR_COLOR")
        cuts = tex("FDetail", "LINEAR_COLOR")
        coarse = tex("FDetail", "LINEAR_COLOR")
        bed = node("TextureCoordinate")
        for k in ("u_tiling", "v_tiling"):
            bed.set_editor_property(k, 0.146)
        connect(bed, "", coarse, "UVs")
        connect(coord, "", detail, "UVs")

        if name in ("M_CutTies", "M_Cluster", "M_Fracture"):
            ledge = tex("FossilN", "LINEAR_COLOR")
            grain = tex("Fossil", "COLOR")
            second = tex("Fossil", "COLOR")
            bedN = tex("FossilN", "LINEAR_COLOR")
            uv2 = custom(
                "return float2(Uv.x+G,Uv.y);",
                dict(Uv=(node("TextureCoordinate"), ""), G=(vertex, "G")),
            )
            uv2.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
            )
            for node1 in [second, bedN]:
                connect(uv2, "", node1, "UVs")
            mossMap = tex("GuardianMoss", "COLOR")
            mossN = tex("GuardianMossNormal", "NORMAL")
            # The plinth uses continuous rock, the portal posts have dressed bases.
            foundation = "timber" if name == "M_CutTies" else "crag"
            albedo = custom(
                """
                float carving=1-smoothstep(.01,.15,abs(Dressed-.50));
                float rough=smoothstep(.75,.99,Grade.b);
                float3 C=(Stone+0.04*(Stone-float3(.143,.123,.093)))*2*Grade;
                C=max(C,.012)*(1+1.2*(Fine.b-.57));
                float grit=clamp((Cuts.b-.57)*5.6+(Fine.b-.57)*1.8,-.39,.42);
                float moss=smoothstep(.24,.88,Grade.g+grit*.86+dot(Cuts.rg-.5,float2(1.25,-1.1))+clamp((Coarse.b-.57)*5,-.26,.21))*saturate(Grade.g*3.5);
                float3 rock=lerp(float3(.154,.128,.095),float3(.066,.087,.029),moss*.88);
                float breakage=smoothstep(.067,.167,length(Coarse.rg-.50)+.24*(Cuts.r-.5));
                rock*=Grade.r/.60*(1+grit*(.65+.45*Grade.b))*(1+rough*(clamp((Coarse.b-.57)*3,-.12,.11)-.07*breakage));
                float ledgeFactor=1-smoothstep(.01,.13,abs(Dressed-.75));
                float3 crag=lerp(Chisel,Second,Grade.b)*clamp(Grade.r/.72,.66,1.19)*(.49+.56*lerp(Ledge.b,Other.b,Grade.b))*(.94+.12*lerp(Lichen,High,Grade.b));
                float ties=smoothstep(.67,.78,Grade.r);
                float3 dark=Chisel*float3(.545,.43,.33)*clamp(Grade.r/.51,.38,1.05);
                float3 forms=lerp(dark,Chisel*float3(1.04,1.0,.936),ties)*(.5+.52*Ledge.b);
                float clumps=smoothstep(.16,.70,Grade.g+.82*(Lichen-.51)+grit*.86+.72*(Ledge.b-.82)-.047);
                float3 bracken=lerp(float3(.038,.052,.012),float3(.132,.154,.031),saturate(.56+grit+.68*(Lichen-.5)));
                float3 mat=lerp(Chisel*.87,bracken*clamp(.37+.94*Lichen+grit,.22,1.54),saturate(.04+.79*clumps+.30*grit));
                float3 timber=lerp(forms,bracken*clamp(.25+1.13*Lichen+.49*grit,.35,1.35),clumps*.87);
                rock=lerp(rock,Foundation,ledgeFactor);
                rock=lerp(rock,mat,1-smoothstep(.021,.067,abs(Dressed-.89)));
                float gradeTie=smoothstep(.1,.8,Grade.b);
                float3 body=Chisel*float3(.304,.263,.247)*clamp(Grade.r/.46,.43,1.2);
                float3 pale=lerp(Chisel,dot(Chisel,float3(.31,.56,.13)).xxx,.61)*float3(1.06,1.024,1.012)*clamp(Grade.r/.81,.75,1.26);
                float3 courses=lerp(body,pale,gradeTie)*(.63+.38*Ledge.b);
                float growth=smoothstep(.44,.61,Grade.g+grit*.84+(Lichen-.55)*.55+clamp(Chisel.g-Chisel.r,-.19,.14)*2.);
                float3 tuft=lerp(float3(.018,.027,.008),float3(.075,.092,.024),saturate(.38+.8*(Lichen-.50)+1.2*grit+1.05*(Chisel.g-Chisel.r)));
                tuft*=clamp((Chisel.g*5.3+.44)*(.42+Lichen+.27*grit),.31,1.45);
                courses=lerp(courses,tuft,growth*saturate(Grade.g*3.8));
                rock=lerp(rock,courses,1-smoothstep(.02,.05,abs(Dressed-.61)));
                float3 pad=lerp(Growth,dot(Growth,float3(.29,.59,.12)).xxx,.26)*float3(.56,.64,.44)*clamp(.48+.58*(PlantHeight-.46)+.78*Grade.r,.32,1.14);
                pad*=lerp(float3(.93,.81,.65),float3(.78,1.01,.78),saturate(Grade.g*1.35-.22));
                float cover=smoothstep(.199,.273,Dressed+(PlantHeight-.5)*.063+grit*.026);
                float3 edge=lerp(float3(.12,.097,.067)*(1+grit*.69),float3(.054,.053,.029),smoothstep(.187,.224,Dressed));
                rock=lerp(rock,lerp(edge,pad,cover),smoothstep(.15,.18,Dressed)*(1-smoothstep(.303,.33,Dressed)));
                float3 soil=lerp(float3(.028,.019,.012),float3(.051,.048,.026),saturate(Grade.r*.81+PlantHeight*.41+grit));
                rock=lerp(rock,soil,1-smoothstep(.01,.035,abs(Dressed-.36)));
                float3 brokenStone=Chisel*(.49+.56*Ledge.b)*clamp(Grade.r/.72,.50,1.14);
                brokenStone*=1+grit*.75;
                float3 fracture=lerp(brokenStone,tuft*1.26,saturate(growth*.80*Grade.g*1.28));
                rock=lerp(rock,fracture,1-smoothstep(.014,.04,1.9*abs(Dressed-.97)));
                return lerp(C,rock*lerp(1,.23+.80*Cut.b,carving),saturate(Dressed*2.1+1-smoothstep(.13,.16,abs(Dressed-.32))));
                """.replace("Foundation", foundation),
                dict(
                    Growth=(mossMap, "RGB"),
                    PlantHeight=(mossMap, "A"),
                    UV=(node("TextureCoordinate"), ""),
                    High=(bedN, "A"),
                    Second=(second, "RGB"),
                    Other=(bedN, "RGB"),
                    Lichen=(ledge, "A"),
                    Chisel=(grain, "RGB"),
                    Ledge=(ledge, "RGB"),
                    Cut=(marks, "RGB"),
                    Stone=(stone, "RGB"),
                    Grade=(vertex, ""),
                    Dressed=(vertex, "A"),
                    Fine=(detail, "RGB"),
                    Cuts=(cuts, "RGB"),
                    Coarse=(coarse, "RGB"),
                ),
            )
            depth = node("PixelDepth")
            tangent = custom(
                """
                float carving=1-smoothstep(.01,.15,abs(Dressed-.50));
                float3 q=lerp(Nrm*float3(1.88,1.88,1),float3((Cuts.rg-.5)*(2.8+2.4*Grade),1),saturate(Dressed*2.1));
                q.xy+=(Fine.rg-.5)*1.75+Dressed*smoothstep(.75,.99,Grade)*(Coarse.rg-.5)*2.1;
                q.xy=lerp(q.xy,(lerp(Ledge.rg,Other.rg,Grade)-.5)*1.47,1-smoothstep(.01,.13,abs(Dressed-.75)));
                float plaster=max(1-smoothstep(.024,.06,abs(Dressed-.61)),1-smoothstep(.024,.06,abs(Dressed-.28)));
                q.xy=lerp(q.xy,(Ledge.rg-.5)*1.98+(Fine.rg-.5)*1.7,plaster);
                q.xy=lerp(q.xy,MossNormal.xy*.76,smoothstep(.19,.262,Dressed)*(1-smoothstep(.303,.33,Dressed)));
                q.xy=lerp(q.xy,(Ledge.rg-.5)*1.61,1-smoothstep(.009,.016,abs(Dressed-.97)));
                q.xy+=(Cut.rg-.5)*1.78*carving;
                return normalize(q+float3(0,0,1.6*smoothstep(900,3000,D)));
                """,
                dict(
                    MossNormal=(mossN, "RGB"),
                    Other=(bedN, "RGB"),
                    Ledge=(ledge, "RGB"),
                    Cut=(marks, "RGB"),
                    Nrm=(normal, "RGB"),
                    Grade=(vertex, "B"),
                    Dressed=(vertex, "A"),
                    Cuts=(cuts, "RGB"),
                    Coarse=(coarse, "RGB"),
                    Fine=(detail, "RGB"),
                    D=(depth, ""),
                ),
            )

        else:
            albedo = custom(
                """
                float carving=1-smoothstep(.01,.15,abs(Dressed-.50));
                float rough=smoothstep(.75,.99,Grade.b);
                float3 C=(Stone+0.04*(Stone-float3(.143,.123,.093)))*2*Grade;
                C=max(C,.012)*(1+1.2*(Fine.b-.57));
                float grit=clamp((Cuts.b-.57)*5.6+(Fine.b-.57)*1.8,-.39,.42);
                float moss=smoothstep(.24,.88,Grade.g+grit*.86+dot(Cuts.rg-.5,float2(1.25,-1.1))+clamp((Coarse.b-.57)*5,-.26,.21))*saturate(Grade.g*3.5);
                float3 rock=lerp(float3(.154,.128,.095),float3(.066,.087,.029),moss*.88);
                float breakage=smoothstep(.067,.167,length(Coarse.rg-.50)+.24*(Cuts.r-.5));
                rock*=Grade.r/.60*(1+grit*(.65+.45*Grade.b))*(1+rough*(clamp((Coarse.b-.57)*3,-.12,.11)-.07*breakage));

                return lerp(C,rock*lerp(1,.23+.80*Cut.b,carving),saturate(Dressed*2.1));
                """,
                dict(
                    Cut=(marks, "RGB"),
                    Stone=(stone, "RGB"),
                    Grade=(vertex, ""),
                    Dressed=(vertex, "A"),
                    Fine=(detail, "RGB"),
                    Cuts=(cuts, "RGB"),
                    Coarse=(coarse, "RGB"),
                ),
            )
            depth = node("PixelDepth")
            tangent = custom(
                """
                float carving=1-smoothstep(.01,.15,abs(Dressed-.50));
                float3 q=lerp(Nrm*float3(1.88,1.88,1),float3((Cuts.rg-.5)*(2.8+2.4*Grade),1),saturate(Dressed*2.1));
                q.xy+=(Fine.rg-.5)*1.75+Dressed*smoothstep(.75,.99,Grade)*(Coarse.rg-.5)*2.1;
                q.xy+=(Cut.rg-.5)*1.78*carving;
                return normalize(q+float3(0,0,1.6*smoothstep(900,3000,D)));
                """,
                dict(
                    Cut=(marks, "RGB"),
                    Nrm=(normal, "RGB"),
                    Grade=(vertex, "B"),
                    Dressed=(vertex, "A"),
                    Cuts=(cuts, "RGB"),
                    Coarse=(coarse, "RGB"),
                    Fine=(detail, "RGB"),
                    D=(depth, ""),
                ),
            )

        if name == "M_HoltburgRoof":
            # One unique field over both slopes. Preserve the dressed
            # gables, bosses, braid and fascia on their original UVs.
            crust = tex("RoofCrust", "LINEAR_COLOR")
            # Adjacent halls can stand just 34 m apart. Reflect the
            # growth across the ridge on alternating 48 m diagonals.
            # The phase survives a 192 m landblock origin change.
            growth = tex("RoofCrust", "LINEAR_COLOR")
            phase = custom(
                """
                float alternate=step(.5,frac((Centre.x-Centre.y+1100.)/9600.));
                return float2(lerp(UV.x,1.-UV.x,alternate),UV.y);
                """,
                dict(
                    UV=(node("TextureCoordinate"), ""),
                    Centre=(node("ObjectPositionWS"), ""),
                ),
            )
            phase.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
            )
            connect(phase, "", growth, "UVs")
            tooth = tex("FDetail", "LINEAR_COLOR")
            scale = node("TextureCoordinate")
            scale.set_editor_property("u_tiling", 12.7)
            scale.set_editor_property("v_tiling", 18.4)
            connect(scale, "", tooth, "UVs")
            plant = tex("GuardianMoss", "COLOR")
            fibres = tex("GuardianMossNormal", "NORMAL")
            connect(scale, "", plant, "UVs")
            connect(scale, "", fibres, "UVs")
            slope = dict(
                Profile=(crust, "RGB"),
                Cover=(growth, "A"),
                Key=(vertex, "A"),
                Joint=(vertex, "G"),
                Mineral=(tooth, "RGB"),
                Tips=(plant, "A"),
            )
            albedo = custom(
                """
                float grit=clamp((Mineral.b-.57)*4.8,-.29,.31);
                float fascia=1-smoothstep(.01,.025,abs(Key-.34));
                float3 plate=lerp(float3(.006,.003,.002),float3(.094,.071,.055),Profile.b);
                float3 ledge=lerp(float3(.079,.061,.043),float3(.027,.020,.014),Joint);
                float w=lerp(Cover,smoothstep(.29,.76,Joint+.48*(Tips-.54)+grit*.43),fascia);
                float3 pad=lerp(Growth,dot(Growth,float3(.29,.59,.12)).xxx,.23);
                float3 moss=pad*float3(.49,.56,.36)*clamp(.72+1.42*(Tips-.50)+grit,.22,1.57);
                moss*=lerp(float3(.74,.81,.65),float3(1.33,1.12,.88),saturate(Profile.b));
                float3 c=lerp(lerp(plate,ledge,fascia)*(1+grit),moss,w);
                return lerp(Frame,c,max(fascia,1-smoothstep(.01,.03,abs(Key-.42))));
                """,
                dict(Frame=(albedo, ""), Growth=(plant, "RGB"), **slope),
            )
            tangent = custom(
                """
                float fascia=1-smoothstep(.01,.025,abs(Key-.34));
                float w=lerp(Cover,smoothstep(.29,.76,Joint+.48*(Tips-.54)),fascia);
                float2 slopeN=(Profile.rg*2.-1.)*(1-fascia);
                float3 n=float3(slopeN,sqrt(max(.04,1.-dot(slopeN,slopeN))));
                n.xy=lerp(n.xy+(Mineral.rg-.5)*2.4,.41*n.xy+Fibres.xy*.97,w);
                return normalize(lerp(Frame,n,max(fascia,1-smoothstep(.01,.03,abs(Key-.42)))));
                """,
                dict(Frame=(tangent, ""), Fibres=(fibres, "RGB"), **slope),
            )
        rough = (stone, "A")
        if name == "M_HoltburgRoof":
            matte = custom(
                """float pad=lerp(.87,.99,saturate(Tips));
                float rough=lerp(.84+.06*Mineral.b,pad,Moss);
                return lerp(Skin,rough,1-smoothstep(.05,.073,abs(Key-.38)));""",
                dict(
                    Skin=(stone, "A"),
                    Moss=(growth, "A"),
                    Key=(vertex, "A"),
                    Tips=(plant, "A"),
                    Mineral=(tooth, "RGB"),
                ),
            )
            matte.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1
            )
            rough = (matte, "")
        if name == "M_Cluster":
            matte = custom(
                "return lerp(Skin,0.944,1-smoothstep(.024,.06,abs(Mask-.28)));",
                dict(Skin=(stone, "A"), Mask=(vertex, "A")),
            )
            matte.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1
            )
            rough = (matte, "")
        for obj, pout, slot in [
            (tangent, "", "NORMAL"),
            (albedo, "", "BASE_COLOR"),
            (*rough, "ROUGHNESS"),
        ]:
            assert mel.connect_material_property(
                obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
            )

    if name.startswith("M_Sheltered") or name == "M_HoltburgRoom":
        import material_weather_intent

        material_weather_intent.exempt(mat, "interior")
    else:
        finish_options = dict(response=weather.STONE, allow_snow=True)
        if name == "M_HoltburgRoof":
            # The continuous sheet takes over in deep winter. Until then
            # the high plates shed their coat first. The sheltered slope
            # and exposed cracks retain the normal painted snow response.
            winter = node("CollectionParameter")
            winter.set_editor_property(
                "collection", u.load_asset(weather.RUNTIME + "/MPC_AcWorld")
            )
            winter.set_editor_property("parameter_name", "SeasonWinter")
            shed = custom(
                """
                float roof=1-smoothstep(.01,.03,abs(Key-.42));
                float crest=smoothstep(.13,.69,Profile.b);
                float lee=1-smoothstep(.48,.55,UV.x);
                float high=saturate(.22+.71*crest-.15*lee+.21*Cover);
                return roof*high*smoothstep(.17,.29,Winter)*(1-smoothstep(.41,.68,Winter));
                """,
                dict(
                    Profile=(crust, "RGB"),
                    Key=(vertex, "A"),
                    Cover=(growth, "A"),
                    UV=(node("TextureCoordinate"), ""),
                    Winter=(winter, ""),
                ),
            )
            shed.set_editor_property(
                "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1
            )
            finish_options["snow_override_weight"] = shed
        weather.compose_exterior(mat, finish_options)
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, site + name)
    assert out
    assets.save_loaded_asset(out)
    return out


world = "/Game/Mattekar/Rendition/WorldArt/"
quarry = root


def grain(code, family):
    # Keep all placement, occlusion, exposed faces, carvings, weather and growth.
    if family == "Guardian":
        return code.replace(
            "float3 Tint = float3(.43, .445, .40);",
            """float3 Tint = float3(.54,.437,.29);
float2 QuarryAt = Place / 184;
QuarryAt.y= .43+.37*abs(frac(QuarryAt.y)*2-1);
float3 CutStone = Texture2DSampleGrad(QuarryFace,QuarryFaceSampler,QuarryAt,S.Dx/184,S.Dy/184).rgb;
Mineral = lerp(Mineral, CutStone*1.34, .51);""",
        )
    sample = """
// Shared stone in the local frame of the carving. Keep the face unjointed.
float3 cutAt=Model/174;
float3 cutN=pow(abs(ModelNormal),4);
cutN/=max(dot(cutN,1),.001);
float2 cutX=float2(cutAt.y,.41+.39*abs(frac(cutAt.z)*2-1));
float2 cutY=float2(cutAt.x,cutX.y);
float2 cutZ=float2(cutAt.x,.41+.39*abs(frac(cutAt.y)*2-1));
float3 cutBase=Texture2DSampleGrad(QuarryFace,QuarryFaceSampler,cutX,ddx(cutAt.yz),ddy(cutAt.yz)).rgb*cutN.x+
 Texture2DSampleGrad(QuarryFace,QuarryFaceSampler,cutY,ddx(cutAt.xz),ddy(cutAt.xz)).rgb*cutN.y+
 Texture2DSampleGrad(QuarryFace,QuarryFaceSampler,cutZ,ddx(cutAt.xy),ddy(cutAt.xy)).rgb*cutN.z;
"""
    assert "float3 stone=lerp(mineral" in code
    code = code.replace(
        "float3 stone=lerp(mineral", sample + "float3 stone=lerp(mineral"
    )
    assert family == "SanctuaryTablet", family
    return code.replace(
        "float3(.94,.98,.91);",
        "float3(.86,.69,.47);\nstone=lerp(stone,cutBase*float3(1.16,1.02,.80),.53);",
    ).replace("float3(1.00,1.04,.97)", "float3(1.02,.84,.66)")


def build(key):
    family = key.split("/")[1]
    name = site + "M_" + family
    m = (
        assets.load_asset(name)
        if assets.does_asset_exist(name)
        else assets.duplicate_asset(world + key, name)
    )
    assert m, key
    seen = {}

    def visit(n):
        if not n or n.get_name() in seen:
            return
        seen[n.get_name()] = n
        for item in mel.get_inputs_for_material_expression(m, n):
            visit(item)

    visit(mel.get_material_property_input_node(m, u.MaterialProperty.MP_BASE_COLOR))
    node = next(
        n
        for n in seen.values()
        if isinstance(n, u.MaterialExpressionCustom)
        and "return Colour;" in n.get_editor_property("code")
    )
    code = node.get_editor_property("code")
    if "QuarryFace" in code:
        return
    newcode = grain(code, family)
    assert newcode != code and "QuarryFace" in newcode
    slots = list(node.get_editor_property("inputs"))
    if not any(str(s.get_editor_property("input_name")) == "QuarryFace" for s in slots):
        tex = mel.create_material_expression(m, u.MaterialExpressionTextureObject)
        tex.set_editor_property("texture", u.load_asset(site + "T_Fossil"))
        tex.set_editor_property("sampler_type", u.MaterialSamplerType.SAMPLERTYPE_COLOR)
        slot = u.CustomInput()
        slot.set_editor_property("input_name", "QuarryFace")
        node.set_editor_property("inputs", slots + [slot])
        assert mel.connect_material_expressions(tex, "", node, "QuarryFace")
    node.set_editor_property("code", newcode)
    mel.recompile_material(m)
    assert assets.save_loaded_asset(m, only_if_is_dirty=False)
    print("MADE", family)


# Only exposed tops that can receive a generated winter slab need their
# LOD0 buffers in a cooked build. The steps belong to the base mesh.
SNOW_SURFACES = {
    "bedded_crown",
    "base",
    "freestanding_pier",
    "half_pier",
    "broken_short_pier",
    "broken_medium_pier",
    "broken_tall_pier",
    "pillar",
    "short",
    "tall",
    "pedestal",
}


def block(part, mat, levels):
    tag = part
    part = "holt_" + part
    for i in range(len(levels)):
        seal = tag.startswith("carved_")
        prefix = "g20_" if seal else "holt_"
        # The intermediate and final seal reductions save under 30% each.
        source_lod = 2 * i if seal else i
        if tag == "short":
            # First reduction barely moves the cut. Skip to the second.
            source_lod = (0, 2, 3)[i]
        source = d / "site" / f"{prefix}{tag}{source_lod}.json"
        v, t = json.loads(source.read_text())
        path = site + ("SM_" + part if i == 0 else "Temp/SM_" + part + str(i))
        obj = lib.create_prop_mesh(
            [u.Vector(*p[:3]) for p in v],
            t,
            [u.LinearColor(*p[8:]) for p in v],
            [u.Vector2D(*p[6:8]) for p in v],
            [u.Vector(*p[3:6]) for p in v],
            mat,
            path,
            vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED,
        )
        assert obj, path
        if i == 0:
            mesh = obj
            mesh.set_editor_property("allow_cpu_access", tag in SNOW_SURFACES)
        else:
            assert editor.set_lod_from_static_mesh(mesh, i, obj, 0, True) == i

    if len(levels) > 1:
        assert editor.set_lod_screen_sizes(mesh, levels)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    print("SITE_READY", part)


def piece_groups():
    # Screen fractions use the saved bounds, including the bounds extension.
    # Broad shells hit the camera before the two-pixel limit. Leave space
    # between their swaps so the relief does not collapse in a single step.
    walls = [1, 0.345, 0.165, 0.085]
    return [
        (
            "M_HoltburgStone",
            [
                ("soffit", [1, 0.98, 0.58, 0.30]),
                ("rear", walls),
                ("west_wall", walls),
                ("east_wall", walls),
                ("entrance_wall", [1, 0.34, 0.17]),
                ("freestanding_pier", [1, 0.85, 0.63, 0.42]),
                ("half_pier", [1, 0.68, 0.45, 0.28]),
            ],
        ),
        (
            "M_Fracture",
            [
                ("broken_short_pier", [1, 0.25, 0.137]),
                ("broken_medium_pier", [1, 0.26, 0.132, 0.071]),
                ("broken_tall_pier", [1, 0.40, 0.225]),
            ],
        ),
        (
            "M_HoltburgRoom",
            [
                ("chamber", [1, 0.78, 0.50, 0.30]),
                ("interior_spiral_relief", [1, 0.22, 0.165, 0.125]),
            ],
        ),
        (
            "M_ShelteredMineralSeal",
            [(n, [1, 0.68]) for n in ["carved_floor", "carved_ceiling"]],
        ),
        (
            "M_CutTies",
            [
                ("pillar", [1, 0.82, 0.52, 0.30]),
                ("short", [1, 0.27, 0.15]),
                ("tall", [1, 0.54, 0.33, 0.17]),
            ],
        ),
        ("M_HoltburgRoof", [("bedded_crown", [1, 0.92])]),
        (
            "M_Cluster",
            [
                ("base", [1, 0.99, 0.60, 0.32]),
                # Keep the tie arrises through the last level. The next
                # reduction loses the self-shadow and flips their normals.
                ("pedestal", [1, 0.51, 0.28]),
            ],
        ),
    ]


def import_site():
    ts = {k: u.load_asset(root + "T_" + k) for k in ["Fsettled", "FFaceN", "FDetail"]}
    for k in ["GuardianMoss", "GuardianMossNormal"]:
        ts[k] = u.load_asset(world + "CragstoneStructures/Guardian/T_" + k)
    old = ap.ROOT
    try:
        ap.ROOT = site
        for key in [
            "PierCuts",
            "Fossil",
            "FossilN",
            "MineralSeal",
            "MineralSealN",
            "RoofCrust",
        ]:
            kind = (
                u.TextureCompressionSettings.TC_NORMALMAP
                if key == "MineralSealN"
                else u.TextureCompressionSettings.TC_BC7
            )
            name = "T_" + key
            ts[key] = ap.import_texture(
                d / (name + ".png"), name, key not in ("Fossil", "MineralSeal"), kind
            )
            if key == "PierCuts":
                ts[key].set_editor_property("max_texture_size", 2048)
                assert assets.save_loaded_asset(ts[key], only_if_is_dirty=False)
    finally:
        ap.ROOT = old
    for name, pieces in piece_groups():
        mat = finish(ts, name, 3.47)
        for piece, levels in pieces:
            block(piece, mat, levels)
    for key in [
        "CragstoneStructures/Guardian/M_Stone",
        "Dungeons/SanctuaryTablet/M_Stone",
    ]:
        build(key)
    print("GROUP_ONE_READY")


if __name__ == "__main__":
    import_site()
