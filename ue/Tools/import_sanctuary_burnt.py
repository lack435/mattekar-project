"""Build the Sanctuary tower finishes and their trial level chains."""

from pathlib import Path
import runpy
import sys

import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_roof_weather as weather  # noqa: E402
import import_sanctuary_fort as fort  # noqa: E402

from import_sanctuary_group4 import MASONS, quarry, required  # noqa: E402

mel = u.MaterialEditingLibrary


def finish(ts, name, burn, part):
    tiling = 8.58 if burn or name == "M_Panel" else 4.10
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

    if name == "M_Site":
        floor = (vertex, "G")
        if part == "BurntLeaning":
            # Alpha-zero frame blocks use G as an edge coordinate.
            flags = node("Multiply")
            connect(vertex, "G", flags, "A")
            connect(vertex, "A", flags, "B")
            floor = (flags, "")
        stone = tex("Fsettled", "COLOR")
        flag = tex("walkB", "COLOR")
        relief = tex("walkN", "NORMAL")
        normal = tex("FFaceN", "NORMAL")

        adjusted = tex("FDetail", "LINEAR_COLOR")
        connect(coord, "", adjusted, "UVs")
        joint = tex("Mortar", "COLOR")
        depth = node("PixelDepth")
        albedo = custom(
            (
                "float3 C=lerp(Wall,Flag,Floor);float s=smoothstep(400,1400,ViewDist);float m=lerp(Cov.r,pow(max(Cov.g,0),.46),s);C+=float3(.025,.021,.013)*m*s; float moss=Foot*smoothstep(.28,.93,Foot+4*(Grit.b-.59)+1.7*(C.g-.14));return lerp(C,float3(.066,.083,.034),moss*.78)*Shade*(1+0.62*(Grit.b-.569));"
                if burn
                else "float3 C=lerp(Wall,Flag,Floor);C=lerp(dot(C,float3(.288,.584,.128))*float3(1.193,.989,.737),C,.83);float s=smoothstep(400,1400,ViewDist);float m=lerp(Cov.r,pow(max(Cov.g,0),.46),s);C+=float3(.105,.092,.07)*m*(.20+1.02*s); float moss=Foot*smoothstep(.28,.93,Foot+4*(Grit.b-.59)+1.7*(C.g-.14));return lerp(C,float3(.066,.083,.034),moss*.78)*Shade*(clamp(1+3.95*(Grit.b-.569),.53,1.48));"
            ),
            dict(
                Cov=(joint, "RGB"),
                ViewDist=(depth, ""),
                Foot=(vertex, "B"),
                Wall=(stone, "RGB"),
                Flag=(flag, "RGB"),
                Floor=floor,
                Grit=(adjusted, ""),
                Shade=(vertex, "R"),
            ),
        )
        depth = node("PixelDepth")
        tangent = custom(
            (
                "float3 q=lerp(Nrm,Flag,Floor)*float3(1,1,1)+(Fine-float3(.5,.5,.58))*float3(.29,.29,0);return normalize(q+float3(0,0,1.7*smoothstep(2000,4500,D)));"
                if burn
                else "float3 q=lerp(Nrm,Flag,Floor)*float3(1.14,1.14,1)+(Fine-float3(.5,.5,.58))*float3(1.82,1.82,0);return normalize(q+float3(0,0,1.7*smoothstep(2000,4500,D)));"
            ),
            dict(
                D=(depth, ""),
                Nrm=(normal, "RGB"),
                Flag=(relief, "RGB"),
                Floor=floor,
                Fine=(adjusted, ""),
            ),
        )

    else:
        stone = tex("Beast", "COLOR")
        normal = tex("BeastN", "NORMAL")
        detail = tex("FDetail", "LINEAR_COLOR")
        connect(coord, "", detail, "UVs")
        grit = "0.57*Grit-.324"
        scale = "float3(1.06,1.06,0)"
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
        raw = tex("Beast", "COLOR")
        raw.set_editor_property("mip_value_mode", u.TextureMipValueMode.TMVM_MIP_LEVEL)
        level = node("Constant")
        level.set_editor_property("r", 3.85)
        connect(level, "", raw, "Level")
        albedo = custom(
            "return lerp(C,Grain*(.94+.12*Relief)*Grade*(1+1.45*(Grit-.57)),%s);"
            % ("smoothstep(.06,.43,Wear)" if burn else "Wear"),
            dict(
                C=(albedo, ""),
                Grain=(raw, "RGB"),
                Grit=(detail, "B"),
                Relief=(vertex, "B"),
                Grade=(vertex, "R"),
                Wear=(vertex, "G"),
            ),
        )
        tangent = custom(
            "return normalize(lerp(A,float3((Fine.rg-.5)*.91,1),%s));"
            % ("smoothstep(.06,.43,Wear)" if burn else "Wear"),
            dict(A=(tangent, ""), Fine=(detail, "RGB"), Wear=(vertex, "G")),
        )

    if burn:
        position = node("TransformPosition")
        position.set_editor_property(
            "transform_source_type",
            u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
        )
        position.set_editor_property(
            "transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL
        )
        connect(node("WorldPosition"), "", position, "")
        albedo, tangent, rough = burn(
            node,
            custom,
            albedo,
            tangent,
            adjusted if name == "M_Site" else detail,
            joint if name == "M_Site" else None,
            position=position,
            leaning=part == "BurntLeaning",
        )
    elif name == "M_Site":
        rough = node("LinearInterpolate")
        connect(stone, "A", rough, "A")
        connect(flag, "A", rough, "B")
        connect(vertex, "G", rough, "Alpha")
        rough = (rough, "")
    else:
        rough = (stone, "A")
    if name == "M_Site" and part in ("Leaning", "BurntLeaning"):
        # The sill and (on the scorched version) dressed door blocks carry
        # their own joints in the mesh. Keep the wall atlas off those faces.
        inputs = dict(Wall=(albedo, ""), Fine=(adjusted, "RGB"), WallFace=(vertex, "A"))
        if burn:
            # Match the donor's 83 cm dressed-stone mineral layer. Vertex
            # red stores how much stone remains visible below the plume.
            ts["Well"] = required("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone")
            inputs.update(
                Mineral=(tex("Well", "COLOR"), "RGB"),
                Clear=(vertex, "R"),
                Across=(vertex, "G"),
                Height=(vertex, "B"),
            )
            dressed = """
            float pores = clamp(1.+6.2*(Fine.b-.57)+2.1*(Fine.g-.5), .42, 1.54);
            float3 bare = Mineral * float3(.22,.17,.124);
            float3 carbon = float3(.004,.0033,.0026);
            float2 block = float2(Across,Height);
            float2 edge = min(block,1.-block);
            // Only the front arrises of the fitted dressing blocks carry
            // spalls. The sill and recessed bed have no block coordinates.
            float rim = (1.-smoothstep(.01,.089,min(edge.x,edge.y))) * step(.001,Across+Height);
            float worn = smoothstep(.21,.52,(Mineral.g-.46)*1.93 + (pores-1.)*.42);
            float chip = rim*worn;
            float amount = saturate(.064+.97*Clear*Clear + .26*Clear + .15*(pores-1.));
            float3 dressed = lerp(carbon,bare,amount)*pores;
            dressed = lerp(dressed,bare*1.35,chip*.81);
            """
        else:
            dressed = """
            float grain = clamp(1. + 2.9*(Fine.b-.57) + 1.7*(Fine.g-.5),.59,1.24);
            float3 dressed = float3(.139,.114,.085) * grain;
            """
        albedo = custom(dressed + "return lerp(dressed, Wall, WallFace);", inputs)
        tangent = custom(
            "return normalize(lerp(float3(3.4*(Fine.rg-.5),1),Wall,WallFace));"
            if burn else "return normalize(lerp(float3(1.6*(Fine.rg-.5),1),Wall,WallFace));",
            dict(Wall=(tangent, ""), Fine=(adjusted, "RGB"), WallFace=(vertex, "A")),
        )
    for obj, pout, slot in [
        (tangent, "", "NORMAL"),
        (albedo, "", "BASE_COLOR"),
        (*rough, "ROUGHNESS"),
    ]:
        assert mel.connect_material_property(
            obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
        )
    if part == "BurntFloating" and name == "M_Site":
        # Dry char scatters very little of the sky on the fire platform.
        spec = node("LinearInterpolate")
        spec.set_editor_property("const_a", 0.5)
        spec.set_editor_property("const_b", 0.055)
        connect(vertex, "G", spec, "Alpha")
        assert mel.connect_material_property(spec, "", u.MaterialProperty.MP_SPECULAR)
    from sanctuary_snow import snow_pockets, trim_pockets

    settings = dict(response=weather.STONE, allow_snow=True)
    if name == "M_Site":
        settings["snow_override_weight"] = snow_pockets(
            custom, node, connect, stone, adjusted, mortar=joint, floor=floor
        )
    else:
        settings["snow_override_weight"] = trim_pockets(
            custom, node, (detail, "RGB"), (detail, "RGB"), (vertex, "B")
        )
    weather.compose_exterior(mat, settings)
    mel.recompile_material(mat)

    output = "M_" + part + name[2:]
    saved = fort.lib.promote_holtburg_material(mat, quarry.SHARED + output)
    if not saved or fort.lib.verify_material_shader_maps(saved):
        raise ValueError("Tower masonry failed to compile: " + output)
    fort.assets.save_loaded_asset(saved)
    return saved


def tower_textures():
    ts = {
        k: required(MASONS + "T_" + k)
        for k in ["Fsettled", "FFaceN", "walkB", "walkN", "FDetail", "Beast", "BeastN"]
    }
    ts["Mortar"] = required(quarry.SHARED + "T_WatchMortar")
    return ts


def import_burnt(source, art):
    burn = runpy.run_path(str(art / "burnt_study.py"))["finish"]
    ts = tower_textures()
    for part in ("BurntFloating", "BurntLeaning"):
        materials = {k: finish(ts, k, burn, part) for k in ("M_Site", "M_Panel")}
        quarry.import_one_group_e_mesh(
            "SM_" + part,
            (1.0, 0.19, 0.065, 0.032),
            0,
            materials,
            [],
            output=MASONS + "Site/",
            source=source,
        )


def import_leaning(source):
    from import_sanctuary_roofs import roof_material

    ts = tower_textures()
    materials = {k: finish(ts, k, None, "Leaning") for k in ("M_Site", "M_Panel")}
    materials["M_Stone"] = required(
        "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tower/M_Stone"
    )
    materials["M_Sward"] = roof_material(save=True)
    quarry.import_one_group_e_mesh(
        "SM_Leaning",
        (1.0, 0.15, 0.045, 0.023),
        0,
        materials,
        [],
        output=MASONS + "Site/",
        source=source,
    )


if __name__ == "__main__":
    import_burnt(
        base / "out/sanctuary/group4",
        base.parent / "mattekar-art-lab/source/assets/sanctuary-quarry-9978/group4",
    )
    import_leaning(base / "out/sanctuary/group4")
