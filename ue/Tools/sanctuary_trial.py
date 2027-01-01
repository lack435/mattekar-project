"""Private PIE trial. Run in the editor with PIE stopped."""

import json
import sys
import unreal as u
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402 - project tools path above
import authored_roof_weather as weather  # noqa: E402

root = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"
d = base / "out/sanctuary/replay"
mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
site = root + "Site/"


def maps():
    old = ap.ROOT
    ap.ROOT = root
    try:
        ts = {}
        for name in (
            "Fsettled",
            "FDetail",
            "FFaceN",
            "walkB",
            "walkN",
            "Beast",
            "BeastN",
            "Stone",
            "Breaks",
        ):
            parent = d / "risers" if name in ("Stone", "Breaks") else d
            normal = name in ("BeastN", "Breaks", "FFaceN", "walkN")
            src_name = ("T_" + name) if name.startswith("Fort") else name
            compression = (
                u.TextureCompressionSettings.TC_NORMALMAP
                if normal
                else u.TextureCompressionSettings.TC_BC7
            )
            tex = ap.import_texture(
                parent / (src_name + ".png"),
                "T_" + name,
                normal or name == "FDetail",
                compression,
            )
            tex.set_editor_property("compression_settings", compression)
            tex.set_editor_property("max_texture_size", 4096)
            if normal:
                tex.set_editor_property("flip_green_channel", False)
            assets.save_loaded_asset(tex)
            ts[name] = tex
        ts["StepDetail"] = u.load_asset(
            root.replace("Quarry9978/Masons/", "FittedStairs/") + "T_Detail"
        )
        assert ts["StepDetail"]
        return ts
    finally:
        ap.ROOT = old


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

    if name in ("M_Site", "M_BrokenSite"):
        stone = tex("Fsettled", "COLOR")
        flag = tex("walkB", "COLOR")
        relief = tex("walkN", "NORMAL")
        normal = tex("FFaceN", "NORMAL")

        adjusted = tex("FDetail", "LINEAR_COLOR")
        connect(coord, "", adjusted, "UVs")
        albedo = custom(
            "float3 C=lerp(Wall,Flag,Floor); float moss=Foot*smoothstep(.28,.93,Foot+4*(Grit.b-.59)+1.7*(C.g-.14));return lerp(C,float3(.066,.083,.034),moss*.78)*Shade*(1+0.62*(Grit.b-.569));",
            dict(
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
            "float3 q=lerp(Nrm,Flag,Floor)+(Fine-float3(.5,.5,.58))*float3(1.05,1.05,0);return normalize(q+float3(0,0,2.0*smoothstep(900,3000,D)));",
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
        if name == "M_BrokenSite":
            # Preserve the approved facing graph. Alpha is zero only in
            # the packing between the tails of the broken facing stones.
            position = node("TransformPosition")
            position.set_editor_property(
                "transform_source_type",
                u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
            )
            position.set_editor_property(
                "transform_type",
                u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
            )
            connect(node("WorldPosition"), "", position, "")
            local_normal = node("Transform")
            local_normal.set_editor_property(
                "transform_source_type",
                u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
            )
            local_normal.set_editor_property(
                "transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE
            )
            connect(node("VertexNormalWS"), "", local_normal, "")
            projection = Path(__file__).with_name("sanctuary_packing.hlsl").read_text()

            def packing_sample(suffix, kind, result):
                obj = node("TextureObject")
                obj.set_editor_property(
                    "texture", u.load_asset(site + "Stairs/T_PlatformLimestone" + suffix)
                )
                obj.set_editor_property(
                    "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
                )
                return custom(
                    projection + result,
                    dict(Rock=(obj, ""), P=(position, ""), N=(local_normal, "")),
                )

            crust = packing_sample("", "COLOR", """
                float3 stone = sx*weights.x + sy*weights.y + sz*weights.z;
                float value = dot(stone,float3(.299,.587,.114));
                float3 warm = lerp(stone,value.xxx,.69)*float3(.51,.408,.298);
                return lerp(warm,value*float3(.95,.81,.63),saturate(N.z)*saturate(N.z));
            """)
            packed_normal = packing_sample("N", "NORMAL", """
                float2 a = sx.xy*2-1;
                float2 b = sy.xy*2-1;
                float2 c = sz.xy*2-1;
                float3 d = float3(0,a.x,-a.y)*weights.x +
                           float3(b.x,0,-b.y)*weights.y + float3(c,0)*weights.z;
                return normalize(N + 1.48*d);
            """)
            world_normal = node("Transform")
            world_normal.set_editor_property(
                "transform_source_type",
                u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
            )
            world_normal.set_editor_property(
                "transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD
            )
            connect(packed_normal, "", world_normal, "")
            albedo = custom(
                "return lerp(Core,Face,Keep);",
                dict(Core=(crust, ""), Face=(albedo, ""), Keep=(vertex, "A")),
            )
            tangent = custom(
                """
                float3 n = mul(Parameters.TangentToWorld,Core);
                n = normalize(lerp(n,float3(0,0,1),.45*smoothstep(1000,3400,D)));
                return lerp(n,Face,Keep);
                """,
                dict(Core=(world_normal, ""), Face=(tangent, ""),
                     Keep=(vertex, "A"), D=(depth, "")),
            )
            grit = node("LinearInterpolate")
            grit.set_editor_property("const_a", .88)
            connect(rough[0], rough[1], grit, "B")
            connect(vertex, "A", grit, "Alpha")
            rough = (grit, "")
    else:
        panel = name == "M_Panel"
        stone = tex("Beast" if panel else "Stone", "COLOR")
        normal = tex("BeastN" if panel else "Breaks", "NORMAL")
        detail = tex("FDetail" if panel else "StepDetail", "LINEAR_COLOR")
        connect(coord, "", detail, "UVs")
        grit = "0.57*Grit-.324" if panel else "1.46*Grit-.878"
        scale = "float3(1.06,1.06,0)" if panel else "float3(2,-2,2)"
        albedo = custom(
            "return Pigment*Shade*(1+saturate(3.24*Rgh-1.38)*(" + grit + "));",
            dict(
                Pigment=(stone, "RGB"),
                Rgh=(stone, "A"),
                Grit=(detail, "B"),
                Shade=(vertex, "R"),
            ),
        )
        tangent = custom(
            "return normalize(Nrm+(Fine-float3(.5,.5,.607))*"
            + scale
            + "*saturate(3.24*Rgh-1.38));",
            dict(Nrm=(normal, "RGB"), Fine=(detail, "RGB"), Rgh=(stone, "A")),
        )
        rough = (stone, "A")
    for obj, pout, slot in [
        (tangent, "", "NORMAL"),
        (albedo, "", "BASE_COLOR"),
        (*rough, "ROUGHNESS"),
    ]:
        assert mel.connect_material_property(
            obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
        )
    settings = dict(response=weather.STONE, allow_snow=True)
    if name in ("M_Site", "M_BrokenSite"):
        from sanctuary_snow import snow_pockets

        settings["snow_override_weight"] = snow_pockets(
            custom, node, connect, stone, adjusted, floor=vertex
        )
    weather.compose_exterior(mat, settings)
    mel.recompile_material(mat)

    out = lib.promote_holtburg_material(mat, root + name)
    assert out
    assets.save_loaded_asset(out)
    return out


# Only upward, exposed surfaces are sampled by the winter sheet.
# Room geometry, shadow casters, reliefs and steep spires stay GPU-only.
SNOW_SURFACES = {
    "straight_stone",
    "straight_mirrored_stone",
    "corner_stone",
    "corner_mirrored_stone",
    "gateway_stone",
    "corner_seal",
    "corner_mirrored_seal",
    "gateway_seal",
    "monument_tall",
    "tower_terrace",
}


def fort_iron():
    """Keep the coastal iron's projected grain, weather and material response."""
    from coastal_fortress_materials import detail_tier
    from import_cottage_props import promote as save_master
    from material_graph_edit import quiet
    from preview_holtburg_tavern_patch import material

    def setup(candidate):
        detail_tier(candidate)
        quiet(candidate, "two_sided", False)

    rust = u.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/T_BloodRust")
    if not rust:
        raise RuntimeError("Missing coastal iron texture")
    candidate = material(
        {"stone": {"base": rust}}, Path(__file__).with_name("sanctuary_iron.hlsl"), 1,
        model_space=True, exterior_weather={"response": weather.IRON}, extend=setup,
    )
    return save_master(candidate, root + "M_FortIron")


def crown_material():
    import import_sanctuary_group1 as hall

    textures = {
        key: u.load_asset(hall.site + "T_" + key)
        for key in ("MineralSeal", "MineralSealN")
    }
    textures["FDetail"] = u.load_asset(root + "T_FDetail")
    for key in ("SanctuaryMoss", "SanctuaryMossN", "SanctuaryMossH"):
        textures[key] = u.load_asset(site + "Shared/T_" + key)
    if not all(textures.values()):
        raise ValueError("Build the hall relief and shared moss first")
    return hall.finish(textures, "M_FortCrownSeal", 3.47)


def block(part):
    seal = part.endswith("_seal")
    if seal:
        mat = u.load_asset(site + "Holtburg/M_FortCrownSeal")
    elif part.endswith("_red"):
        mat = u.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/M_Iron")
    elif part in ("broken_stone", "undercut_stone"):
        mat = u.load_asset(root + "M_BrokenSite")
    else:
        mat = u.load_asset(root + ("M_Panel" if part.startswith("K_") else "M_Site"))
    assert mat, part
    count = 1 if part.startswith("Shade_") else (2 if seal else 4)
    for i in range(count):
        data = json.loads(
            (
                (d / "site" / (part + ".json"))
                if part.startswith("Shade_")
                else (d / "site" / (part + str(i) + ".json"))
            ).read_text()
        )
        path = site + ("SM_" + part if i == 0 else "Temp/SM_" + part + str(i))
        if part.endswith("_red"):
            from import_tower_house import create_mesh

            obj = create_mesh(data, mat, path, projected_repeat_centimeters=80)
        else:
            v, t = data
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
            mesh.set_editor_property("allow_cpu_access", part in SNOW_SURFACES)
        else:
            assert editor.set_lod_from_static_mesh(mesh, i, obj, 0, True) == i
    levels = (
        [1.0, 0.28, 0.119, 0.049]
        if not part.startswith("K_")
        else [1.0, 0.23, 0.10, 0.039]
    )
    # In the roughly 28 m broken walls the largest removed rubble details
    # span 12, 21 and 27 cm. Keep each swap below two pixels at 4K.
    if part.startswith(("broken_", "undercut_")):
        levels = [1.0, 0.105, 0.055, 0.033]
    if seal:
        # Keep the deepest incisions under two pixels at 4K outdoors.
        levels = [1.0, 0.40]
    if not part.startswith("Shade_"):
        assert editor.set_lod_screen_sizes(mesh, levels)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    print("SITE_READY", part)


def promote():
    textures = maps()
    fort_iron()
    if (d / "site/corner_seal0.json").exists():
        crown_material()
    finish(textures, "M_BrokenSite", 8.58)
    for name, tiling in (("M_Site", 8.58), ("M_Panel", 7.68), ("M_Riser", 5.76)):
        finish(textures, name, tiling)
    for path in sorted((d / "site").glob("*0.json")):
        block(path.stem[:-1])
    for path in sorted((d / "site").glob("Shade_*.json")):
        block(path.stem)


if __name__ == "__main__":
    promote()
