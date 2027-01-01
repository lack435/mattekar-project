"""Import Group 2 C+D (0x03E2 fort rooms) trial textures & materials from group2/fort_stone.py.
Creates the five built masonry finishes. Earthen rooms and moss passages
retain their dungeon materials, including the shipped mural.
"""

import sys
from pathlib import Path
import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402
import material_weather_intent  # noqa: E402

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary

ROOT = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"
HILL = ROOT + "Site/Hilltop/"
FORT = ROOT + "Site/Fort/"
TEX_DIR = base / "out/sanctuary/replay/fort_stone"


def import_textures():
    if not assets.does_directory_exist(FORT):
        assets.make_directory(FORT)
    out = {}
    previous = ap.ROOT
    ap.ROOT = FORT
    try:
        for stem in ("T_FortWall", "T_FortFloor", "T_FortDado"):
            tc = ap.import_texture(
                TEX_DIR / f"{stem}.png",
                stem,
                False,
                u.TextureCompressionSettings.TC_BC7,
            )
            tc.set_editor_property("max_texture_size", 2048)
            assert assets.save_loaded_asset(tc, only_if_is_dirty=False)
            tn = ap.import_texture(
                TEX_DIR / f"{stem}N.png",
                f"{stem}N",
                True,
                u.TextureCompressionSettings.TC_NORMALMAP,
            )
            tn.set_editor_property("flip_green_channel", True)
            tn.set_editor_property("max_texture_size", 2048)
            assert assets.save_loaded_asset(tn, only_if_is_dirty=False)
            out[stem] = tc
            out[stem + "N"] = tn
    finally:
        ap.ROOT = previous
    out["T_BunkerCeil"] = u.load_asset(HILL + "T_BunkerCeil")
    out["T_BunkerCeilN"] = u.load_asset(HILL + "T_BunkerCeilN")
    out["T_FDetail"] = u.load_asset(ROOT + "T_FDetail")
    assert all(out.values()), [k for k, v in out.items() if not v]
    return out


def make_mat_builder(name):
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)
    # Use world-space geometric face basis (T_w, B_w, N_g) so smoothed corner vertex normals
    # on retail EnvCells never bend N dot L <= 0 next to close wall torches.
    mat.set_editor_property("tangent_space_normal", False)

    def node(kind):
        return mel.create_material_expression(mat, getattr(u, "MaterialExpression" + kind))

    def connect(src, out_pin, dest, in_pin):
        assert mel.connect_material_expressions(src, out_pin, dest, in_pin), f"{name}:{in_pin}"

    def tex(texture, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", texture)
        t.set_editor_property("sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind))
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

    def finalize(color_node, normal_node, rough_node, spec_node=None):
        pairs = [
            (color_node, "", "MP_BASE_COLOR"),
            (normal_node, "", "MP_NORMAL"),
            (rough_node, "", "MP_ROUGHNESS"),
        ]
        if spec_node is not None:
            pairs.append((spec_node, "", "MP_SPECULAR"))
        for o, ch, key in pairs:
            assert mel.connect_material_property(o, ch, getattr(u.MaterialProperty, key))
        material_weather_intent.exempt(mat, "interior")
        mel.recompile_material(mat)
        saved = lib.promote_holtburg_material(mat, FORT + name)
        assert saved, name
        assets.save_loaded_asset(saved)
        errors = lib.verify_material_shader_maps(saved)
        assert not errors, f"{FORT + name}: {errors}"
        return saved

    return mat, node, connect, tex, custom, finalize


def make_local_pos(node, connect, custom):
    """Return (local_pos_node, actor_pos_node) where local_pos is WP - ActorPositionWS
    transformed from World space into the EnvCell Actor's local space (aligned to room walls & exact local Z!)."""
    wp = (node("WorldPosition"), "")
    actp = (node("ActorPositionWS"), "")
    delta = custom("return WP - ActP;", dict(WP=wp, ActP=actp), u.CustomMaterialOutputType.CMOT_FLOAT3)
    xform = node("Transform")
    xform.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    xform.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    connect(delta, "", xform, "")
    return (xform, ""), wp, actp


# Only vertical 04DA faces in the three connected recess cells use this
# projection. The door face is shared by 19 and 1F, so both evaluate the
# same local coordinates even on its reverse. Atlas bounds and wear groups
# follow bake_floor_roundels_candidate. Preserve the hand-worn cuts.
RING_WALL_UV = """
    float3 faceNormal = abs(cross(ddx(LP), ddy(LP)));
    float height = LP.z + 2080.;
    float bed = min(height, 320.) / 80. + max(height - 320., 0.) / 75.;
    float along;
    if (height > 470.)
    {
        // Short upper reveal in 1E, one bed above the main chamber.
        bed = 6. + (height - 470.) / 50.;
        along = faceNormal.x > faceNormal.y
            ? (LP.y + 80.) * (10./730.) + (LP.x < -300. ? 0. : 13.)
            : (LP.x + 390.) * (3./200.) + (LP.y < 0. ? 10. : 23.);
    }
    else if (faceNormal.x > faceNormal.y)
    {
        // One complete stone returns into each 50 cm deep splayed jamb.
        along = LP.y < -79. && LP.x > 600. && LP.x < 880.
            ? (LP.y + 130.) / 50. + (LP.x < 740. ? 86. : 87.)
            : (LP.y + 80.) / 78. + (LP.x < 0. ? 61. : 18.);
    }
    else if (LP.y > 0.)
    {
        along = 43. + (LP.x + 390.) * (18./1380.);
    }
    else
    {
        // Keep a joint at either side of the recess, including above the
        // lintel. Follow the taper without shearing the horizontal beds.
        float halfWidth = 100. + clamp(height, 0., 320.) * (31./320.);
        float x = LP.x - 740.;
        along = x < -halfWidth ? 13. * (x + 1130.) / (1130. - halfWidth)
            : x > halfWidth ? 16. + 2. * (x - halfWidth) / (250. - halfWidth)
            : 13. + 1.5 * (x + halfWidth) / halfWidth;
    }
    float2 cell = clamp(float2(along, bed), 0., float2(87.9999, 6.9999));
    uint seed = (uint)floor(cell.x) + 101u * (uint)floor(cell.y) + 82u;
    seed = (seed ^ (seed >> 16)) * 0x45d9f3bu;
    seed = (seed ^ (seed >> 16)) * 0x45d9f3bu;
    seed ^= seed >> 16;
    const int carved[8] = {0, 2, 5, 7, 8, 10, 12, 15};
    const int worn[8] = {1, 3, 4, 6, 9, 11, 13, 14};
    const float xs[5] = {0., 68., 126., 198., 260.};
    const float ys[5] = {0., 62., 132., 190., 260.};
    int tile = seed % 6u == 0u ? worn[(seed >> 9) & 7] : carved[(seed >> 9) & 7];
    int col = tile % 4, row = tile / 4;
    float2 st = frac(cell);
    return float2(lerp(xs[col], xs[col+1], st.x), lerp(ys[row], ys[row+1], 1.-st.y)) / 260.;
"""


def build_fort_masonry_mat(ts, mat_name, with_dado=False, floor_primary=False, floor_scale_cm=260.0, ring_walls=False):
    """Build M_FortWall, M_FortHallWall (with lower 120 cm chequered slab dado), or M_FortFloorCeil."""
    mat, node, connect, tex, custom, finalize = make_mat_builder(mat_name)
    lp, wp, actp = make_local_pos(node, connect, custom)
    vn = (node("VertexNormalWS"), "")
    depth = (node("PixelDepth"), "")

    # Fort-local projected UVs on EVERY level (-520, -1040, -1560, -2080: exact 520 cm level spacing!).
    # Course 0 sits FLUSH on top of the 156 cm dado on every level (zero cut-off sliver course!).
    wall_uv = custom(
        """
        float3 fn = abs(normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0)));
        float h_flr = LP.z - 520.0 * floor((LP.z + 25.0) / 520.0);
        float2 p = fn.z > 0.72 ? LP.xy : (fn.x > fn.y ? float2(LP.y, -(h_flr - 156.0)) : float2(LP.x, -(h_flr - 156.0)));
        return p / 360.0;
        """,
        dict(LP=lp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    floor_uv = custom(
        f"""
        return LP.xy / {floor_scale_cm:.1f};
        """,
        dict(LP=lp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    dado_uv = custom(
        """
        float3 fn = abs(normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0)));
        float h_flr = LP.z - 520.0 * floor((LP.z + 25.0) / 520.0);
        float u_coord = (fn.x > fn.y ? LP.y : LP.x) + 33.0;
        return float2(u_coord / 520.0, -h_flr / 156.0);
        """,
        dict(LP=lp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    ceil_uv = custom(
        "return LP.xy / 440.0;",
        dict(LP=lp),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )
    fine_uv = custom("return Base * 6.75;", dict(Base=(wall_uv, "")), u.CustomMaterialOutputType.CMOT_FLOAT2)
    macro_uv = custom("return Base * 0.25 + float2(0.17, 0.41);", dict(Base=(wall_uv, "")), u.CustomMaterialOutputType.CMOT_FLOAT2)
    # Second incommensurate rotated macro weathering (~22 m period) breaks up repeat along 16 m halls (000F, 0003, 001C, 001F)!
    macro2_uv = custom(
        "return float2(Base.x * 0.14 - Base.y * 0.09, Base.x * 0.09 + Base.y * 0.14) + float2(0.37, 0.71);",
        dict(Base=(wall_uv, "")),
        u.CustomMaterialOutputType.CMOT_FLOAT2,
    )

    t_wall = tex(ts["T_FortWall"], "COLOR")
    t_wall_n = tex(ts["T_FortWallN"], "NORMAL")
    t_flr = tex(ts["T_FortFloor"], "COLOR")
    t_flr_n = tex(ts["T_FortFloorN"], "NORMAL")
    t_dado = tex(ts["T_FortDado"], "COLOR")
    t_dado_n = tex(ts["T_FortDadoN"], "NORMAL")
    t_ceil = tex(ts["T_BunkerCeil"], "COLOR")
    t_ceil_n = tex(ts["T_BunkerCeilN"], "NORMAL")
    t_fine = tex(ts["T_FDetail"], "LINEAR_COLOR")
    t_macro = tex(ts["T_FDetail"], "LINEAR_COLOR")
    t_macro2 = tex(ts["T_FDetail"], "LINEAR_COLOR")

    if ring_walls:
        # The atlas jumps at mortar. Take texture derivatives from the
        # continuous wall coordinates to keep the joints sharp at distance.
        ring_uv = custom(RING_WALL_UV, dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        dx = custom("return ddx(Base) * 1.16;", dict(Base=(wall_uv, "")), u.CustomMaterialOutputType.CMOT_FLOAT2)
        dy = custom("return ddy(Base) * 1.16;", dict(Base=(wall_uv, "")), u.CustomMaterialOutputType.CMOT_FLOAT2)
    for t in (t_wall, t_wall_n):
        if ring_walls:
            t.set_editor_property("mip_value_mode", u.TextureMipValueMode.TMVM_DERIVATIVE)
            connect(dx, "", t, "DDX(UVs)")
            connect(dy, "", t, "DDY(UVs)")
        connect(ring_uv if ring_walls else wall_uv, "", t, "UVs")
    for t in (t_flr, t_flr_n):
        connect(floor_uv, "", t, "UVs")
    for t in (t_dado, t_dado_n):
        connect(dado_uv, "", t, "UVs")
    for t in (t_ceil, t_ceil_n):
        connect(ceil_uv, "", t, "UVs")
    connect(fine_uv, "", t_fine, "UVs")
    connect(macro_uv, "", t_macro, "UVs")
    connect(macro2_uv, "", t_macro2, "UVs")

    dado_expr = (
        """
        float h_floor = LP.z - 520.0 * floor((LP.z + 25.0) / 520.0);
        float is_dado = (1.0 - smoothstep(154.0, 158.0, h_floor)) * smoothstep(-20.0, 2.0, h_floor);
        float top_seam = exp(-pow((h_floor - 156.0) / 1.8, 2.0));
        float base_plinth = (1.0 - smoothstep(0.0, 11.0, h_floor)) * smoothstep(-6.0, 1.0, h_floor);
        """
        if with_dado
        else """
        float h_floor = LP.z - 520.0 * floor((LP.z + 25.0) / 520.0);
        float is_dado = 0.0;
        float top_seam = 0.0;
        float base_plinth = (1.0 - smoothstep(0.0, 9.0, h_floor)) * smoothstep(-6.0, 1.0, h_floor);
        """
    )

    color = custom(
        f"""
        float3 gn = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
        gn *= (dot(gn, VN) < 0.0 ? -1.0 : 1.0);
        float is_floor = smoothstep(0.65, 0.78, gn.z);
        float is_ceil = smoothstep(-0.65, -0.78, gn.z);
        {dado_expr}
        float3 w_col = lerp(WallCol, DadoCol, is_dado) * (1.0 - 0.30 * top_seam) * (1.0 - 0.24 * base_plinth);
        // Subtle walked-line wear in corridors + macro weathering breakup across 16 m halls
        float walk_d = abs(LP.x - (-290.0));
        float edge_dust = smoothstep(38.0, 102.0, walk_d) * smoothstep(260.0, 120.0, walk_d);
        float walk_polish = (1.0 - smoothstep(0.0, 52.0, walk_d));
        float3 f_col = FlrCol * (1.0 + 0.045 * walk_polish - 0.14 * edge_dust);
        float3 col = lerp(w_col, f_col, is_floor);
        col = lerp(col, CeilCol, is_ceil);
        col = max(col, 0.012);
        col *= clamp(1.0 + 1.08 * (Fine.b - 0.57), 0.78, 1.24);
        col *= clamp(1.0 + 0.44 * (Macro.b - 0.57) + 0.38 * (Macro2.b - 0.57), 0.78, 1.22);
        // Subtle cool/warm mineral age drift across long walls (never reads as tiled repeat at 10-16 m!)
        float drift = clamp((Macro2.r - 0.50) * 0.18, -0.07, 0.07);
        col *= float3(1.0 + drift, 1.0, 1.0 - drift * 0.8);
        return max(col, 0.012);
        """,
        dict(
            WP=wp, LP=lp, VN=vn,
            WallCol=(t_wall, "RGB"), DadoCol=(t_dado, "RGB"), FlrCol=(t_flr, "RGB"), CeilCol=(t_ceil, "RGB"),
            Fine=(t_fine, "RGB"), Macro=(t_macro, "RGB"), Macro2=(t_macro2, "RGB"),
        ),
    )

    normal = custom(
        f"""
        float3 gn = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
        gn *= (dot(gn, VN) < 0.0 ? -1.0 : 1.0);
        float is_floor = smoothstep(0.65, 0.78, gn.z);
        float is_ceil = smoothstep(-0.65, -0.78, gn.z);
        {dado_expr}
        float3 n_ts = lerp(WallN, DadoN, is_dado);
        n_ts = lerp(n_ts, FlrN, is_floor);
        n_ts = lerp(n_ts, CeilN, is_ceil);
        // True orthonormal world tangent basis (zero stretching or woven-grid jitter at any yaw!)
        float3 tw = abs(gn.z) > 0.72 ? float3(1.0, 0.0, 0.0) : normalize(cross(float3(0.0, 0.0, 1.0), gn));
        float3 bw = abs(gn.z) > 0.72 ? float3(0.0, gn.z > 0.0 ? 1.0 : -1.0, 0.0) : cross(tw, gn);
        float3 q = n_ts * float3(1.52, 1.52, 1.0);
        q.xy += (Fine.rg - 0.5) * 1.50;
        q = normalize(q + float3(0.0, 0.0, 1.5 * smoothstep(900.0, 3000.0, D)));
        return normalize(q.x * tw + q.y * bw + q.z * gn);
        """,
        dict(
            WP=wp, LP=lp, VN=vn, D=depth,
            WallN=(t_wall_n, "RGB"), DadoN=(t_dado_n, "RGB"), FlrN=(t_flr_n, "RGB"), CeilN=(t_ceil_n, "RGB"),
            Fine=(t_fine, "RGB"),
        ),
    )

    rough = custom(
        f"""
        float3 gn = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
        gn *= (dot(gn, VN) < 0.0 ? -1.0 : 1.0);
        float is_floor = smoothstep(0.65, 0.78, gn.z);
        float is_ceil = smoothstep(-0.65, -0.78, gn.z);
        {dado_expr}
        float walk_polish = (1.0 - smoothstep(0.0, 52.0, abs(LP.x - (-290.0))));
        float r = lerp(WallR, DadoR, is_dado);
        r = lerp(r, FlrR - 0.05 * walk_polish, is_floor);
        r = lerp(r, CeilR, is_ceil);
        return clamp(r, 0.78, 0.98);
        """,
        dict(
            WP=wp, LP=lp, VN=vn,
            WallR=(t_wall, "A"), DadoR=(t_dado, "A"), FlrR=(t_flr, "A"), CeilR=(t_ceil, "A"),
        ),
        u.CustomMaterialOutputType.CMOT_FLOAT1,
    )
    return finalize(color, normal, rough)


def main_floor_rings_only():
    """Import user-approved 9/16 walked-worn floor rings (0x080004DA) as T_FortFloorRings{,N}
    and build M_FortFloorRings, leaving plain T_FortFloor & M_FortFloorCeil untouched!"""
    if not assets.does_directory_exist(FORT):
        assets.make_directory(FORT)
    ts = {}
    previous = ap.ROOT
    ap.ROOT = FORT
    try:
        rc = ap.import_texture(
            TEX_DIR / "T_FortFloorRoundels_Cand.png",
            "T_FortFloorRings",
            False,
            u.TextureCompressionSettings.TC_BC7,
        )
        rc.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(rc, only_if_is_dirty=False)
        rn = ap.import_texture(
            TEX_DIR / "T_FortFloorRoundels_CandN.png",
            "T_FortFloorRingsN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        rn.set_editor_property("flip_green_channel", True)
        rn.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(rn, only_if_is_dirty=False)
        ts["T_FortFloor"] = rc
        ts["T_FortFloorN"] = rn
    finally:
        ap.ROOT = previous
    for k in ("T_FortWall", "T_FortWallN", "T_FortDado", "T_FortDadoN"):
        ts[k] = u.load_asset(FORT + k)
    ts["T_BunkerCeil"] = u.load_asset(HILL + "T_BunkerCeil")
    ts["T_BunkerCeilN"] = u.load_asset(HILL + "T_BunkerCeilN")
    ts["T_FDetail"] = u.load_asset(ROOT + "T_FDetail")
    assert all(ts.values()), [k for k, v in ts.items() if not v]
    m_rings = build_fort_masonry_mat(ts, "M_FortFloorRings", with_dado=False, floor_primary=True)
    print("IMPORT_FORT_FLOOR_RINGS_OK", m_rings.get_path_name())


def main_floor_0671_trial_only():
    """Import 0x08000671 alternating pale/dark round-hollow checker floor TRIAL (NOT bound in C++ yet!)."""
    if not assets.does_directory_exist(FORT):
        assets.make_directory(FORT)
    ts = {}
    previous = ap.ROOT
    ap.ROOT = FORT
    try:
        rc = ap.import_texture(
            TEX_DIR / "T_FortFloor0671_Trial.png",
            "T_FortFloor0671_Trial",
            False,
            u.TextureCompressionSettings.TC_BC7,
        )
        rc.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(rc, only_if_is_dirty=False)
        rn = ap.import_texture(
            TEX_DIR / "T_FortFloor0671_TrialN.png",
            "T_FortFloor0671_TrialN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        rn.set_editor_property("flip_green_channel", True)
        rn.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(rn, only_if_is_dirty=False)
        ts["T_FortFloor"] = rc
        ts["T_FortFloorN"] = rn
    finally:
        ap.ROOT = previous
    for k in ("T_FortWall", "T_FortWallN", "T_FortDado", "T_FortDadoN"):
        ts[k] = u.load_asset(FORT + k)
    ts["T_BunkerCeil"] = u.load_asset(HILL + "T_BunkerCeil")
    ts["T_BunkerCeilN"] = u.load_asset(HILL + "T_BunkerCeilN")
    ts["T_FDetail"] = u.load_asset(ROOT + "T_FDetail")
    assert all(ts.values()), [k for k, v in ts.items() if not v]
    m_chk = build_fort_masonry_mat(ts, "M_FortFloor0671_Trial", with_dado=False, floor_primary=True, floor_scale_cm=640.0)
    print("IMPORT_FORT_0671_TRIAL_OK", m_chk.get_path_name())


def hidden_passage_materials():
    """Render the backs of the short passages' existing end walls."""
    ts = {}
    for suffix in ("", "N"):
        rings = u.load_asset(FORT + "T_FortFloorRings" + suffix)
        ts["T_FortWall" + suffix] = rings
        ts["T_FortFloor" + suffix] = rings
        ts["T_FortDado" + suffix] = u.load_asset(FORT + "T_FortDado" + suffix)
        ts["T_BunkerCeil" + suffix] = u.load_asset(HILL + "T_BunkerCeil" + suffix)
    ts["T_FDetail"] = u.load_asset(ROOT + "T_FDetail")
    assert all(ts.values()), [k for k, v in ts.items() if not v]
    ring_wall = build_fort_masonry_mat(ts, "M_FortRingWall", ring_walls=True)
    tools = u.AssetToolsHelpers.get_asset_tools()
    for parent_name, parent in (("FortWall", u.load_asset(FORT + "M_FortWall")), ("FortFloorRings", ring_wall)):
        name = "MI_" + parent_name + "Passage"
        path = FORT + name
        instance = (
            u.load_asset(path) if assets.does_asset_exist(path)
            else tools.create_asset(name, FORT.rstrip("/"), u.MaterialInstanceConstant,
                                    u.MaterialInstanceConstantFactoryNew())
        )
        assert parent and instance, path
        mel.set_material_instance_parent(instance, parent)
        overrides = instance.get_editor_property("base_property_overrides")
        overrides.set_editor_property("override_two_sided", True)
        overrides.set_editor_property("two_sided", True)
        instance.set_editor_property("base_property_overrides", overrides)
        mel.update_material_instance(instance)
        errors = lib.verify_material_shader_maps(instance)
        assert not errors, f"{path}: {errors}"
        assert assets.save_loaded_asset(instance, only_if_is_dirty=False)
        print("FORT_PASSAGE_OK", path)


def main():
    ts = import_textures()
    m1 = build_fort_masonry_mat(ts, "M_FortWall", with_dado=False, floor_primary=False)
    m2 = build_fort_masonry_mat(ts, "M_FortHallWall", with_dado=True, floor_primary=False)
    m3 = build_fort_masonry_mat(ts, "M_FortFloorCeil", with_dado=False, floor_primary=True)
    main_floor_rings_only()
    main_floor_0671_trial_only()
    hidden_passage_materials()
    print("IMPORT_FORT_STONE_OK", [m.get_path_name() for m in (m1, m2, m3)])


if __name__ == "__main__":
    main()
