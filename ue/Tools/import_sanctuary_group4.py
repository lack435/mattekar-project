"""Import the Sanctuary exteriors and the floating tower's masonry partitions."""

from pathlib import Path
import sys

import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import import_sanctuary_group_e as quarry  # noqa: E402

STRUCTURES = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/"
MASONS = STRUCTURES + "Quarry9978/Masons/"
LEVELS = {
    "SM_Spire": (1., .31, .145, .068),
    "SM_SpireEntry": (1., .19, .091, .046),
    "SM_Lighthouse": (1., .205, .13, .062),
    "SM_LighthousePaving": (1.,),
}


def required(path):
    obj = u.load_asset(path)
    if not obj:
        raise ValueError(f"Missing study dependency {path}")
    return obj


def import_brazier(source=base / "out/sanctuary/group4"):
    """The bowl and the unlit coal bed share one atlas and one section."""
    previous = quarry.ap.ROOT
    try:
        quarry.ap.ROOT = quarry.SHARED
        albedo = quarry.ap.import_texture(source / "T_CinderBronze.png", "T_CinderBronze")
    finally:
        quarry.ap.ROOT = previous

    def bronze(node, connect, tex, custom):
        color = tex(albedo, "COLOR")
        uv = node("TextureCoordinate")
        sampler = node("TextureObject")
        sampler.set_editor_property("texture", albedo)
        normal = custom("""
            float2 d = float2(1.0 / 1024.0, 0.0);
            float l = Texture2DSample(Grain, GrainSampler, UV-d.xy).g;
            float r = Texture2DSample(Grain, GrainSampler, UV+d.xy).g;
            float t = Texture2DSample(Grain, GrainSampler, UV-d.yx).g;
            float b = Texture2DSample(Grain, GrainSampler, UV+d.yx).g;
            return normalize(float3((l-r)*3., (t-b)*3., 1.));
        """, dict(Grain=(sampler, ""), UV=(uv, "")))
        scalar = u.CustomMaterialOutputType.CMOT_FLOAT1
        inputs = dict(UV=(uv, ""))
        # Below the casting sit two islands, hammered heads and charcoal.
        rough = custom("return UV.y < .131 ? (UV.x < .33 ? .67 : .94) : .71;", inputs, scalar)
        metal = custom("return UV.y < .131 ? (UV.x < .33 ? .53 : 0.) : .20;", inputs, scalar)
        assert u.MaterialEditingLibrary.connect_material_property(*metal, u.MaterialProperty.MP_METALLIC)
        # Ember heat clears the coal island and the cup, leaving the cold
        # foot and its studs exposed to the normal accumulation history.
        heat, _ = custom(
            "return UV.y < .131 ? step(.33, UV.x) : smoothstep(.67, .78, UV.y);",
            inputs, scalar
        )
        return (color, ""), normal, rough, None, None, heat

    finish = quarry.iss.save_shared_material("M_CinderBronze", quarry.weather.IRON, bronze)
    quarry.import_one_group_e_mesh(
        "SM_SmallBrazier", (1., .11, .04, .018), 0, {"M_CinderBronze": finish}, [], source=source
    )


def import_partitions(source=base / "out/sanctuary/group4"):
    # One section, 18-152 triangles at full detail. The room retains collision.
    masonry = required(MASONS + "M_Site")
    for room in (0, 3, 5, 6):
        quarry.import_one_group_e_mesh(
            f"SM_Partition_0423{room:04X}", (1.,), 0, {"M_Site": masonry}, [],
            output=MASONS + "Site/", source=source
        )


def spire_stone():
    """Weatherable version of the single-stone trim and gallery return."""
    def stone(node, connect, tex, custom):
        position = node("TransformPosition")
        position.set_editor_property("transform_source_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        position.set_editor_property("transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        connect(node("WorldPosition"), "", position, "")
        grade = node("VertexColor")

        def sample(scale, path=MASONS + "T_FDetail", kind="LINEAR_COLOR"):
            uv = custom("""
                float3 fn = abs(cross(ddx(P), ddy(P)));
                float2 p = fn.z > max(fn.x,fn.y) ? P.xy : float2(abs(P.x)-abs(P.y),-P.z);
                return p * """ + scale + ";", dict(P=(position, "")), u.CustomMaterialOutputType.CMOT_FLOAT2)
            tap = tex(required(path), kind)
            connect(uv[0], "", tap, "UVs")
            return tap, "RGB"

        fine = sample("(6.75/360.)")
        coarse = sample("(1./215.)")
        streak = sample("float2(1./74.,1./360.)")
        pigment = sample(".0091", quarry.SHARED + "T_SanctuaryCarvedRock", "COLOR")
        grain = sample(".0091", quarry.SHARED + "T_SanctuaryCarvedRockFineN", "NORMAL")
        color = custom("""
            float l = clamp(1.+.91*(Fine.b-.57)+.49*(Coarse.b-.57)+.32*(Streak.b-.57),.68,1.25);
            l *= clamp(1.+3.05*(dot(Mineral,float3(.28,.59,.13))-.135),.69,1.36);
            float3 stone = float3(.1447,.1246,.092)*l * Grade/.82;
            return stone * lerp(float3(.948,.975,1.07),float3(1.06,1.,.94),smoothstep(.55,.94,Grade));
        """, dict(Mineral=pigment, Grade=(grade, "R"), Fine=fine, Coarse=coarse, Streak=streak))
        normal = custom("""
            float3 n = normalize(V);
            float3 t = abs(n.z)>.8 ? float3(1.,0.,0.) : normalize(cross(float3(0,0,1),n));
            float2 d = Grain.xy*.24+(Fine.rg-.5)*1.33+(Coarse.rg-.5)*.46;
            return normalize(n + t*d.x + cross(n,t)*d.y);
        """, dict(Grain=grain, Fine=fine, Coarse=coarse, V=(node("VertexNormalWS"), "")))
        rough = custom("return .89;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        from sanctuary_snow import trim_pockets

        pockets = trim_pockets(custom, node, fine, coarse, (grade, "R"))
        return color, normal, rough, None, None, pockets

    return quarry.iss.save_shared_material("M_SpireStone", quarry.weather.STONE, stone, tangent_space=False)


def import_exteriors(source=base / "out/sanctuary/group4", names=tuple(LEVELS)):
    if "SM_Lighthouse" in names and "SM_LighthousePaving" not in names:
        names = (*names, "SM_LighthousePaving")
    for name in names:
        sizes = LEVELS[name]
        for level in range(len(sizes)):
            part = source / f"{name}_LOD{level}.fbx"
            if not part.is_file():
                raise FileNotFoundError(part)
    materials = {
        "M_Site": required(MASONS + "M_Site"),
        "M_HillSettled": required(quarry.HILLTOP + "M_HillSettled"),
        "M_SanctuaryFragment": required(quarry.SHARED + "M_SanctuaryFragment"),
        "SpireFinish": required(STRUCTURES + "Spire/SM_sanctuary").get_material(0),
        "SpireBacking": required(STRUCTURES + "Spire/SM_backing").get_material(0),
        "LightFinish": required(STRUCTURES + "Lighthouse/SM_details").get_material(0),
    }
    if "SM_Spire" in names:
        from import_sanctuary_roofs import roof_material

        materials["M_LivingSward"] = roof_material(save=True)
        quarry.import_one_group_e_mesh(
            "SM_SpireBlades", LEVELS["SM_Spire"], 0, materials, [], output=MASONS + "Site/", source=source
        )
    if "SM_Lighthouse" in names or "SM_LighthousePaving" in names:
        import import_sanctuary_braid as braid

        materials.update(braid.materials(source))
        materials["BraidRelief"] = materials["M_LightBraid"]
        materials["M_FineSandstone"] = quarry.build_quarry_material("M_FineSandstone")
    if "SM_Spire" in names or "SM_SpireEntry" in names:
        materials["M_SpireStone"] = spire_stone()
    if not all(materials.values()):
        raise ValueError("Missing exterior finish")
    for name in names:
        quarry.import_one_group_e_mesh(
            name, LEVELS[name], 0, materials, [], output=MASONS + "Site/", source=source
        )


def import_banks(source=base / "out/sanctuary/group4"):
    """Keep each fitted entrance and pair it with the common grass edge."""
    from import_sanctuary_roofs import roof_material

    materials = {
        "M_LivingSward": roof_material(save=True),
        "M_HillSettled": required(quarry.HILLTOP + "M_HillSettled"),
    }
    names = ["SM_hill_" + prefix + "cutbase" for prefix in (
        "", "1d13_", "5318_", "east_", "lower_", "middle_", "upper_west_"
    )]
    for name in [*names, "SM_HillBlades"]:
        quarry.import_one_group_e_mesh(
            name, (1., .48, .22, .10), 0, materials, [], output=quarry.HILLTOP, source=source
        )


if __name__ == "__main__":
    import_banks()
    import_exteriors()
