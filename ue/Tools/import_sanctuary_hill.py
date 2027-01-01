"""Import the optional Hilltop trial from the paired group2/build.py output."""

import json
import sys
import unreal as u
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_roof_weather as weather  # noqa: E402

root = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
stock = root + "Site/Holtburg/"
site = root + "Site/Hilltop/"
d = base / "out/sanctuary/replay/hill"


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

    marks = tex("PierCuts", "LINEAR_COLOR")
    stone = tex("Fsettled", "COLOR")
    normal = tex("FFaceN", "NORMAL")
    grain = tex("FDetail", "LINEAR_COLOR")
    coarse = tex("FDetail", "LINEAR_COLOR")
    detail = tex("FDetail", "LINEAR_COLOR")
    connect(coord, "", detail, "UVs")
    bed = node("TextureCoordinate")
    for k in ("u_tiling", "v_tiling"):
        bed.set_editor_property(k, 0.146)
    connect(bed, "", coarse, "UVs")
    inputs = dict(
        Key=(vertex, "A"),
        Grade=(vertex, ""),
        UV=(node("TextureCoordinate"), ""),
        Cut=(marks, "RGB"),
        Fine=(detail, "RGB"),
        Cuts=(grain, "RGB"),
    )
    exterior = name == "M_HillSettled"
    if exterior:
        tips = tex("GuardianMoss", "COLOR")
        fibre = tex("GuardianMossNormal", "NORMAL")
        grit = tex("FDetail", "LINEAR_COLOR")
        scale = node("TextureCoordinate")
        scale.set_editor_property("u_tiling", 12.7)
        scale.set_editor_property("v_tiling", 18.4)
        for part in (tips, fibre, grit):
            connect(scale, "", part, "UVs")

        def weight(key):
            n = node("CollectionParameter")
            n.set_editor_property(
                "collection", u.load_asset(weather.RUNTIME + "/MPC_AcWorld")
            )
            n.set_editor_property("parameter_name", "Season" + key)
            return n

    else:
        carving = tex("Hounds", "LINEAR_COLOR")
        inputs["Hound"] = (carving, "RGB")
        inputs["Polish"] = (carving, "A")
        # Metric-matched limestone grain & pitting for hound frames and medallions
        # so slab and bodies share the exact grain scale of the hall wall behind them.
        wp_grain = custom(
            """
            float3 n = abs(Parameters.TangentToWorld[2]);
            float2 p = n.x > n.y ? WP.yz : WP.xz;
            return p / float2(184.0, 110.0);
            """,
            dict(WP=(node("WorldPosition"), "")),
        )
        wp_grain.set_editor_property(
            "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
        )
        wp_fine_uv = custom(
            "return Base * 3.47;",
            dict(Base=(wp_grain, "")),
        )
        wp_fine_uv.set_editor_property(
            "output_type", u.CustomMaterialOutputType.CMOT_FLOAT2
        )
        slab_cuts = tex("FDetail", "LINEAR_COLOR")
        slab_fine = tex("FDetail", "LINEAR_COLOR")
        connect(wp_grain, "", slab_cuts, "UVs")
        connect(wp_fine_uv, "", slab_fine, "UVs")
        inputs["SlabCuts"] = (slab_cuts, "RGB")
        inputs["SlabFine"] = (slab_fine, "RGB")

    common = """
    float seal=1-smoothstep(.01,.08,abs(Key-.50));
    float3 body=max((Stone+.04*(Stone-float3(.143,.123,.093)))*2*Grade,.012);
    body*=clamp(1+1.32*(Fine.b-.57),.72,1.32);
    float grit=clamp((Cuts.b-.57)*5.6+(Fine.b-.57)*1.8,-.39,.42);
    float3 rim=float3(.154,.128,.095)*Grade.r/.60*(1+grit*(.65+.45*Grade.b));
    body=lerp(body,rim*(.23+.80*Cut.b),seal);
    """
    if exterior:
        color = custom(
            common
            + """
        float lime=smoothstep(.157,.252,Stone.r)*smoothstep(.72,.85,StoneR);
        body*=1.+.56*lime*(1.-seal);
        // Only the dressed exterior blocks carry key zero. Retain their
        // linear luminance, drawing outlying hues toward hall limestone.
        float3 rock=float3(.162,.119,.083);
        float3 luma=float3(.2126,.7152,.0722);
        float3 target=rock*(dot(body,luma)/dot(rock,luma));
        float accent=smoothstep(1.215,1.25,Grade.r/max(.05,Grade.g));
        body=lerp(body,target,(.54-.13*accent)*(1.-smoothstep(.01,.06,Key)));
        float joint=1.-smoothstep(.012,.035,abs(Key-.12));
        float wear=clamp(1.+grit*.71+(Small.b-.57)*1.1,.5,1.51);
        float3 limebed=lerp(float3(.063,.049,.034),float3(.296,.258,.197),smoothstep(.12,.82,Grade.r+grit*.48));
        body=lerp(body,limebed*wear,joint);
        float grass=1.-smoothstep(.008,.023,abs(Key-.23));
        float soil=1.-smoothstep(.008,.023,abs(Key-.34));
        float pit=clamp(4.6*(Small.b-.57),-.26,.29);
        float3 mud=float3(.217,.166,.106)*(.48+.83*Grade.r+pit);
        float3 sod=lerp(Growth,dot(Growth,float3(.27,.59,.14)).xxx,.26);
        sod*=float3(.77,.95,.49)*clamp(.91+1.28*(Tips-.47)+pit,.38,1.68);
        float3 straw=lerp(float3(.046,.080,.015),float3(.241,.272,.063),Grade.r);
        straw=lerp(straw,float3(.192,.131,.069),Grade.b)*(.76+.30*Grade.g+pit);
        float3 plant=lerp(sod,straw,grass);
        plant*=lerp(float3(1,1,1),float3(1.19,1.18,.86),Spring);
        plant=lerp(plant,plant.g*float3(1.17,.77,.32),.67*Fall);
        plant=lerp(plant,plant.g*float3(.68,.65,.45),.53*Cold);
        float cover=smoothstep(.28,.71,Grade.g+.54*(Tips-.51)+pit*.51);
        return lerp(body,lerp(mud,plant,max(cover,grass)),max(grass,soil));
        """,
            dict(
                Stone=(stone, "RGB"),
                StoneR=(stone, "A"),
                Growth=(tips, "RGB"),
                Tips=(tips, "A"),
                Small=(grit, "RGB"),
                Spring=(weight("Spring"), ""),
                Fall=(weight("Autumn"), ""),
                Cold=(weight("Winter"), ""),
                **inputs,
            ),
        )
    else:
        color = custom(
            common
            + """
        // High wall roundel (Key ~ 0.72): wall's own stone colour, full-depth E2 hounds, light crevice dirt (~1/3 slab strength).
        float roundel = 1.0 - smoothstep(.02, .06, abs(Key - .72));
        float r_grit = clamp((SlabCuts.b - .57) * 5.2 + (SlabFine.b - .57) * 1.9, -.36, .38);
        float3 r_stone = float3(.138, .112, .083) * (Grade.r / .57) * (1.0 + r_grit * .72);
        float r_dirt = saturate((.90 - Hound.b) / .76);
        float3 r_dirty = r_stone * float3(.36, .32, .28);
        r_stone = lerp(r_stone * (1.0 + .08 * Polish), r_dirty, r_dirt * .42);
        body = lerp(body, r_stone, roundel);

        // E2 hound slab (Key ~ 0.88 frame, Key ~ 1.00 medallion):
        // Hall stone grain & pitting at exact wall scale via world-projected SlabCuts/SlabFine,
        // paler weathered limestone, worn smooth high points on heads/haunches/ribs,
        // brown-grey old dirt darkest tight against bodies and thinning into open background.
        float2 p = UV;
        float slab_grit = clamp((SlabCuts.b - .57) * 4.8 + (SlabFine.b - .57) * 2.1, -.34, .34);
        float pit = smoothstep(.18, .44, .57 - SlabFine.b) * smoothstep(.10, .38, .57 - SlabCuts.b);
        float tone = clamp(.96 + .72 * (Grade.r - .84) + .28 * (Coarse.b - .57) + slab_grit * .52, .62, 1.20);
        float patina = smoothstep(.28, .54, length(p - .5));
        float3 pale_stone = lerp(float3(.312, .289, .248), float3(.258, .228, .192), patina);
        float3 slab = pale_stone * tone * (1.0 - .22 * pit);

        // Medallion: brown-grey old dirt driven by Hound.b (uneven sunken ground + full dark tight
        // against bodies & under rope; pitted stone still reads through in widest open patches).
        float dirt = saturate((.90 - Hound.b) / .76);
        float3 dirty_col = float3(.048, .039, .030) * (0.82 + 0.36 * SlabCuts.b);
        float3 clean_col = float3(.298, .274, .234) * tone * (1.0 - .20 * pit * (1.0 - .55 * Polish));
        // Worn slightly paler/burnished high points on heads, haunches, ribs & worn rope crown.
        clean_col *= lerp(float3(1., 1., 1.), float3(1.08, 1.07, 1.04), Polish * .85);
        float3 inset = lerp(clean_col, dirty_col, dirt * .93);
        inset *= lerp(float3(1., 1., 1.), float3(.86, .77, .67), dirt * .40);
        slab = lerp(slab, inset, smoothstep(.94, .98, Key));
        return lerp(body, slab, smoothstep(.84, .87, Key));
        """,
            dict(Stone=(stone, "RGB"), Coarse=(coarse, "RGB"), **inputs),
        )
    normals = """
    float seal=1.-smoothstep(.01,.08,abs(Key-.50));
    float3 q=lerp(Nrm*float3(1.88,1.88,1),float3((Cuts.rg-.5)*(2.8+2.4*Grade.b),1),seal);
    q.xy+=(Fine.rg-.5)*1.75+(Cut.rg-.5)*1.78*seal;
    """
    if exterior:
        tangent = custom(
            normals
            + """
        float3 sod=float3(Fibres.xy*.63+(Small.rg-.5)*2.3,1);
        float soil=1-smoothstep(.29,.76,Grade.g);
        float3 bank=lerp(sod,float3((Small.rg-.5)*3.2,1),soil);
        q.xy+=(Cuts.rg-.5)*.83*(1-seal);
        q=lerp(q,float3((Small.rg-.5)*2.3+(Fine.rg-.5)*1.8,1),1.-smoothstep(.012,.035,abs(Key-.12)));
        q=lerp(q,bank,1.-smoothstep(.008,.023,abs(Key-.34)));
        q=lerp(q,float3(Fibres.xy*.32,1),1.-smoothstep(.008,.023,abs(Key-.23)));
        return normalize(q+float3(0,0,1.6*smoothstep(900,3000,D)));
        """,
            dict(
                Nrm=(normal, "RGB"),
                Fibres=(fibre, "RGB"),
                Small=(grit, "RGB"),
                D=(node("PixelDepth"), ""),
                **inputs,
            ),
        )
    else:
        tangent = custom(
            normals
            + """
        float2 wall_tooth = (SlabCuts.rg - .5) * 2.15 + (SlabFine.rg - .5) * 1.55;
        float roundel = 1.0 - smoothstep(.02, .06, abs(Key - .72));
        float2 relief = Hound.rg * 2.0 - 1.0;
        float3 r_nrm = float3(relief * 1.15 + wall_tooth * .62, sqrt(max(.04, 1.0 - dot(relief, relief))));
        q = lerp(q, r_nrm, roundel);

        // Frame: wall-scale stone grain & pitting (NOT plaster smooth!).
        q = lerp(q, float3(wall_tooth * .82, 1.0), smoothstep(.84, .87, Key));
        // Medallion: sculpted relief + wall-scale grain/pitting, softened slightly on worn high points.
        float grain_scale = lerp(.76, .42, Polish);
        float3 lip = float3(relief + wall_tooth * grain_scale, sqrt(max(.02, 1.0 - dot(relief, relief))));
        q = lerp(q, lip, smoothstep(.94, .98, Key));
        return normalize(q + float3(0, 0, 1.6 * smoothstep(900, 3000, D)));
        """,
            dict(Nrm=(normal, "RGB"), D=(node("PixelDepth"), ""), **inputs),
        )
    rough = (stone, "A")
    if not exterior:
        matte = custom(
            """
            float wear_rough = lerp(.88, .77, Polish);
            float r = lerp(Skin, .89, smoothstep(.84, .87, Key));
            return lerp(r, wear_rough, smoothstep(.94, .98, Key));
            """,
            dict(Skin=(stone, "A"), Key=(vertex, "A"), Polish=inputs["Polish"]),
        )
        matte.set_editor_property(
            "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1
        )
        rough = (matte, "")
    for o, channel, key in (
        (color, "", "MP_BASE_COLOR"),
        (tangent, "", "MP_NORMAL"),
        (*rough, "MP_ROUGHNESS"),
    ):
        assert mel.connect_material_property(
            o, channel, getattr(u.MaterialProperty, key)
        )
    if exterior:
        from sanctuary_snow import snow_pockets

        pockets = snow_pockets(custom, node, connect, stone, detail, carving=(vertex, marks))
        weather.compose_exterior(
            mat, dict(response=weather.STONE, allow_snow=True, snow_override_weight=pockets)
        )
    else:
        import material_weather_intent

        material_weather_intent.exempt(mat, "interior")
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, site + name)
    assert out
    assets.save_loaded_asset(out)
    return out


def block(part, mat, levels, *, exterior=False):
    part = "hill_" + part
    for i in range(len(levels)):
        source = d / "site" / (part + str(i) + ".json")
        v, t = json.loads(source.read_text())
        path = site + "SM_" + part if i == 0 else root + "Site/Temp/SM_" + part + str(i)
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
            mesh.set_editor_property("allow_cpu_access", exterior)
        else:
            assert editor.set_lod_from_static_mesh(mesh, i, obj, 0, True) == i
            assets.delete_asset(path)

    if len(levels) > 1:
        assert editor.set_lod_screen_sizes(mesh, levels)
    if part == "hill_upper" or part.endswith("_spalled") or part == "hill_spalled":
        # Inward-facing upper room shell and thin single-sided exterior relief skins
        # share walls with the solid cutbase; their non-watertight Mesh Distance Fields
        # bloat across corners and self-occlude Lumen GI.
        settings = editor.get_lod_build_settings(mesh, 0)
        settings.distance_field_resolution_scale = 0.0
        editor.set_lod_build_settings(mesh, 0, settings)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    print("SITE_READY", part)


def shrine_entrances():
    settled = u.load_asset(site + "M_HillSettled")
    stone = u.load_asset(stock + "M_HoltburgStone")
    assert settled and stone
    levels = [1.0, 0.48, 0.22, 0.10]
    for name in ("east", "lower", "middle", "upper_west"):
        block(name + "_cutbase", settled, levels, exterior=True)
        block(name + "_spalled", stone, levels)


def hill_variants_1d13_5318():
    settled = u.load_asset(site + "M_HillSettled")
    stone = u.load_asset(stock + "M_HoltburgStone")
    assert settled and stone
    levels = [1.0, 0.48, 0.22, 0.10]
    for name in ("1d13", "5318"):
        block(name + "_cutbase", settled, levels, exterior=True)
        block(name + "_spalled", stone, levels)


def import_hounds():
    import authored_prop_materials as ap

    previous = ap.ROOT
    try:
        ap.ROOT = site
        texture = ap.import_texture(
            d / "site/T_Hounds.png", "T_Hounds", True, u.TextureCompressionSettings.TC_BC7
        )
        texture.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(texture, only_if_is_dirty=False)
        return texture
    finally:
        ap.ROOT = previous


def shaft_finish(ts):
    """World-projected Sanctuary room stone for hilltop stair shaft env-cells
    (0x03F40001 / 0x03F40002 / 0x03F40004) under ac.SanctuaryTrial: matched directly to the
    clean room stone beside them (M_HoltburgRoom / M_HillInset) using only mipped Fsettled,
    FFaceN and FDetail textures -- zero procedural noise or screen-space bump."""
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(kind):
        return mel.create_material_expression(
            mat, getattr(u, "MaterialExpression" + kind)
        )

    def connect(src, out, dest, arg):
        assert mel.connect_material_expressions(src, out, dest, arg), arg

    def tex(key, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", ts[key])
        t.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return t

    def custom(code, inputs, out_type=u.CustomMaterialOutputType.CMOT_FLOAT3):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", out_type)
        c.set_editor_property("code", code)
        for k, (n, s) in inputs.items():
            connect(n, s, c, k)
        return c

    wp = (node("WorldPosition"), "")
    base_uv = custom(
        """
        float3 fn = abs(normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0)));
        float2 p = fn.z > 0.72 ? WP.xy : (fn.x > fn.y ? float2(WP.y, -WP.z) : float2(WP.x, -WP.z));
        return p / float2(184.0, 110.0);
        """,
        dict(WP=wp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    fine_uv = custom(
        "return Base * 3.47;",
        dict(Base=(base_uv, "")),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    stone = tex("Fsettled", "COLOR")
    normal = tex("FFaceN", "NORMAL")
    fine = tex("FDetail", "LINEAR_COLOR")
    for t in (stone, normal):
        connect(base_uv, "", t, "UVs")
    connect(fine_uv, "", fine, "UVs")

    color = custom(
        """
        // Match the clean room stone (M_HoltburgRoom / M_HillInset) beside the shaft and jambs.
        float3 grade = float3(.485, .465, .440);
        float3 raw = max((Stone + .04 * (Stone - float3(.143, .123, .093))) * 2.0 * grade, .012);
        float luma = dot(raw, float3(.2126, .7152, .0722));
        float3 body = lerp(raw, luma * float3(1.06, 0.99, 0.89), 0.35);
        body *= clamp(1.0 + 1.25 * (Fine.b - .57), .74, 1.28);
        return max(body, 0.010);
        """,
        dict(Stone=(stone, "RGB"), Fine=(fine, "RGB")),
    )
    tangent = custom(
        """
        float3 q = Nrm * float3(1.88, 1.88, 1.0);
        q.xy += (Fine.rg - .5) * 1.75;
        return normalize(q + float3(0, 0, 1.6 * smoothstep(900, 3000, D)));
        """,
        dict(Nrm=(normal, "RGB"), Fine=(fine, "RGB"), D=(node("PixelDepth"), "")),
    )
    rough = custom(
        "return max(Skin, 0.88);",
        dict(Skin=(stone, "A")),
        u.CustomMaterialOutputType.CMOT_FLOAT1,
    )
    for o, channel, key in (
        (color, "", "MP_BASE_COLOR"),
        (tangent, "", "MP_NORMAL"),
        (rough, "", "MP_ROUGHNESS"),
    ):
        assert mel.connect_material_property(
            o, channel, getattr(u.MaterialProperty, key)
        )
    import material_weather_intent

    material_weather_intent.exempt(mat, "interior")
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, site + "M_HillShaft")
    assert out
    assets.save_loaded_asset(out)
    return out


def steps_finish(ts):
    """World-projected irregular Sanctuary flagstone for Hilltop fitted stair treads and risers
    (0x020003C4 / 0x010011C4) under ac.SanctuaryTrial: matched directly to the clean room
    stone right beside them, matte with face-correct projection, subtle worn step nosing, and
    only mipped textures (zero procedural noise or screen-space bump). Composes exterior
    weather stage because 0x020003C4 is a placed Setup."""
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(kind):
        return mel.create_material_expression(
            mat, getattr(u, "MaterialExpression" + kind)
        )

    def connect(src, out, dest, arg):
        assert mel.connect_material_expressions(src, out, dest, arg), arg

    def tex(key, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", ts[key])
        t.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return t

    def custom(code, inputs, out_type=u.CustomMaterialOutputType.CMOT_FLOAT3):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", out_type)
        c.set_editor_property("code", code)
        for k, (n, s) in inputs.items():
            connect(n, s, c, k)
        return c

    wp = (node("WorldPosition"), "")
    # Use the true geometric face normal (cross(ddx(WP), ddy(WP))) so horizontal treads always
    # project top-down (WP.xy) and vertical risers project front-on, with zero corner stretch.
    base_uv = custom(
        """
        float3 fn = abs(normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0)));
        float2 p = fn.z > 0.55 ? WP.xy : (fn.x > fn.y ? float2(WP.y, -WP.z) : float2(WP.x, -WP.z));
        return p / float2(142.0, 92.0) + float2(0.17, 0.31);
        """,
        dict(WP=wp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    fine_uv = custom(
        "return Base * 3.47;",
        dict(Base=(base_uv, "")),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    stone = tex("Fsettled", "COLOR")
    normal = tex("FFaceN", "NORMAL")
    fine = tex("FDetail", "LINEAR_COLOR")
    for t in (stone, normal):
        connect(base_uv, "", t, "UVs")
    connect(fine_uv, "", fine, "UVs")

    color = custom(
        """
        float3 fn = abs(normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0)));
        float3 vn = abs(Parameters.TangentToWorld[2]);
        float is_tread = smoothstep(0.45, 0.65, fn.z);
        // Subtle worn front nosing along step edges (shading only, no geometry change).
        float nosing = smoothstep(0.06, 0.32, abs(fn.z - vn.z));
        float3 grade = lerp(float3(.465, .445, .420), float3(.500, .480, .450), is_tread);
        float3 raw = max((Stone + .04 * (Stone - float3(.143, .123, .093))) * 2.0 * grade, .012);
        // Keep room stone's warm brown-grey limestone tone with no wine-red/plum outliers.
        float luma = dot(raw, float3(.2126, .7152, .0722));
        float3 body = lerp(raw, luma * float3(1.06, 0.99, 0.89), 0.55);
        body *= clamp(1.0 + 1.25 * (Fine.b - .57), .74, 1.28);
        body *= lerp(1.0, 1.07, nosing);
        return max(body, 0.010);
        """,
        dict(WP=wp, Stone=(stone, "RGB"), Fine=(fine, "RGB")),
    )
    tangent = custom(
        """
        float3 fn = abs(normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0)));
        float3 vn = abs(Parameters.TangentToWorld[2]);
        float nosing = smoothstep(0.06, 0.32, abs(fn.z - vn.z));
        float wear = lerp(1.0, 0.82, nosing);
        float3 q = Nrm * float3(1.88 * wear, 1.88 * wear, 1.0);
        q.xy += (Fine.rg - .5) * (1.75 * wear);
        return normalize(q + float3(0, 0, 1.6 * smoothstep(900, 3000, D)));
        """,
        dict(WP=wp, Nrm=(normal, "RGB"), Fine=(fine, "RGB"), D=(node("PixelDepth"), "")),
    )
    rough = custom(
        "return max(Skin, 0.90);",
        dict(Skin=(stone, "A")),
        u.CustomMaterialOutputType.CMOT_FLOAT1,
    )
    for o, channel, key in (
        (color, "", "MP_BASE_COLOR"),
        (tangent, "", "MP_NORMAL"),
        (rough, "", "MP_ROUGHNESS"),
    ):
        assert mel.connect_material_property(
            o, channel, getattr(u.MaterialProperty, key)
        )
    weather.compose_exterior(mat, dict(response=weather.STONE, allow_snow=True))
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, site + "M_HillSteps")
    assert out
    assets.save_loaded_asset(out)
    return out


def bunker_finish(ts):
    """World-projected coursed straight-jointed ancient Sanctuary masonry for 424E bunker rooms:
    - M_BunkerRoom (0x08000232 walls/piers): 4.00x4.00 m tile aligned to Z=-80..-480 cm so
      courses start and end cleanly at floor and ceiling with zero thin slivers, plus subtle
      mipped macro tonal drift from T_FDetail so long walls never show an obvious 4 m repeat.
    - M_BunkerCeil (0x080006BE ceilings): 4.40x4.40 m larger structural stone slabs.
    Uses only hardware-mipped textures; zero procedural grit, zero screen-space bump,
    zero InteriorCellAmbient emissive fill (ADR 0041)."""
    import authored_prop_materials as ap
    import material_weather_intent

    bunker_dir = base / "out/sanctuary/group2/bunker"
    previous = ap.ROOT
    try:
        ap.ROOT = site

        def imp_pair(stem):
            tc = ap.import_texture(
                bunker_dir / f"{stem}.png",
                stem,
                False,
                u.TextureCompressionSettings.TC_BC7,
            )
            tc.set_editor_property("max_texture_size", 2048)
            assert assets.save_loaded_asset(tc, only_if_is_dirty=False)
            tn = ap.import_texture(
                bunker_dir / f"{stem}N.png",
                f"{stem}N",
                True,
                u.TextureCompressionSettings.TC_NORMALMAP,
            )
            tn.set_editor_property("flip_green_channel", True)
            tn.set_editor_property("max_texture_size", 2048)
            assert assets.save_loaded_asset(tn, only_if_is_dirty=False)
            return tc, tn

        wall_col, wall_nrm = imp_pair("T_BunkerStone")
        ceil_col, ceil_nrm = imp_pair("T_BunkerCeil")
    finally:
        ap.ROOT = previous

    def build_mat(mat_name, t_col, t_nrm, uv_code, fine_mult):
        mat = u.new_object(u.Material)
        mat.set_editor_property("used_with_instanced_static_meshes", True)
        # Retail 050E envcells are single 15 m quads with 45-deg smoothed corner vertex normals,
        # which bend N dot L <= 0 right next to a close wall torch (black curved terminator patch).
        # Output world-space normals from the true flat geometric face basis (T_w, B_w, N_g) instead!
        mat.set_editor_property("tangent_space_normal", False)

        def node(kind):
            return mel.create_material_expression(
                mat, getattr(u, "MaterialExpression" + kind)
            )

        def connect(src, out, dest, arg):
            assert mel.connect_material_expressions(src, out, dest, arg), arg

        def tex(texture, kind):
            t = node("TextureSample")
            t.set_editor_property("texture", texture)
            t.set_editor_property(
                "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
            )
            return t

        def custom(code, inputs, out_type=u.CustomMaterialOutputType.CMOT_FLOAT3):
            c = node("Custom")
            params = []
            for key in inputs:
                item = u.CustomInput()
                item.set_editor_property("input_name", key)
                params.append(item)
            c.set_editor_property("inputs", params)
            c.set_editor_property("output_type", out_type)
            c.set_editor_property("code", code)
            for k, (n, s) in inputs.items():
                connect(n, s, c, k)
            return c

        wp = (node("WorldPosition"), "")
        base_uv = custom(uv_code, dict(WP=wp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        fine_uv = custom(
            f"return Base * {fine_mult:.2f};",
            dict(Base=(base_uv, "")),
            u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        # Subtle hardware-mipped macro weathering (13-16 m period) breaks up repeat on 15 m walls!
        macro_uv = custom(
            "return Base * 0.27 + float2(0.13, 0.37);",
            dict(Base=(base_uv, "")),
            u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        stone = tex(t_col, "COLOR")
        normal = tex(t_nrm, "NORMAL")
        fine = tex(ts["FDetail"], "LINEAR_COLOR")
        macro = tex(ts["FDetail"], "LINEAR_COLOR")
        for t in (stone, normal):
            connect(base_uv, "", t, "UVs")
        connect(fine_uv, "", fine, "UVs")
        connect(macro_uv, "", macro, "UVs")

        color = custom(
            """
            float3 body = max(Stone, 0.012);
            body *= clamp(1.0 + 1.15 * (Fine.b - .57), .76, 1.26);
            body *= clamp(1.0 + 0.42 * (Macro.b - .57), .86, 1.14);
            return max(body, 0.012);
            """,
            dict(Stone=(stone, "RGB"), Fine=(fine, "RGB"), Macro=(macro, "RGB")),
        )
        vn = (node("VertexNormalWS"), "")
        tangent = custom(
            """
            float3 gn = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
            gn *= (dot(gn, VN) < 0.0 ? -1.0 : 1.0);
            float3 ag = abs(gn);
            float3 tw_axis = ag.z > 0.72 ? float3(1.0, 0.0, 0.0) : (ag.x > ag.y ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0));
            float3 bw_axis = ag.z > 0.72 ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, -1.0);
            // Fix only the ~45-deg diagonal wall case (e.g. E4D00103) so axis-aligned bunkers (A8E0, 482E) stay bit-identical.
            bool bDiag = (ag.z <= 0.72) && (abs(ag.x - ag.y) < 0.18);
            float3 tw_diag = normalize(cross(float3(0.0, 0.0, 1.0), gn));
            float3 bw_diag = cross(tw_diag, gn);
            float3 tw = bDiag ? tw_diag : tw_axis;
            float3 bw = bDiag ? bw_diag : bw_axis;
            float3 q = Nrm * float3(1.55, 1.55, 1.0);
            q.xy += (Fine.rg - .5) * 1.65;
            q = normalize(q + float3(0, 0, 1.5 * smoothstep(900, 3000, D)));
            return normalize(q.x * tw + q.y * bw + q.z * gn);
            """,
            dict(Nrm=(normal, "RGB"), Fine=(fine, "RGB"), D=(node("PixelDepth"), ""), WP=wp, VN=vn),
        )
        rough = custom(
            "return max(Skin, 0.89);",
            dict(Skin=(stone, "A")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        for o, channel, key in (
            (color, "", "MP_BASE_COLOR"),
            (tangent, "", "MP_NORMAL"),
            (rough, "", "MP_ROUGHNESS"),
        ):
            assert mel.connect_material_property(
                o, channel, getattr(u.MaterialProperty, key)
            )
        material_weather_intent.exempt(mat, "interior")
        mel.recompile_material(mat)
        out = lib.promote_holtburg_material(mat, site + mat_name)
        assert out
        assets.save_loaded_asset(out)
        return out

    wall_uv = """
        float3 g = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
        float3 fn = abs(g);
        float2 dt = normalize(float2(-g.y, g.x) + float2(1e-6, 0.0));
        dt = (dt.x < 0.0) ? -dt : dt;
        float2 wall_p = (abs(fn.x - fn.y) < 0.18)
            ? float2(dot(WP.xy, dt), -WP.z - 80.0)
            : (fn.x > fn.y ? float2(WP.y, -WP.z - 80.0) : float2(WP.x, -WP.z - 80.0));
        float2 p = fn.z > 0.72 ? WP.xy : wall_p;
        return p / 400.0;
        """
    ceil_uv = """
        float3 g = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
        float3 fn = abs(g);
        float2 dt = normalize(float2(-g.y, g.x) + float2(1e-6, 0.0));
        dt = (dt.x < 0.0) ? -dt : dt;
        float2 wall_p = (abs(fn.x - fn.y) < 0.18)
            ? float2(dot(WP.xy, dt), -WP.z - 80.0)
            : (fn.x > fn.y ? float2(WP.y, -WP.z - 80.0) : float2(WP.x, -WP.z - 80.0));
        float2 p = fn.z > 0.72 ? WP.xy : wall_p;
        return p / 440.0;
        """
    m_wall = build_mat("M_BunkerRoom", wall_col, wall_nrm, wall_uv, 7.50)
    m_ceil = build_mat("M_BunkerCeil", ceil_col, ceil_nrm, ceil_uv, 8.25)
    return m_wall, m_ceil


def main():
    ts = {k: u.load_asset(root + "T_" + k) for k in ["Fsettled", "FFaceN", "FDetail"]}
    ts["PierCuts"] = u.load_asset(stock + "T_PierCuts")
    for k in ["GuardianMoss", "GuardianMossNormal"]:
        ts[k] = u.load_asset(
            "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Guardian/T_" + k
        )
    assert all(ts.values())
    stone = finish(ts, "M_HillSettled", 3.47)
    block("cutbase", stone, [1.0, 0.48, 0.22, 0.10], exterior=True)
    block("spalled", u.load_asset(stock + "M_HoltburgStone"), [1.0, 0.48, 0.22, 0.10])
    ts["Hounds"] = import_hounds()
    room_mat = finish(ts, "M_HillInset", 3.47)
    shaft_finish(ts)
    steps_finish(ts)
    bunker_finish(ts)
    block("upper", u.load_asset(stock + "M_HoltburgRoom"), [1.0, 0.98, 0.695, 0.424])
    block("inner", room_mat, [1.0, 0.987, 0.711, 0.448])
    block("fresco", room_mat, [1.0, 0.987, 0.711, 0.448])
    carving = finish(ts, "M_HillHounds", 3.47)
    block("hounds", carving, [1.0, 0.987, 0.711, 0.448])


if __name__ == "__main__":
    main()
