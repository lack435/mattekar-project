"""Import Full Group E Sanctuary Quarry Assets (6b2bee0b) + Shared LaidStone / Mortar / Vine Materials:
  - Shared Materials under Site/Shared/ (ALL exterior materials compose weather via authored_roof_weather
    and refresh all 4 SurfaceTiers -> passes SurfaceResponse pre-push gate!):
      * M_SanctuaryLaidStone (untouched single Hilltop stones RGBA + FDetail mineral speckle @ 3.47x = 1.577 rep/m)
      * M_SanctuaryMortar (world/object-aligned crisp rough sandy Hilltop mortar + normal)
      * M_SanctuaryVine (two-sided matte dark olive-forest ivy leaves & woody stems for fallen pier 0200024C)
      * Reuses already-saved M_SanctuaryCarvedRock & M_SanctuaryMoss!
  - Group E Static Meshes under Site/Holtburg/ (AcAncientSanctuary::TrialRoot), 4 LODs + exact simple collision:
      * E3 Pillars: SM_pillar_0412 (02000412), SM_pillar_0411 (02000411), SM_pillar_0413 (02000413), SM_pillar_0415 (02000415)
      * E4 Broken Walls: SM_ruin_041A (0200041A), SM_ruin_041C (0200041C), SM_ruin_0421 (02000421)
      * E2 Tripod Crown: SM_crown_0395 (02000395)
      * E5 Arwic Piers: SM_pier_024B (0200024B), SM_pier_024C (0200024C)
"""
from __future__ import annotations
import sys
from pathlib import Path
import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402
import authored_roof_weather as weather  # noqa: E402
import collision_lod  # noqa: E402
import import_sanctuary_sentinel as iss  # noqa: E402
from sanctuary_grade import check_render_grade  # noqa: E402

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)

HOLT = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Holtburg/"
SHARED = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Shared/"
HILLTOP = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/"
SRC = base / "out/sanctuary/replay/group_e"

GROUP_E_MESHES = [
    # (mesh_name, screen_sizes_lod0_to_3, hull_count, has_vine)
    ("SM_pillar_0412", (1.0, 0.34, 0.14, 0.05), 4, False),
    ("SM_pillar_0411", (1.0, 0.34, 0.14, 0.05), 4, False),
    ("SM_pillar_0413", (1.0, 0.34, 0.14, 0.05), 4, False),
    ("SM_pillar_0415", (1.0, 0.34, 0.14, 0.05), 4, False),
    ("SM_pillar_0415_alt", (1.0, 0.34, 0.14, 0.05), 4, False),
    ("SM_ruin_041A",   (1.0, 0.16, 0.082, 0.04), 4, False),
    ("SM_ruin_041A_alt",   (1.0, 0.16, 0.082, 0.04), 4, False),
    ("SM_ruin_041C",   (1.0, 0.16, 0.082, 0.04), 6, False),
    ("SM_ruin_041C_alt",   (1.0, 0.16, 0.082, 0.04), 6, False),
    ("SM_ruin_0421",   (1.0, 0.18, 0.082, 0.04), 6, False),
    ("SM_crown_0395",  (1.0, 0.22, 0.115, 0.052), 12, False),
    ("SM_holt_pedestal", (1.0, 0.115, 0.082, 0.05), 0, False),
    ("SM_holt_pillar", (1.0, 0.82, 0.52, 0.30), 0, False),
    ("SM_holt_short",  (1.0, 0.27, 0.15), 0, False),
    ("SM_holt_tall",   (1.0, 0.54, 0.33, 0.17), 0, False),
    ("SM_pier_024B",   (1.0, 0.36, 0.15, 0.06, 0.039), 4, False),
    ("SM_pier_024C",   (1.0, 0.36, 0.15, 0.06, 0.039), 6, True),
]


def import_group_e_textures():
    if not assets.does_directory_exist(SHARED):
        assets.make_directory(SHARED)
    out = {}
    prev = ap.ROOT
    ap.ROOT = SHARED
    try:
        specs = [
            # Laid stone atlas is 4096x4096 RGBA (RGB=BaseColor sRGB, A=Roughness linear -> BC7 preserves RGBA!)
            ("T_SanctuaryLaidStone", "T_SanctuaryLaidStone.png", False, u.TextureCompressionSettings.TC_BC7, False, 4096),
            ("T_SanctuaryLaidStoneN", "T_SanctuaryLaidStoneN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True, 4096),
            ("T_SanctuaryStoneKitN", "T_SanctuaryStoneKitN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True, 4096),
            ("T_SanctuaryStoneKitAO", "T_SanctuaryStoneKitAO.png", True, u.TextureCompressionSettings.TC_GRAYSCALE, False, 4096),
            ("T_SanctuaryMortar", "T_SanctuaryMortar.png", False, u.TextureCompressionSettings.TC_BC7, False, 2048),
            ("T_SanctuaryMortarN", "T_SanctuaryMortarN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True, 2048),
            ("T_SanctuaryIvyLeaf", "T_SanctuaryIvyLeaf.png", False, u.TextureCompressionSettings.TC_BC7, False, 512),
            ("T_SanctuaryIvyLeafN", "T_SanctuaryIvyLeafN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, False, 512),
        ]
        for name, fname, is_lin, comp, flip_g, max_sz in specs:
            tex = ap.import_texture(SRC / fname, name, is_lin, comp)
            tex.set_editor_property("max_texture_size", max_sz)
            if comp == u.TextureCompressionSettings.TC_NORMALMAP:
                tex.set_editor_property("flip_green_channel", flip_g)
            assert assets.save_loaded_asset(tex, only_if_is_dirty=False), name
            out[name] = tex
    finally:
        ap.ROOT = prev
    # Reuse existing T_FDetail from Hilltop (or Site/) for exact M_HillSettled mineral speckle match!
    for cand in (
        "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/T_FDetail",
        HILLTOP + "T_FDetail",
        "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/T_FDetail",
    ):
        if assets.does_asset_exist(cand):
            out["T_FDetail"] = assets.load_asset(cand)
            break
    assert "T_FDetail" in out, "Could not locate T_FDetail in UE Content!"
    return out


def build_laid_stone_material(ts):
    """M_SanctuaryLaidStone (Verdict 21db5d5e):
      - UV0: Shared 4K Baked Stone Kit Atlas (T_SanctuaryStoneKitN + T_SanctuaryStoneKitAO) carrying
        400k+ sculpted swells, wandering 0.5-3 cm worn arrises, angular chips, chisel marks & stepped breaks!
      - UV1: Untouched single Hilltop stone tile (T_SanctuaryLaidStone + N) with exact M_HillSettled
        settled-hue pull (lerp 54% toward neutral Hilltop rock float3(0.162, 0.119, 0.083))!
      - Instance-space triplanar T_FDetail (43 cm Fine + 150 cm Cuts) -> crisp locked Hilltop grain in
        BOTH sun AND shade at 1.5 m!
      - VertexColor.A (frac_mask) layers rougher Rock B relief (T_SanctuaryCarvedRockFineN) onto broken
        rock fracture faces!"""
    t_rock_fn = assets.load_asset(SHARED + "T_SanctuaryCarvedRockFineN")

    def build(node, connect, tex, custom):
        uv0 = node("TextureCoordinate")
        uv0.set_editor_property("coordinate_index", 0)
        uv1 = node("TextureCoordinate")
        uv1.set_editor_property("coordinate_index", 1)
        vc = node("VertexColor")

        wp = node("WorldPosition")
        lp_n = node("TransformPosition")
        lp_n.set_editor_property("transform_source_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        lp_n.set_editor_property("transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        connect(wp, "", lp_n, "")
        lp = (lp_n, "")

        vn_w = node("VertexNormalWS")
        ln_n = node("Transform")
        ln_n.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        ln_n.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        connect(vn_w, "", ln_n, "")
        ln = (ln_n, "")

        # Triplanar world-metric UV for T_FDetail Fine (43 cm/tile) & Cuts (150 cm/tile), matching M_HillSettled!
        uv_f = custom(
            "float3 an = abs(LN);\n"
            "float2 p = an.z > 0.72 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz);\n"
            "return p / 43.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        uv_c = custom(
            "float3 an = abs(LN);\n"
            "float2 p = an.z > 0.72 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz);\n"
            "return p / 150.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        uv_rk = custom(
            "float3 an = abs(LN);\n"
            "float2 p = an.z > 0.72 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz);\n"
            "return p / 95.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )

        # UV0: Shared 4K baked stone kit Normal + AO
        t_kn = tex(ts["T_SanctuaryStoneKitN"], "NORMAL")
        connect(uv0, "", t_kn, "UVs")
        t_kao = tex(ts["T_SanctuaryStoneKitAO"], "LINEAR_GRAYSCALE")
        connect(uv0, "", t_kao, "UVs")

        # UV1: Untouched single Hilltop stone tile
        t_col = tex(ts["T_SanctuaryLaidStone"], "COLOR")
        connect(uv1, "", t_col, "UVs")
        t_nrm = tex(ts["T_SanctuaryLaidStoneN"], "NORMAL")
        connect(uv1, "", t_nrm, "UVs")

        # Crisp locked Hilltop mineral grain (T_FDetail) + Rock B fine relief on broken fracture faces!
        t_fine = tex(ts["T_FDetail"], "LINEAR_COLOR")
        connect(uv_f[0], "", t_fine, "UVs")
        t_cuts = tex(ts["T_FDetail"], "LINEAR_COLOR")
        connect(uv_c[0], "", t_cuts, "UVs")
        t_rfn = tex(t_rock_fn, "NORMAL") if t_rock_fn else tex(ts["T_SanctuaryLaidStoneN"], "NORMAL")
        connect(uv_rk[0], "", t_rfn, "UVs")

        col = custom(
            "float3 body = max((Col + 0.04 * (Col - float3(0.143, 0.123, 0.093))), 0.012);\n"
            "body *= clamp(1.0 + 1.40 * (Fine.b - 0.57) + 0.48 * (Cuts.b - 0.57), 0.68, 1.36);\n"
            "float lime = smoothstep(0.157, 0.252, Col.r) * smoothstep(0.72, 0.85, A);\n"
            "body *= 1.0 + 0.56 * lime;\n"
            "float3 rock = float3(0.162, 0.119, 0.083);\n"
            "float3 luma = float3(0.2126, 0.7152, 0.0722);\n"
            "float3 target = rock * (dot(body, luma) / max(1e-5, dot(rock, luma)));\n"
            "body = lerp(body, target, 0.54);\n"
            "// Baked 4K stone kit AO (crevices, chips & fracture hollows darker; worn faces clean!)\n"
            "float ao_m = lerp(0.56, 1.06, saturate((KitAO - 0.30) / 0.70));\n"
            "// Slightly darker/rougher tone on broken-rock fracture faces (FracMask = VC.A)\n"
            "float fr_m = lerp(1.0, 0.88 + 0.16 * (Fine.b - 0.5), saturate(Frac));\n"
            "return max(body * ao_m * fr_m, 0.012);",
            dict(Col=(t_col, "RGB"), A=(t_col, "A"), Fine=(t_fine, "RGB"), Cuts=(t_cuts, "RGB"),
                 KitAO=(t_kao, "R"), Frac=(vc, "A")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        nrm = custom(
            "// UDN-blend 4K baked stone kit tangent normal + Hilltop stone detail + Rock B on fractures!\n"
            "float3 q = float3(KitN.xy * 1.05 + Nrm.xy * 0.72, max(0.20, KitN.z));\n"
            "q.xy += (Fine.rg - 0.5) * 1.08 + (Cuts.rg - 0.5) * 0.62;\n"
            "q.xy += RockFN.xy * (0.95 * saturate(Frac));\n"
            "return normalize(q + float3(0.0, 0.0, 1.5 * smoothstep(900.0, 3000.0, D)));",
            dict(KitN=(t_kn, "RGB"), Nrm=(t_nrm, "RGB"), Fine=(t_fine, "RGB"), Cuts=(t_cuts, "RGB"),
                 RockFN=(t_rfn, "RGB"), Frac=(vc, "A"), D=(node("PixelDepth"), "")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        rgh = custom(
            "return clamp(A, 0.88, 0.97);",
            dict(A=(t_col, "A")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        spec = custom("return 0.16;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        return col, nrm, rgh, spec, None

    return iss.save_shared_material("M_SanctuaryLaidStone", weather.STONE, build, tangent_space=True)


def build_mortar_material(ts):
    """M_SanctuaryMortar (Verdicts c6fb1e7a + 0abd1cc9): Rough, weathered, earthy grey-brown mortar
    darker than pale corner stones + organic mossy joint base layer (T_SanctuaryMoss/N/H at 35 cm/tile,
    matching M_SanctuaryMoss!) driven by VertexColor.G (0=bare mortar, 1=mossy joint)."""
    t_rfn_a = assets.load_asset(SHARED + "T_SanctuaryCarvedRockFineN")
    t_mc_a  = assets.load_asset(SHARED + "T_SanctuaryMoss")
    t_mn_a  = assets.load_asset(SHARED + "T_SanctuaryMossN")
    t_mh_a  = assets.load_asset(SHARED + "T_SanctuaryMossH")

    def build(node, connect, tex, custom):
        wp = node("WorldPosition")
        lp_n = node("TransformPosition")
        lp_n.set_editor_property("transform_source_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        lp_n.set_editor_property("transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        connect(wp, "", lp_n, "")
        lp = (lp_n, "")

        vn_w = node("VertexNormalWS")
        ln_n = node("Transform")
        ln_n.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        ln_n.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        connect(vn_w, "", ln_n, "")
        ln = (ln_n, "")

        uv_x = custom("return float2(LP.y, LP.z) / 38.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_y = custom("return float2(LP.x, LP.z) / 38.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_z = custom("return float2(LP.x, LP.y) / 38.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)

        fx = tex(ts["T_FDetail"], "LINEAR_COLOR"); connect(uv_x[0], "", fx, "UVs")
        fy = tex(ts["T_FDetail"], "LINEAR_COLOR"); connect(uv_y[0], "", fy, "UVs")
        fz = tex(ts["T_FDetail"], "LINEAR_COLOR"); connect(uv_z[0], "", fz, "UVs")

        uv_cx = custom("return float2(LP.y, LP.z) / 95.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_cy = custom("return float2(LP.x, LP.z) / 95.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_cz = custom("return float2(LP.x, LP.y) / 95.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        cx = tex(t_rfn_a, "NORMAL") if t_rfn_a else tex(ts["T_FDetail"], "LINEAR_COLOR")
        cy = tex(t_rfn_a, "NORMAL") if t_rfn_a else tex(ts["T_FDetail"], "LINEAR_COLOR")
        cz = tex(t_rfn_a, "NORMAL") if t_rfn_a else tex(ts["T_FDetail"], "LINEAR_COLOR")
        connect(uv_cx[0], "", cx, "UVs"); connect(uv_cy[0], "", cy, "UVs"); connect(uv_cz[0], "", cz, "UVs")

        # Shared T_SanctuaryMoss / N / H at 35 cm/tile for the base mossy joint layer (0abd1cc9)!
        uv_m = custom(
            "float3 an = abs(LN);\n"
            "return (an.z > 0.72 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz)) / 35.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        t_mc = tex(t_mc_a, "COLOR"); connect(uv_m[0], "", t_mc, "UVs")
        t_mn = tex(t_mn_a, "NORMAL"); connect(uv_m[0], "", t_mn, "UVs")
        t_mh = tex(t_mh_a, "LINEAR_GRAYSCALE"); connect(uv_m[0], "", t_mh, "UVs")

        vc = node("VertexColor")
        col = custom(
            "float3 n = normalize(LN);\n"
            "float3 w = pow(abs(n), 4.0) + 1e-5; w /= (w.x + w.y + w.z);\n"
            "float3 f_s = FX * w.x + FY * w.y + FZ * w.z;\n"
            "float3 c_s = CX * w.x + CY * w.y + CZ * w.z;\n"
            "float grit = clamp((f_s.b - 0.56) * 2.8 + (c_s.x + c_s.y) * 0.45, -0.42, 0.42);\n"
            "float3 arwic_dk = float3(0.042, 0.036, 0.028); float3 arwic_lt = float3(0.118, 0.104, 0.084);\n"
            "float3 hill_dk  = float3(0.095, 0.086, 0.072); float3 hill_lt  = float3(0.225, 0.208, 0.178);\n"
            "float3 dark_bed  = lerp(arwic_dk, hill_dk, saturate(VCR));\n"
            "float3 earth_bed = lerp(arwic_lt, hill_lt, saturate(VCR));\n"
            "float3 mort = lerp(dark_bed, earth_bed, smoothstep(-0.35, 0.40, grit + 0.08));\n"
            "mort = max(mort * clamp(1.0 + grit * 0.55, 0.55, 1.32), 0.015);\n"
            "// Base mossy joint layer driven by VCG (0=bare, 1=mossy joint), feathered organically by MossH!\n"
            "// Verdict b95cb05e: deeper forest-olive green (~18% darker, less yellow than lime in full sun; shared by 024B & 024C)\n"
            "float mw = smoothstep(0.18, 0.56, VCG + (MH - 0.5) * 0.55) * step(0.04, VCG);\n"
            "float3 mcol = max(MC * float3(0.82, 1.02, 0.92) * lerp(0.76, 1.12, saturate(MH)), 0.008);\n"
            "return lerp(mort, mcol, mw);",
            dict(LN=ln, FX=(fx, "RGB"), FY=(fy, "RGB"), FZ=(fz, "RGB"),
                 CX=(cx, "RGB"), CY=(cy, "RGB"), CZ=(cz, "RGB"),
                 VCR=(vc, "R"), VCG=(vc, "G"), MC=(t_mc, "RGB"), MH=(t_mh, "R")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        local_n = custom(
            "float3 n = normalize(LN);\n"
            "float3 w = pow(abs(n), 4.0) + 1e-5; w /= (w.x + w.y + w.z);\n"
            "float2 gx = (FX.rg - 0.5) * 2.2 + CX.xy * 1.4;\n"
            "float2 gy = (FY.rg - 0.5) * 2.2 + CY.xy * 1.4;\n"
            "float2 gz = (FZ.rg - 0.5) * 2.2 + CZ.xy * 1.4;\n"
            "float3 dn = float3(0.0, gx.x, gx.y) * w.x + float3(gy.x, 0.0, gy.y) * w.y + float3(gz.x, gz.y, 0.0) * w.z;\n"
            "float mw = smoothstep(0.26, 0.72, VCG + (MH - 0.5) * 0.65);\n"
            "float3 mn = float3(0.0, MN.x, MN.y) * w.x + float3(MN.x, 0.0, MN.y) * w.y + float3(MN.x, MN.y, 0.0) * w.z;\n"
            "dn = lerp(dn, mn * 0.85, mw);\n"
            "dn -= n * dot(dn, n);\n"
            "return normalize(n + dn);",
            dict(LN=ln, FX=(fx, "RGB"), FY=(fy, "RGB"), FZ=(fz, "RGB"),
                 CX=(cx, "RGB"), CY=(cy, "RGB"), CZ=(cz, "RGB"),
                 VCG=(vc, "G"), MN=(t_mn, "RGB"), MH=(t_mh, "R")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        normal_w = node("Transform")
        normal_w.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        normal_w.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(local_n[0], "", normal_w, "")

        rgh = custom("return 0.97;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom(
            "float mw = smoothstep(0.26, 0.72, VCG + (MH - 0.5) * 0.65);\n"
            "return lerp(0.10, 0.02, mw);",
            dict(VCG=(vc, "G"), MH=(t_mh, "R")), u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        return col, (normal_w, ""), rgh, spec, None

    return iss.save_shared_material("M_SanctuaryMortar", weather.STONE, build, tangent_space=False)


def build_vine_material(ts):
    """M_SanctuaryVine (Verdict fb73cac5): Two-sided ALPHA-MASKED botanical 5-lobed English ivy leaf cards
    (T_SanctuaryIvyLeaf RGBA + T_SanctuaryIvyLeafN) & thin dark woody hanging stems for Fallen Pier 0200024C:
      - VertexColor.R < 0.5: opaque woody stem & side runners (OpacityMask = 1.0)
      - VertexColor.R >= 0.5: alpha-masked 5-lobed ivy leaf card (OpacityMask = IvyCol.A, clip 0.5),
        varied darker aged forest-olive tones via VertexColor.G (including older dark leaves!)."""
    t_ivy_c = ts.get("T_SanctuaryIvyLeaf") or assets.load_asset(SHARED + "T_SanctuaryIvyLeaf")
    t_ivy_n = ts.get("T_SanctuaryIvyLeafN") or assets.load_asset(SHARED + "T_SanctuaryIvyLeafN")
    assert t_ivy_c and t_ivy_n, "Missing T_SanctuaryIvyLeaf / T_SanctuaryIvyLeafN!"

    def build(node, connect, tex, custom):
        vc = node("VertexColor")
        uv = node("TextureCoordinate")
        t_c = tex(t_ivy_c, "COLOR"); connect(uv, "", t_c, "UVs")
        t_n = tex(t_ivy_n, "NORMAL"); connect(uv, "", t_n, "UVs")
        col = custom(
            "float is_leaf = step(0.5, VCR);\n"
            "float3 stem = float3(0.036, 0.028, 0.017) * lerp(0.75, 1.15, saturate(VCG));\n"
            "// Verdict 70d523ba: slightly lighter & yellower natural sunlit English ivy curtain with older dark leaves mixed in\n"
            "float3 tint = lerp(float3(0.68, 0.76, 0.54), float3(1.24, 1.32, 0.94), saturate(VCG));\n"
            "float3 leaf = max(IvyC * tint, 0.005);\n"
            "return lerp(stem, leaf, is_leaf);",
            dict(VCR=(vc, "R"), VCG=(vc, "G"), IvyC=(t_c, "RGB")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        nrm = custom(
            "float is_leaf = step(0.5, VCR);\n"
            "float3 q = lerp(float3(0.0, 0.0, 1.0), float3(IvyN.xy * 1.15, max(0.35, IvyN.z)), is_leaf);\n"
            "return normalize(q);",
            dict(VCR=(vc, "R"), IvyN=(t_n, "RGB")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        rgh = custom("return lerp(0.88, 0.62, step(0.5, VCR));", dict(VCR=(vc, "R")), u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom("return lerp(0.06, 0.22, step(0.5, VCR));", dict(VCR=(vc, "R")), u.CustomMaterialOutputType.CMOT_FLOAT1)
        mask = custom(
            "return lerp(1.0, IvyA, step(0.5, VCR));",
            dict(VCR=(vc, "R"), IvyA=(t_c, "A")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        return col, nrm, rgh, spec, mask

    return iss.save_shared_material(
        "M_SanctuaryVine", weather.STONE, build,
        blend_mode=u.BlendMode.BLEND_MASKED, two_sided=True, tangent_space=True,
    )


def import_one_group_e_mesh(mesh_name: str, screen_sizes, hull_count: int, mat_map: dict, fallback_mats: list, *, output=HOLT, source=SRC):
    if not assets.does_directory_exist(output):
        assets.make_directory(output)
    tmp_dir = output + "Temp/"
    if not assets.does_directory_exist(tmp_dir):
        assets.make_directory(tmp_dir)

    # The updated fragments have their own output directory. The original
    # replay folder still supplies the sculpted boss used by the arch recipe.
    if mesh_name == "SM_crown_0395" or mesh_name.startswith("SM_holt_"):
        source = base / "out/sanctuary/moss/fbx"
    elif mesh_name.startswith(("SM_pillar_", "SM_ruin_")):
        source = base / "out/sanctuary/fragments/fbx"
    for level in range(len(screen_sizes)):
        path = source / f"{mesh_name}_LOD{level}.fbx"
        if not path.is_file():
            raise FileNotFoundError(path)
    if assets.does_asset_exist(output + mesh_name):
        assets.delete_asset(output + mesh_name)
    mesh = iss.import_fbx_mesh(source / f"{mesh_name}_LOD0.fbx", output, mesh_name)

    # Build slot-name -> LOD0 slot index map so every LOD's sections bind to the exact right slot!
    static_mats = mesh.get_editor_property("static_materials")
    slot_by_name = {}
    for si, sm in enumerate(static_mats):
        sname = str(sm.material_slot_name)
        slot_by_name[sname] = si
        chosen = mat_map.get(sname)
        if chosen is None:
            for k, v in mat_map.items():
                if k in sname:
                    chosen = v
                    break
        if chosen is None:
            if not fallback_mats:
                raise ValueError(f"{mesh_name} has no material for {sname}")
            chosen = fallback_mats[min(si, len(fallback_mats) - 1)]
        mesh.set_material(si, chosen)

    for lod_i in range(1, len(screen_sizes)):
        lod_m = iss.import_fbx_mesh(source / f"{mesh_name}_LOD{lod_i}.fbx", tmp_dir, f"{mesh_name}_tmp_{lod_i}")
        # Match materials before copying the LOD. Otherwise UE appends the
        # temporary mesh's default grid slots to the permanent asset.
        lod_mats = [str(sm.material_slot_name) for sm in lod_m.get_editor_property("static_materials")]
        for index, name in enumerate(lod_mats):
            lod_m.set_material(index, mesh.get_material(slot_by_name[name]))
        lod_sec_names = []
        for section in range(lod_m.get_num_sections(0)):
            index = editor.get_lod_material_slot(lod_m, 0, section)
            if index < 0:
                raise ValueError(f"{mesh_name} LOD{lod_i} unmapped section {section}")
            lod_sec_names.append(lod_mats[index])
        got = editor.set_lod_from_static_mesh(mesh, lod_i, lod_m, 0, True)
        assert got == lod_i, (mesh_name, lod_i, got)
        for sec, sname in enumerate(lod_sec_names):
            target_slot = slot_by_name[sname]
            editor.set_lod_material_slot(mesh, target_slot, lod_i, sec)
        assets.delete_asset(tmp_dir + f"{mesh_name}_tmp_{lod_i}")

    assert editor.set_lod_screen_sizes(mesh, [float(s) for s in screen_sizes]), mesh_name
    for lv in range(mesh.get_num_lods()):
        bs = editor.get_lod_build_settings(mesh, lv)
        bs.use_full_precision_u_vs = True
        editor.set_lod_build_settings(mesh, lv, bs)
        for sec in range(mesh.get_num_sections(lv)):
            slot_idx = editor.get_lod_material_slot(mesh, lv, sec)
            sname = str(static_mats[slot_idx].material_slot_name) if slot_idx < len(static_mats) else ""
            # Only the shallow strip against the shaft. The solid wall,
            # spike and walking surface keep their own cast shadows.
            if mesh_name == "SM_Lighthouse" and sname == "BraidRelief":
                editor.enable_section_cast_shadow(mesh, False, lv, sec)
            elif "Moss" in sname and hasattr(editor, "enable_section_cast_shadow"):
                editor.enable_section_cast_shadow(mesh, False, lv, sec)

    editor.remove_collisions(mesh)
    mesh.set_editor_property("allow_cpu_access", True)
    mesh.set_editor_property("lod_for_collision", min(2, mesh.get_num_lods() - 1))
    collision_lod.apply(mesh)
    mesh.set_editor_property("generate_mesh_distance_field", True)

    if len(mesh.get_editor_property("static_materials")) != len(slot_by_name):
        raise ValueError(f"{mesh_name} LOD import added unexpected material slots")
    check_render_grade(mesh)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False), f"Save failed: {mesh_name}"
    lods_tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    secs = [
        [editor.get_lod_material_slot(mesh, i, s) for s in range(mesh.get_num_sections(i))]
        for i in range(mesh.get_num_lods())
    ]
    print(f"GROUP_E_IMPORTED {mesh_name}: lods_tris={lods_tris} secs={secs} screens={list(screen_sizes)}", flush=True)
    return mesh


def build_arwic_stone_material():
    return build_quarry_material("M_SanctuaryArwicStone")


def build_quarry_material(master):
    """Project the shared quarry grain and moss in the local frame of each piece."""
    masons = SHARED.split("Site/")[0]
    def build(node, connect, tex, custom):
        wp = node("WorldPosition")
        lp_n = node("TransformPosition")
        lp_n.set_editor_property("transform_source_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        lp_n.set_editor_property("transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        connect(wp, "", lp_n, "")
        lp = (lp_n, "")

        vn_w = node("VertexNormalWS")
        ln_n = node("Transform")
        ln_n.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        ln_n.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        connect(vn_w, "", ln_n, "")
        ln = (ln_n, "")

        vc = node("VertexColor")

        def project(texture, kind, frequency):
            crust = texture.startswith("Platform")
            folder = masons + "Site/Stairs/T_" if crust else SHARED + "T_Sanctuary"
            sample = assets.load_asset(folder + texture)
            if not sample:
                raise ValueError(f"Missing quarry texture {texture}")
            outputs = {}
            for axis, pair in zip("XYZ", ("yz", "xz", "xy")):
                coord = f"LP.{pair} * {frequency / 100.0:.6f}"
                # The lower part of the platform texture has a painted grass verge.
                # Reflect the projection in the clean band. Growth comes from MossH.
                code = f"return {coord};"
                if master == "M_FineSandstone" and axis in "XY":
                    # Carry the same grain around both sides of a connector.
                    code = "return float2((abs(LP.x)-abs(LP.y))*.83,LP.z)*.018;"
                if crust:
                    code = (f"float2 p = {coord}; float t = frac((p.y + .17) / .74); "
                            "return float2(p.x, .408 - .37 * (1 - abs(2*t - 1)));")
                uv = custom(
                    code,
                    dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2,
                )
                tap = tex(sample, kind)
                tap.set_editor_property("sampler_source", u.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
                connect(uv[0], "", tap, "UVs")
                outputs["Tap" + axis] = (tap, "RGB" if kind != "LINEAR_GRAYSCALE" else "R")

            weights = """
                float3 N0 = normalize(PlaneNormal);
                float3 weights = pow(abs(N0), 4.0);
                weights /= dot(weights, float3(1, 1, 1));
            """
            if kind == "NORMAL":
                return custom(
                    weights + """
                    float3 delta = weights.x * float3(0, TapX.xy)
                                 + weights.y * float3(TapY.x, 0, TapY.y)
                                 + weights.z * float3(TapZ.xy, 0);
                    return delta - N0 * dot(delta, N0);
                    """, dict(PlaneNormal=ln, **outputs),
                )
            return custom(
                weights + "return TapX * weights.x + TapY * weights.y + TapZ * weights.z;",
                dict(PlaneNormal=ln, **outputs),
                u.CustomMaterialOutputType.CMOT_FLOAT1 if kind == "LINEAR_GRAYSCALE"
                else u.CustomMaterialOutputType.CMOT_FLOAT3,
            )

        moss = custom(
            "return saturate((Amount + 0.87 * HeightMask - 0.87) * 3.7);",
            dict(Amount=(vc, "A"), HeightMask=project("MossH", "LINEAR_GRAYSCALE", 1.06)),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        plant = project("MossN", "NORMAL", 1.06)
        if master == "M_SanctuaryFragment":
            coord = node("TextureCoordinate")
            face_color = tex(assets.load_asset(masons + "T_Fsettled"), "COLOR")
            face_normal = tex(assets.load_asset(masons + "T_FFaceN"), "NORMAL")
            connect(coord, "", face_color, "UVs")
            connect(coord, "", face_normal, "UVs")
            surface = (face_color, "RGB")
            world = node("Transform")
            world.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
            world.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            connect(face_normal, "RGB", world, "")
            local = node("Transform")
            local.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
            local.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
            connect(world, "", local, "")
            relief = custom("return normalize(N) - normalize(BaseN);", dict(N=(local, ""), BaseN=ln))
        elif master == "M_SanctuaryBreak":
            surface = project("PlatformLimestone", "COLOR", 0.98)
            relief = project("PlatformLimestoneN", "NORMAL", 0.98)
        elif master in ("M_SanctuaryArwicStone", "M_FineSandstone"):
            surface = project("CarvedRock", "COLOR", 0.68)
            relief = custom(
                "return Planes * 0.22 + Fine * 0.68;",
                dict(Planes=project("CarvedRockPlanesN", "NORMAL", 0.68),
                     Fine=project("CarvedRockFineN", "NORMAL", 0.68)),
            )
        else:
            raise ValueError(master)
        if master == "M_FineSandstone":
            color = custom(
                """float grain = clamp(1.0 + 2.2 * (dot(Stone,float3(.28,.59,.13))-.135), .73, 1.29);
                   float course = abs(frac((P.z + 5.*Stone.r)/142.) - .5);
                   // Only the torch brackets carry joint dirt in alpha. Keep the
                   // connectors and their faint course marks as authored.
                   float bed = .88+.12*smoothstep(.005,.019,course);
                   float soil = saturate(Dirt * (1.05 + .65 * (grain-1.)));
                   return float3(.188,.157,.122)*grain*lerp(bed, 1.-soil, step(.01,Dirt));""",
                dict(P=lp, Stone=surface, Dirt=(vc, "A")),
            )
            local_n = custom("return normalize(normalize(PlaneNormal) + .425*Relief);",
                             dict(PlaneNormal=ln, Relief=relief))
        else:
            factor = 1.83 if master == "M_SanctuaryArwicStone" else 2.0
            color = custom(
                f"return lerp(Stone * Pigment * {factor}, Growth, Coverage);",
                dict(Stone=surface, Pigment=(vc, ""), Growth=project("Moss", "COLOR", 1.06), Coverage=moss),
            )
            local_n = custom(
                "return normalize(normalize(PlaneNormal) + lerp(Relief, Plant * 0.69, Coverage));",
                dict(PlaneNormal=ln, Relief=relief, Plant=plant, Coverage=moss),
            )
        normal_w = node("Transform")
        normal_w.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        normal_w.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(local_n[0], "", normal_w, "")

        rough = custom("return 0.92;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom("return 0.24;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        if master == "M_SanctuaryFragment":
            from sanctuary_snow import snow_pockets

            grit = tex(assets.load_asset(masons + "T_FDetail"), "LINEAR_COLOR")
            detail = node("TextureCoordinate")
            for axis in ("u_tiling", "v_tiling"):
                detail.set_editor_property(axis, 8.58)
            connect(detail, "", grit, "UVs")
            pockets = snow_pockets(custom, node, connect, face_color, grit)
            return color, (normal_w, ""), rough, spec, None, pockets
        return color, (normal_w, ""), rough, spec, None

    return iss.save_shared_material(master, weather.STONE, build, tangent_space=False)


def build_hilltop_mossy_material():
    """M_SanctuaryHilltopMossy (Verdict adf951e3):
      - Exact bit-for-bit clone of locked M_HillSettled exterior wall stone (T_Fsettled, T_FFaceN, T_FDetail)
        when VertexColor.A (Key) < 0.25 -> ZERO change to locked M_HillSettled, exact quarry match!
      - When VertexColor.A (Key) > 0.60: broken rock fracture mode at EXACT wall stone brightness (same
        linear Hilltop albedo & Grade!) with rough angular Rock B fracture normals (T_SanctuaryCarvedRockPlanesN
        + FineN) -> ZERO pale smooth clay breaks!
      - UV2.x drives seamless base-layer moss creep (T_SanctuaryMoss / N / H at 35 cm/tile, identical to
        Pier 024B!) for dark green plinth foot tongues, shoulder creep, and broken top rim creep!"""
    MASONS = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"
    t_fs_a  = assets.load_asset(MASONS + "T_Fsettled")
    t_fn_a  = assets.load_asset(MASONS + "T_FFaceN")
    t_fd_a  = assets.load_asset(MASONS + "T_FDetail")
    t_rcol_a = assets.load_asset(SHARED + "T_SanctuaryCarvedRock")
    t_pln_a  = assets.load_asset(SHARED + "T_SanctuaryCarvedRockPlanesN")
    t_rfn_a  = assets.load_asset(SHARED + "T_SanctuaryCarvedRockFineN")
    t_mc_a   = assets.load_asset(SHARED + "T_SanctuaryMoss")
    t_mn_a   = assets.load_asset(SHARED + "T_SanctuaryMossN")
    t_mh_a   = assets.load_asset(SHARED + "T_SanctuaryMossH")
    assert t_fs_a and t_fn_a and t_fd_a and t_rcol_a and t_mc_a and t_mn_a and t_mh_a, "Missing Hilltop, Rock or Moss textures!"

    def build(node, connect, tex, custom):
        uv0 = node("TextureCoordinate"); uv0.set_editor_property("coordinate_index", 0)
        uv2 = node("TextureCoordinate"); uv2.set_editor_property("coordinate_index", 2)
        uv_fine = node("TextureCoordinate"); uv_fine.set_editor_property("coordinate_index", 0)
        uv_fine.set_editor_property("u_tiling", 3.47); uv_fine.set_editor_property("v_tiling", 3.47)
        vc = node("VertexColor")

        wp = node("WorldPosition")
        lp_n = node("TransformPosition")
        lp_n.set_editor_property("transform_source_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        lp_n.set_editor_property("transform_type", u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        connect(wp, "", lp_n, "")
        lp = (lp_n, "")

        vn_w = node("VertexNormalWS")
        ln_n = node("Transform")
        ln_n.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        ln_n.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        connect(vn_w, "", ln_n, "")
        ln = (ln_n, "")

        t_stone = tex(t_fs_a, "COLOR"); connect(uv0, "", t_stone, "UVs")
        t_nrm   = tex(t_fn_a, "NORMAL"); connect(uv0, "", t_nrm, "UVs")
        t_cuts  = tex(t_fd_a, "LINEAR_COLOR"); connect(uv0, "", t_cuts, "UVs")
        t_fine  = tex(t_fd_a, "LINEAR_COLOR"); connect(uv_fine, "", t_fine, "UVs")

        # Instance-space triplanar for broken rock fracture relief (Key=0.80 frozen 0412; Key=0.95 coarse 1-2 cm rubble!)
        uv_rk = custom(
            "float3 an = abs(LN);\n"
            "return (an.z > 0.60 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz)) / 85.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        t_rpln = tex(t_pln_a, "NORMAL"); connect(uv_rk[0], "", t_rpln, "UVs")
        t_rfin = tex(t_rfn_a, "NORMAL"); connect(uv_rk[0], "", t_rfin, "UVs")

        # Coarse 1-2 cm Rock B v2 grain for broken rubble slopes (36 cm/tile -> crisp grain at 1.5 m!)
        uv_rub = custom(
            "float3 an = abs(LN);\n"
            "return (an.z > 0.60 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz)) / 38.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        t_rubc = tex(t_rcol_a, "COLOR"); connect(uv_rub[0], "", t_rubc, "UVs")
        t_rubp = tex(t_pln_a, "NORMAL"); connect(uv_rub[0], "", t_rubp, "UVs")
        t_rubf = tex(t_rfn_a, "NORMAL"); connect(uv_rub[0], "", t_rubf, "UVs")

        uv_m = custom(
            "float3 an = abs(LN);\n"
            "return (an.z > 0.62 ? LP.xy : (an.x > an.y ? LP.yz : LP.xz)) / 35.0;",
            dict(LP=lp, LN=ln), u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        t_mc = tex(t_mc_a, "COLOR"); connect(uv_m[0], "", t_mc, "UVs")
        t_mn = tex(t_mn_a, "NORMAL"); connect(uv_m[0], "", t_mn, "UVs")
        t_mh = tex(t_mh_a, "LINEAR_GRAYSCALE"); connect(uv_m[0], "", t_mh, "UVs")

        col = custom(
            "// Exact M_HillSettled exterior dressed wall formula (Key = 0.0)\n"
            "float3 body = max((Stone + 0.04 * (Stone - float3(0.143, 0.123, 0.093))) * 2.0 * Grade, 0.012);\n"
            "body *= clamp(1.0 + 1.32 * (Fine.b - 0.57), 0.72, 1.32);\n"
            "float lime = smoothstep(0.157, 0.252, Stone.r) * smoothstep(0.72, 0.85, StoneR);\n"
            "body *= 1.0 + 0.56 * lime;\n"
            "float3 rock = float3(0.162, 0.119, 0.083);\n"
            "float3 luma = float3(0.2126, 0.7152, 0.0722);\n"
            "float3 target = rock * (dot(body, luma) / dot(rock, luma));\n"
            "float accent = smoothstep(1.215, 1.25, Grade.r / max(0.05, Grade.g));\n"
            "body = lerp(body, target, 0.54 - 0.13 * accent);\n"
            "// Broken fracture stone (Key=0.80, frozen 0412): EXACT wall stone brightness & quarry hue\n"
            "float is_brk = smoothstep(0.55, 0.75, Key);\n"
            "float grit = clamp((Cuts.b - 0.57) * 4.2 + (Fine.b - 0.57) * 1.6, -0.34, 0.34);\n"
            "float3 brk_col = float3(0.118, 0.098, 0.074) * (Grade / 0.434) * (1.0 + grit * 0.62);\n"
            "// Coarse rubble/broken-ends mode (Key=0.95, Verdict aad17343 #3): Rock B v2 grain, +12-15% lighter & warmer quarry stone!\n"
            "// Note: UE converts VertexColor sRGB 0.434 -> linear ~0.158, so normalize Grade by 0.158 (not 0.434)!\n"
            "float is_rub = smoothstep(0.88, 0.96, Key);\n"
            "float rluma = dot(RubC, luma);\n"
            "float3 rneut = lerp(RubC, rluma.xxx, 0.42) / 0.145;\n"
            "float3 rub_col = rneut * float3(0.145, 0.120, 0.090) * clamp(Grade / 0.158, 0.65, 1.38) * (1.0 + grit * 0.32);\n"
            "brk_col = lerp(brk_col, rub_col, is_rub);\n"
            "body = lerp(body, max(brk_col, 0.012), is_brk);\n"
            "// Wet stone darkening just above ground line (Blender UV2.y is flipped by FBX -> 1.0 - Creep.y!)\n"
            "float damp = saturate(1.0 - Creep.y);\n"
            "body *= lerp(float3(1.0, 1.0, 1.0), float3(0.62, 0.64, 0.59), damp * 0.85);\n"
            "// Seamless base-layer moss creep via UV2.x (plinth foot green zone + top rim creep!)\n"
            "float mw = smoothstep(0.24, 0.70, Creep.x + (MH - 0.5) * 0.65) * step(0.02, Creep.x);\n"
            "float3 mcol = max(MC * lerp(0.68, 1.06, saturate(MH)), 0.008);\n"
            "// Verdict b2ecfc91: deepen & darken foot moss (~0.55-0.62x brightness, deeper damp green at ground line)\n"
            "mcol *= lerp(float3(1.0, 1.0, 1.0), float3(0.42, 0.64, 0.44), damp);\n"
            "return lerp(body, mcol, mw);",
            dict(Stone=(t_stone, "RGB"), StoneR=(t_stone, "A"), Fine=(t_fine, "RGB"), Cuts=(t_cuts, "RGB"),
                 RubC=(t_rubc, "RGB"), Grade=(vc, ""), Key=(vc, "A"), Creep=(uv2, ""), MC=(t_mc, "RGB"), MH=(t_mh, "R")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        nrm = custom(
            "float3 q = Nrm * float3(1.88, 1.88, 1.0);\n"
            "q.xy += (Fine.rg - 0.5) * 1.75 + (Cuts.rg - 0.5) * 0.83;\n"
            "float is_brk = smoothstep(0.55, 0.75, Key);\n"
            "float is_rub = smoothstep(0.88, 0.96, Key);\n"
            "float3 brk_n = float3(RPln.xy * 1.15 + RFin.xy * 1.10 + (Fine.rg - 0.5) * 0.8, 1.0);\n"
            "float3 rub_n = float3(RubP.xy * 1.35 + RubF.xy * 1.45, 0.78);\n"
            "q = lerp(q, lerp(brk_n, rub_n, is_rub), is_brk);\n"
            "float mw = smoothstep(0.24, 0.70, Creep.x + (MH - 0.5) * 0.65) * step(0.02, Creep.x);\n"
            "q = lerp(q, float3(MossN.xy * 0.90, max(0.35, MossN.z)), mw);\n"
            "return normalize(q + float3(0.0, 0.0, 1.6 * smoothstep(900.0, 3000.0, D)));",
            dict(Nrm=(t_nrm, "RGB"), Fine=(t_fine, "RGB"), Cuts=(t_cuts, "RGB"),
                 Key=(vc, "A"), RPln=(t_rpln, "RGB"), RFin=(t_rfin, "RGB"),
                 RubP=(t_rubp, "RGB"), RubF=(t_rubf, "RGB"),
                 Creep=(uv2, ""), MossN=(t_mn, "RGB"), MH=(t_mh, "R"), D=(node("PixelDepth"), "")),
            u.CustomMaterialOutputType.CMOT_FLOAT3,
        )
        rgh = custom(
            "float mw = smoothstep(0.24, 0.70, Creep.x + (MH - 0.5) * 0.65) * step(0.02, Creep.x);\n"
            "float is_brk = smoothstep(0.55, 0.75, Key);\n"
            "float damp = saturate(1.0 - Creep.y);\n"
            "float base_r = lerp(StoneR, 0.94, is_brk);\n"
            "base_r = lerp(base_r, max(0.68, base_r - 0.14), damp * 0.75);\n"
            "return lerp(base_r, 0.97, mw);",
            dict(StoneR=(t_stone, "A"), Key=(vc, "A"), Creep=(uv2, ""), MH=(t_mh, "R")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        spec = custom(
            "float mw = smoothstep(0.24, 0.70, Creep.x + (MH - 0.5) * 0.65) * step(0.02, Creep.x);\n"
            "return lerp(0.18, 0.02, mw);",
            dict(Creep=(uv2, ""), MH=(t_mh, "R")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        from sanctuary_snow import snow_pockets

        pockets = snow_pockets(custom, node, connect, t_stone, t_fine)
        return col, nrm, rgh, spec, None, pockets

    return iss.save_shared_material("M_SanctuaryHilltopMossy", weather.STONE, build, tangent_space=True)


def import_one_sample_lod0(mesh_name: str, mat_map: dict, fallback_mats: list):
    """Fast single-LOD sample importer (no LOD1-3 until orchestrator approves the 3 samples!)."""
    if not assets.does_directory_exist(HOLT):
        assets.make_directory(HOLT)
    if assets.does_asset_exist(HOLT + mesh_name):
        assets.delete_asset(HOLT + mesh_name)
    mesh = iss.import_fbx_mesh(SRC / f"{mesh_name}_LOD0.fbx", HOLT, mesh_name)

    static_mats = mesh.get_editor_property("static_materials")
    for si, sm in enumerate(static_mats):
        sname = str(sm.material_slot_name)
        chosen = mat_map.get(sname)
        if chosen is None:
            for k, v in mat_map.items():
                if k in sname:
                    chosen = v
                    break
        if chosen is None:
            chosen = fallback_mats[min(si, len(fallback_mats) - 1)]
        mesh.set_material(si, chosen)

    bs = editor.get_lod_build_settings(mesh, 0)
    bs.use_full_precision_u_vs = True
    editor.set_lod_build_settings(mesh, 0, bs)

    # Disable cast_shadow on two-sided masked moss section (M_SanctuaryMoss) for clean GPU performance!
    for sec in range(mesh.get_num_sections(0)):
        slot_idx = editor.get_lod_material_slot(mesh, 0, sec)
        sname = str(static_mats[slot_idx].material_slot_name) if slot_idx < len(static_mats) else ""
        if "Moss" in sname and hasattr(editor, "enable_section_cast_shadow"):
            editor.enable_section_cast_shadow(mesh, False, 0, sec)

    editor.remove_collisions(mesh)
    mesh.set_editor_property("allow_cpu_access", True)
    mesh.set_editor_property("lod_for_collision", 0)
    collision_lod.apply(mesh)
    mesh.set_editor_property("generate_mesh_distance_field", True)

    check_render_grade(mesh)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False), f"Save failed: {mesh_name}"
    print(f"SAMPLE_IMPORTED {mesh_name}: tris={mesh.get_num_triangles(0)} slots={[str(m.material_slot_name) for m in static_mats]}", flush=True)
    return mesh


def import_kit_0412_and_024b():
    """Import 4K Baked Stone Kit textures (T_SanctuaryStoneKitN + AO), rebuild M_SanctuaryLaidStone &
    M_SanctuaryArwicStone, import baked-kit SM_pillar_0412 + SM_pier_024B, refresh lifted Capital stone
    & shallow Sentinel flame bowl, and refresh all 4 SurfaceTiers!"""
    import importlib
    prev = ap.ROOT
    ap.ROOT = SHARED
    try:
        for name, fname, is_lin, comp, flip_g in (
            ("T_SanctuaryStoneKitN", "T_SanctuaryStoneKitN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True),
            ("T_SanctuaryStoneKitAO", "T_SanctuaryStoneKitAO.png", True, u.TextureCompressionSettings.TC_GRAYSCALE, False),
        ):
            tex = ap.import_texture(SRC / fname, name, is_lin, comp)
            tex.set_editor_property("max_texture_size", 4096)
            if comp == u.TextureCompressionSettings.TC_NORMALMAP:
                tex.set_editor_property("flip_green_channel", flip_g)
            assert assets.save_loaded_asset(tex, only_if_is_dirty=False), name
    finally:
        ap.ROOT = prev

    ts = {
        "T_SanctuaryLaidStone": assets.load_asset(SHARED + "T_SanctuaryLaidStone"),
        "T_SanctuaryLaidStoneN": assets.load_asset(SHARED + "T_SanctuaryLaidStoneN"),
        "T_SanctuaryStoneKitN": assets.load_asset(SHARED + "T_SanctuaryStoneKitN"),
        "T_SanctuaryStoneKitAO": assets.load_asset(SHARED + "T_SanctuaryStoneKitAO"),
        "T_SanctuaryMortar": assets.load_asset(SHARED + "T_SanctuaryMortar"),
        "T_SanctuaryMortarN": assets.load_asset(SHARED + "T_SanctuaryMortarN"),
        "T_FDetail": assets.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/T_FDetail"),
    }
    m_laid = build_laid_stone_material(ts)
    m_arwic = build_arwic_stone_material()
    m_mort = build_mortar_material(ts)
    m_rock = assets.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = assets.load_asset(SHARED + "M_SanctuaryMoss")
    mat_map = {
        "M_SanctuaryLaidStone": m_laid,
        "M_SanctuaryArwicStone": m_arwic,
        "M_SanctuaryMortar": m_mort,
        "M_SanctuaryCarvedRock": m_rock,
        "M_SanctuaryMoss": m_moss,
    }
    import_one_sample_lod0("SM_pillar_0412", mat_map, [m_laid, m_mort, m_rock, m_moss])
    import_one_sample_lod0("SM_pier_024B",   mat_map, [m_arwic, m_mort, m_rock, m_moss])

    import import_sanctuary_sentinel_and_capital as sc_imp  # noqa: E402
    importlib.reload(sc_imp)
    sc_imp.import_single_mesh("SM_sentinel_flame_bowl.fbx", "SM_sentinel_flame_bowl", [m_rock], use_collision=False)
    ts_cap = {
        k: u.load_asset(SHARED + k)
        for k in ("T_SanctuaryCarvedRock", "T_SanctuaryCarvedRockPlanesN", "T_SanctuaryCarvedRockFineN")
    }
    m_cap = sc_imp.build_capital_stone_material(ts_cap)
    cap_m = u.load_asset(HOLT + "SM_capital_0B53")
    if cap_m:
        cap_m.set_material(0, m_cap)
        assets.save_loaded_asset(cap_m, only_if_is_dirty=False)

    import authored_surface_tiers
    importlib.reload(authored_surface_tiers)
    print("KIT_0412_024B_SENT_CAP_IMPORTED_OK", flush=True)


def import_three_samples_meshes():
    """Rebuild M_SanctuaryLaidStone + M_SanctuaryArwicStone and import ONLY the 3 Packet 201 sample meshes."""
    ts = {
        "T_SanctuaryLaidStone": assets.load_asset(SHARED + "T_SanctuaryLaidStone"),
        "T_SanctuaryLaidStoneN": assets.load_asset(SHARED + "T_SanctuaryLaidStoneN"),
        "T_SanctuaryMortar": assets.load_asset(SHARED + "T_SanctuaryMortar"),
        "T_SanctuaryMortarN": assets.load_asset(SHARED + "T_SanctuaryMortarN"),
        "T_FDetail": assets.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/T_FDetail"),
    }
    m_laid = build_laid_stone_material(ts)
    m_arwic = build_arwic_stone_material()
    m_mort = build_mortar_material(ts)
    m_rock = assets.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = assets.load_asset(SHARED + "M_SanctuaryMoss")
    mat_map = {
        "M_SanctuaryLaidStone": m_laid,
        "M_SanctuaryArwicStone": m_arwic,
        "M_SanctuaryMortar": m_mort,
        "M_SanctuaryCarvedRock": m_rock,
        "M_SanctuaryMoss": m_moss,
    }
    import_one_sample_lod0("SM_pillar_0412", mat_map, [m_laid, m_mort, m_rock, m_moss])
    import_one_sample_lod0("SM_ruin_0421",   mat_map, [m_laid, m_mort, m_rock, m_moss])
    import_one_sample_lod0("SM_pier_024B",   mat_map, [m_arwic, m_mort, m_rock, m_moss])
    print("THREE_SAMPLES_MESHES_OK", flush=True)


def import_three_samples():
    """Rebuild M_SanctuaryLaidStone + M_SanctuaryArwicStone, import ONLY the 3 Packet 201 sample meshes
    (SM_pillar_0412, SM_ruin_0421, SM_pier_024B), and refresh all 4 SurfaceTiers!"""
    import_three_samples_meshes()
    import authored_surface_tiers as ast  # noqa: E402
    ast.main()
    print("THREE_SAMPLES_IMPORTED_AND_TIERS_REFRESHED", flush=True)


def build_all_materials(reimport_textures: bool = True):
    if reimport_textures:
        ts = import_group_e_textures()
    else:
        ts = {
            "T_SanctuaryLaidStone": assets.load_asset(SHARED + "T_SanctuaryLaidStone"),
            "T_SanctuaryLaidStoneN": assets.load_asset(SHARED + "T_SanctuaryLaidStoneN"),
            "T_SanctuaryMortar": assets.load_asset(SHARED + "T_SanctuaryMortar"),
            "T_SanctuaryMortarN": assets.load_asset(SHARED + "T_SanctuaryMortarN"),
            "T_FDetail": assets.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/T_FDetail"),
        }
    m_laid = build_laid_stone_material(ts)
    m_mort = build_mortar_material(ts)
    m_vine = build_vine_material(ts)
    build_arwic_stone_material()
    for master in ("M_SanctuaryFragment", "M_SanctuaryBreak"):
        build_quarry_material(master)
    m_rock = assets.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = assets.load_asset(SHARED + "M_SanctuaryMoss")
    assert m_rock and m_moss, "Missing shared M_SanctuaryCarvedRock or M_SanctuaryMoss!"
    print("GROUP_E_MATERIALS_OK", flush=True)
    return m_laid, m_mort, m_vine, m_rock, m_moss


def import_batch(mesh_names: list[str] | None = None, refresh_tiers: bool = False):
    m_laid = assets.load_asset(SHARED + "M_SanctuaryLaidStone")
    m_mort = assets.load_asset(SHARED + "M_SanctuaryMortar")
    m_vine = assets.load_asset(SHARED + "M_SanctuaryVine")
    m_rock = assets.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = assets.load_asset(SHARED + "M_SanctuaryMoss")
    mat_map = {
        "M_SanctuaryLaidStone": m_laid,
        "M_SanctuaryMortar": m_mort,
        "M_SanctuaryCarvedRock": m_rock,
        "M_SanctuaryMoss": m_moss,
        "M_SanctuaryVine": m_vine,
    }
    mat_map["M_SanctuaryArwicStone"] = assets.load_asset(SHARED + "M_SanctuaryArwicStone")
    mats_4 = [m_laid, m_mort, m_rock, m_moss]
    mats_5 = [m_laid, m_mort, m_rock, m_moss, m_vine]
    for mesh_name, screen_sizes, hull_count, has_vine in GROUP_E_MESHES:
        if mesh_names is not None and mesh_name not in mesh_names:
            continue
        mats = mats_5 if has_vine else mats_4
        if mesh_name.startswith("SM_holt_") and mesh_name != "SM_holt_pedestal":
            mat_map["M_CutTies"] = assets.load_asset(HOLT + "M_CutTies")
            mat_map["M_SanctuaryFragment"] = assets.load_asset(SHARED + "M_SanctuaryFragment")
            if not mat_map["M_CutTies"] or not mat_map["M_SanctuaryFragment"]:
                raise ValueError(f"Missing ledge material for {mesh_name}")
            mats = []
        if mesh_name in ("SM_pier_024B", "SM_pier_024C", "SM_holt_pedestal"):
            mats = [mat_map["M_SanctuaryArwicStone"]] + ([m_vine] if has_vine else [])
            if not all(mats):
                raise ValueError(f"Missing Arwic materials for {mesh_name}")
        if mesh_name == "SM_crown_0395":
            names = ("M_SanctuaryHilltopMossy", "M_SanctuaryMortar",
                     "M_SanctuaryCarvedRock", "M_SanctuaryMoss", "M_SanctuaryFragment")
            mats = [assets.load_asset(SHARED + name) for name in names]
            if not all(mats):
                raise ValueError("Missing boss surround or arch surface")
            mat_map.update(zip(names, mats))
        if mesh_name.startswith(("SM_pillar_", "SM_ruin_")):
            names = ("M_SanctuaryFragment", "M_SanctuaryBreak")
            mats = [assets.load_asset(SHARED + name) for name in names]
            if not all(mats):
                raise ValueError(f"Build both ruin materials before importing {mesh_name}")
            mat_map.update(zip(names, mats))
        import_one_group_e_mesh(mesh_name, screen_sizes, hull_count, mat_map, mats)
    if refresh_tiers:
        import authored_surface_tiers as ast  # noqa: E402
        ast.main()
        print("GROUP_E_ALL_IMPORTED_AND_TIERS_REFRESHED", flush=True)
    else:
        print("GROUP_E_BATCH_OK", flush=True)


def main():
    build_all_materials(reimport_textures=True)
    import_batch(None, refresh_tiers=False)
    m_rock = assets.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = assets.load_asset(SHARED + "M_SanctuaryMoss")
    iss.import_sentinel_mesh(m_rock, m_moss)
    import authored_surface_tiers as ast  # noqa: E402
    ast.main()
    print("GROUP_E_ALL_IMPORTED_AND_TIERS_REFRESHED", flush=True)


if __name__ == "__main__":
    main()
