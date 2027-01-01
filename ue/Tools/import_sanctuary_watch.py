"""Import the green bank and lined 01001106 shell for ac.SanctuaryTrial."""

from pathlib import Path
import sys

import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_roof_weather as weather  # noqa: E402
import import_sanctuary_fort as fort  # noqa: E402
import import_sanctuary_roofs as roofs  # noqa: E402
from import_sanctuary_group4 import MASONS, STRUCTURES, quarry, required  # noqa: E402

mel = u.MaterialEditingLibrary

# The bank never changes the appearance of the standalone 717 roof material.
# The stone itself wears the thin layer in the joints above the raised patches.
WALL_FILM = """
float3 p=Pos*float3(1,-1,1);
float a=abs(p.x),b=abs(p.y),z=p.z;
float t=p.x*.74+p.y*1.18;
float h=168+.017*p.y-.013*p.x+15*sin(t*.013)+11*cos(p.x*.031-p.y*.022);
h+=26*exp(-abs(a-b)*.013);
float inside=step(max(a,b),438.);
h=lerp(h,92+12*cos(t*.029)+21*exp(-abs(a-b)*.018),inside);
if(a<120+.6*z && p.y>385.)h=98+20*sin(p.y*.051);
float lateral=(a>b?p.y:p.x)+2.6*sin(.067*z+.19*t);
float underKnot=inside*(1.-smoothstep(40.,93.,abs(lateral)));
float3 field=p*.024+float3(.3,.4,.01);
float3 fc=floor(field);
float3 uv=frac(field);
uv=uv*uv*(3-2*uv);
float4 id=dot(fc,float3(1.,37.,197.))+float4(0.,1.,37.,38.);
float4 layer=lerp(frac(sin(id)*17813.1),frac(sin(id+197.)*17813.1),uv.z);
float2 wetPair=lerp(layer.xz,layer.yw,uv.x);
float blot=lerp(wetPair.x,wetPair.y,uv.y);
float streak=pow(saturate(.5+.5*sin(lateral*.159+4.*blot+Grit.b)),4)*underKnot;
float age=clamp(h+12.,72.,211.)+17.*streak+42.*(blot-.5);
float grain=clamp((Grit.b-.57)*3.3,-.5,.55);
float joints=saturate(Cov.r*1.65+Cov.g*.42);
float porous=saturate(.49+grain+1.9*(Grit.r-.5)+.85*(Grit.g-.5)+2.8*(Wall.g-.131)+.51*(blot-.5)+2.4*(Grit.b-Grit.r-.07));
float seed=saturate(1.45*porous-.18+1.67*(Wall.r-Wall.g)+.16*streak);
float stain=1.-smoothstep(-19.,71.,z-age-52.*(seed-.58)-24.*joints);
stain=max(stain,underKnot*(.19+.82*streak)*(1.-smoothstep(129.,166.,z)));
float growth=1.-smoothstep(-33.,29.,z-age-81.*(porous-.59)-47.*joints);
float3 tone=C*lerp(float3(1,1,1),float3(.39,.45,.38),stain*(.69+.31*seed));
float3 saturated=C*lerp(float3(.115,.218,.108),float3(.31,.44,.18),porous);
tone=min(tone,lerp(tone,saturated,growth*(.71+.26*joints)));
// On open stone only the pores and the mortar retain moisture.
float cling=smoothstep(.38,.84,porous+.47*joints);
float clean=step(438.,max(a,b))*(1.-step(a,120.+.6*z)*step(385.,p.y));
tone=lerp(tone,lerp(C,C*float3(.51,.54,.46),stain*(.25+.58*cling)),clean);
return tone*Shade*(1+0.62*(Grit.b-.569));
"""

MOSS = """
    const float Strength=.45;
    float shade=saturate(Grade.g);
    float dead=smoothstep(.61,.89,shade+.14*pit);
    if(Flag>.76)return frond*Grade.r*(1.+.46*pit)*lerp(float3(.46,.54,.32),float3(.91,.97,.44),Strength);
"""
MOSS_BED = """
    if(Flag<.06){
        float joint=saturate(.68-Floor.g*4.2);
        float3 flags=float3(.115,.112,.101)*clamp(.98+(Floor.g-.13)*1.45+pit*.34,.80,1.13);
        float smear=smoothstep(.015,.43,Grade.g+.09*pit);
        float gather=smoothstep(.10,.59, Grade.g+pit*.31+(Tips-.51)*.53+joint*.37);
        float3 dusty=lerp(flags,earth*.61,max(joint*.89,smear*.91));
        return lerp(dusty,grass*float3(.26,.44,.65),gather*.86);
    }
    float room=step(.16,Flag)*(1.-step(.28,Flag));
    float cushion=smoothstep(.12,.75,Grade.b+pit+.38*(Tips-.45));
    float3 olive=lerp(float3(.34,.50,.245),float3(.66,.68,.27),shade);
    float3 moss=lerp(grass*olive,earth*.65,dead*.76);
    moss=lerp(moss,lerp(Tuft,Bed,.38)*float3(.31,.66,.54),room*.72);
    float3 loam=lerp(earth*.45,moss,.62);
    float3 living=lerp(loam,moss,cushion);
    if(room<.5){
        float tip=saturate(.5+1.6*(tips-.48)+.46*pit+.32*shade);
        float3 plant=grass*lerp(float3(.59,.94,.34),float3(1.26,1.35,.50),tip);
        plant=lerp(plant,earth*float3(1.19,.84,.49),.66*smoothstep(.81,.99,shade+.12*pit));
        living=lerp(living,plant*(.82+.21*cushion),Strength);
    } else if(Flag<.212)living*=1.09;
    return living*float3(1.,1.,.935)*Grade.r*(.78+.24*shade)*lerp(float3(1.,1.,1.),float3(.72,.96,.73),room);
"""

# Coverage belongs only to the overlay. Retain actual stone in every opening.
EDGE = """
    if(Flag<.06 || Flag>.76)return 1.;
    float pore=clamp(3.6*(Fine.b-.57)+(Tips-.51)*1.9+1.4*(Bed.g-.14),-.57,.57);
    float gap=Grade.b+.44*pore+.14*(Growth.g-.1);
    return smoothstep(.30,.57,gap);
"""

# The pale, sky-facing edge of the splayed entry is also part of the
# room overlay. Keep the flagstone finish and dry tips independent.
SPECULAR = """
    float wall=step(.212,Flag)*(1.-step(.26,Flag));
    float bank=step(.07,Flag)*(1.-step(.7,Flag));
    return lerp(.5,lerp(.431,.18,wall),bank);
"""


def growth(mat, custom, inputs):
    mat.set_editor_property("blend_mode", u.BlendMode.BLEND_MASKED)
    pins = {k: inputs[k] for k in ("Grade", "Flag", "Tips", "Fine", "Growth", "Bed")}
    edge = custom(EDGE, pins, u.CustomMaterialOutputType.CMOT_FLOAT1)
    spec = custom(
        SPECULAR, {"Flag": inputs["Flag"]}, u.CustomMaterialOutputType.CMOT_FLOAT1
    )
    assert mel.connect_material_property(edge, "", u.MaterialProperty.MP_OPACITY_MASK)
    assert mel.connect_material_property(spec, "", u.MaterialProperty.MP_SPECULAR)
    return MOSS, MOSS_BED


def watch_wall(ts):
    tiling = 8.58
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

    stone = tex("Fsettled", "COLOR")
    flag = tex("walkB", "COLOR")
    relief = tex("walkN", "NORMAL")
    normal = tex("FFaceN", "NORMAL")

    adjusted = tex("FDetail", "LINEAR_COLOR")
    connect(coord, "", adjusted, "UVs")
    joint = tex("Mortar", "COLOR")
    wp = node("WorldPosition")
    local = node("TransformPosition")
    local.set_editor_property(
        "transform_source_type",
        u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local.set_editor_property(
        "transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL
    )
    connect(wp, "", local, "")
    depth = node("PixelDepth")
    albedo = custom(
        "float3 C=lerp(Wall,Flag,Floor);float s=smoothstep(400,1400,ViewDist);float m=lerp(Cov.r,pow(max(Cov.g,0),.46),s);C+=float3(.105,.092,.07)*m*(.23+1.22*s);"
        + WALL_FILM,
        dict(
            Pos=(local, ""),
            Cov=(joint, "RGB"),
            ViewDist=(depth, ""),
            Foot=(vertex, "B"),
            Wall=(stone, "RGB"),
            Flag=(flag, "RGB"),
            Floor=(vertex, "G"),
            Grit=(adjusted, ""),
            Shade=(vertex, "R"),
        ),
    )
    depth = node("PixelDepth")
    tangent = custom(
        "float3 q=lerp(Nrm,Flag,Floor)*float3(1.14,1.14,1)+(Fine-float3(.5,.5,.58))*float3(1.05,1.05,0);return normalize(q+float3(0,0,1.7*smoothstep(2000,4500,D)));",
        dict(
            D=(depth, ""),
            Nrm=(normal, "RGB"),
            Flag=(relief, "RGB"),
            Floor=(vertex, "G"),
            Fine=(adjusted, ""),
        ),
    )
    rough = node("LinearInterpolate")
    connect(stone, "A", rough, "A")
    connect(flag, "A", rough, "B")
    connect(vertex, "G", rough, "Alpha")
    rough = (rough, "")
    for obj, pout, slot in [
        (tangent, "", "NORMAL"),
        (albedo, "", "BASE_COLOR"),
        (*rough, "ROUGHNESS"),
    ]:
        assert mel.connect_material_property(
            obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
        )
    # The flared skirt is one slope (normal Z .625). Break its uniform
    # snow catch along mortar beds and hollows. Keep the normal response
    # on level caps, the paving and the separate moulding material.
    from sanctuary_snow import snow_pockets

    pockets = snow_pockets(custom, node, connect, stone, adjusted, mortar=joint, floor=vertex)
    weather.compose_exterior(
        mat, dict(response=weather.STONE, allow_snow=True, snow_override_weight=pockets)
    )
    mel.recompile_material(mat)

    saved = fort.lib.promote_holtburg_material(mat, quarry.SHARED + "M_WatchWall")
    if not saved or fort.lib.verify_material_shader_maps(saved):
        raise ValueError("Watchtower stone failed to compile")
    fort.assets.save_loaded_asset(saved)
    return saved


def import_watch(source):
    textures = {
        k: required(MASONS + "T_" + k)
        for k in ["Fsettled", "FFaceN", "walkB", "walkN", "FDetail"]
    }
    previous = quarry.ap.ROOT
    try:
        quarry.ap.ROOT = quarry.SHARED
        textures["Mortar"] = quarry.ap.import_texture(
            source / "T_WatchMortar.png", "T_WatchMortar"
        )
    finally:
        quarry.ap.ROOT = previous
    materials = {
        "M_WatchWall": watch_wall(textures),
        "M_TowerGrowth": roofs.roof_material(save=True, bank=growth),
        "M_Stone": required(
            STRUCTURES + "Watchtower/SM_watchtower_exterior"
        ).get_material(0),
        "M_Coastal": required(
            STRUCTURES + "Watchtower/SM_watchtower_lining"
        ).get_material(0),
        "M_SanctuaryCarvedRock": required(quarry.SHARED + "M_SanctuaryCarvedRock"),
        "M_SanctuaryMortar": required(quarry.SHARED + "M_SanctuaryMortar"),
    }
    if not all(materials.values()):
        raise ValueError("Missing watchtower finish")
    for part in ("WatchExterior", "WatchLining", "WatchBlades"):
        quarry.import_one_group_e_mesh(
            "SM_" + part,
            (1.0, 0.32, 0.15, 0.07),
            0,
            materials,
            [],
            output=MASONS + "Site/",
            source=source,
        )


if __name__ == "__main__":
    import_watch(base / "out/sanctuary/group4")
