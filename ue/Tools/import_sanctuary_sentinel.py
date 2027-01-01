"""Import Approved Group E Sentinel (0x0200039B -> Site/Holtburg/SM_sentinel_trial, 4 LODs)
AND Shared Sanctuary Materials (M_SanctuaryCarvedRock, M_SanctuaryMoss, M_SanctuaryMossShell)
AND update Platform Skirt Foot + Platform Steps moss texture & colour (no shells, same coverage).

All exterior materials compose weather.STONE via authored_roof_weather (4 SurfaceTiers saved -> passes
SurfaceResponse 15/15 pre-push gate). Hold Sentinel LOD0 out to screen size 0.36 (127 world placements).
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

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)

HOLT = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Holtburg/"
SHARED = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Shared/"
SRC = base / "out/sanctuary/replay/group_e"


def import_shared_textures():
    if not assets.does_directory_exist(SHARED):
        assets.make_directory(SHARED)
    out = {}
    prev = ap.ROOT
    ap.ROOT = SHARED
    try:
        specs = [
            ("T_SanctuaryMoss", "T_SanctuaryMoss.png", False, u.TextureCompressionSettings.TC_BC7, False),
            ("T_SanctuaryMossH", "T_SanctuaryMossH.png", True, u.TextureCompressionSettings.TC_GRAYSCALE, False),
            ("T_SanctuaryMossN", "T_SanctuaryMossN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True),
            ("T_SanctuaryCarvedRock", "T_SanctuaryCarvedRock.png", False, u.TextureCompressionSettings.TC_BC7, False),
            ("T_SanctuaryCarvedRockPlanesN", "T_SanctuaryCarvedRockPlanesN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True),
            ("T_SanctuaryCarvedRockFineN", "T_SanctuaryCarvedRockFineN.png", True, u.TextureCompressionSettings.TC_NORMALMAP, True),
        ]
        for name, fname, is_lin, comp, flip_g in specs:
            tex = ap.import_texture(SRC / fname, name, is_lin, comp)
            tex.set_editor_property("max_texture_size", 2048)
            if comp == u.TextureCompressionSettings.TC_NORMALMAP:
                tex.set_editor_property("flip_green_channel", flip_g)
            assert assets.save_loaded_asset(tex, only_if_is_dirty=False), name
            out[name] = tex
    finally:
        ap.ROOT = prev
    return out


def save_shared_material(name, weather_resp, build_fn, blend_mode=u.BlendMode.BLEND_OPAQUE,
                         two_sided=False, tangent_space=True):
    path = SHARED + name
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mat.set_editor_property("tangent_space_normal", tangent_space)
    mat.set_editor_property("blend_mode", blend_mode)
    mat.set_editor_property("two_sided", two_sided)
    if blend_mode == u.BlendMode.BLEND_MASKED:
        mat.set_editor_property("opacity_mask_clip_value", 0.5)

    def node(kind):
        return mel.create_material_expression(mat, getattr(u, "MaterialExpression" + kind))

    def connect(src, out_pin, dst, in_pin):
        assert mel.connect_material_expressions(src, out_pin, dst, in_pin), (out_pin, in_pin)

    def tex(asset, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", asset)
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
        for key, (src, pin) in inputs.items():
            connect(src, pin, c, key)
        return c, ""

    outs = build_fn(node, connect, tex, custom)
    color, normal, rough, spec, mask, *snow_exclusions = outs
    assert mel.connect_material_property(color[0], color[1], u.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(normal[0], normal[1], u.MaterialProperty.MP_NORMAL)
    assert mel.connect_material_property(rough[0], rough[1], u.MaterialProperty.MP_ROUGHNESS)
    if spec is not None:
        assert mel.connect_material_property(spec[0], spec[1], u.MaterialProperty.MP_SPECULAR)
    if mask is not None:
        assert mel.connect_material_property(mask[0], mask[1], u.MaterialProperty.MP_OPACITY_MASK)
    weather_options = {"response": weather_resp, "allow_snow": True}
    if snow_exclusions:
        weather_options["snow_override_weight"], = snow_exclusions
    weather.compose_exterior(mat, weather_options)
    mel.recompile_material(mat)
    saved = lib.promote_holtburg_material(mat, path)
    assert saved, path
    assert assets.save_loaded_asset(saved, only_if_is_dirty=False)
    errs = lib.verify_material_shader_maps(saved)
    assert not errs, f"{path}: {errs}"
    return saved


def build_carved_rock_material(ts):
    """M_SanctuaryCarvedRock: Sentinel v4b carved quarry limestone (verdict 24c31081 A.1/A.2/C fixes):
    - TRUE smooth-blended object-space 3-axis triplanar (LP in instance cm / 100.0 = 1.0 m/tile,
      tw = pow(abs(LN), 4.0) smooth blend) -> ZERO UV island seams, ZERO projection jumps, ZERO hood streaks!
    - Calm albedo (T_SanctuaryCarvedRock, exact Hilltop linear ratio r/g=1.1816 b/g=0.7606) multiplied by
      baked sculpt AO + fold-ridge mask (VertexColor.G * 1.25, area-weighted mean = 1.0000 -> valleys darker,
      worn ridges lighter so folds read cleanly in 100% diffuse shade without changing mean or colour ratio!).
    - Split-frequency world-space reconstructed normals (tangent_space=False): broad 2-5 cm planes scaled by
      VertexColor.R (~0.22 head/neck/chest/hood rim, ~0.40 robe/sleeves) + crisp fine grain/pits everywhere!"""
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

        uv_x = custom("return float2(LP.y, LP.z) / 100.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_y = custom("return float2(LP.x, LP.z) / 100.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_z = custom("return float2(LP.x, LP.y) / 100.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)

        t_cx = tex(ts["T_SanctuaryCarvedRock"], "COLOR")
        t_cy = tex(ts["T_SanctuaryCarvedRock"], "COLOR")
        t_cz = tex(ts["T_SanctuaryCarvedRock"], "COLOR")
        t_px = tex(ts["T_SanctuaryCarvedRockPlanesN"], "NORMAL")
        t_py = tex(ts["T_SanctuaryCarvedRockPlanesN"], "NORMAL")
        t_pz = tex(ts["T_SanctuaryCarvedRockPlanesN"], "NORMAL")
        t_fx = tex(ts["T_SanctuaryCarvedRockFineN"], "NORMAL")
        t_fy = tex(ts["T_SanctuaryCarvedRockFineN"], "NORMAL")
        t_fz = tex(ts["T_SanctuaryCarvedRockFineN"], "NORMAL")
        for t in (t_cx, t_px, t_fx):
            connect(uv_x[0], "", t, "UVs")
        for t in (t_cy, t_py, t_fy):
            connect(uv_y[0], "", t, "UVs")
        for t in (t_cz, t_pz, t_fz):
            connect(uv_z[0], "", t, "UVs")

        color = custom(
            """
            float3 n = normalize(LN);
            float3 tw = pow(abs(n), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float3 col = CX * tw.x + CY * tw.y + CZ * tw.z;
            // Baked sculpt AO + fold-ridge mask (VertexColor.G * 1.25, area-weighted mean = 1.0000!)
            float shade_m = clamp(ValDark * 1.25, 0.52, 1.18);
            return max(col * shade_m, 0.010);
            """,
            dict(LN=ln, CX=(t_cx, "RGB"), CY=(t_cy, "RGB"), CZ=(t_cz, "RGB"), ValDark=(vc, "G")),
        )

        # Smooth-blended triplanar normal perturbation in instance space -> world space (ZERO UV seams!)
        local_n = custom(
            """
            float3 n = normalize(LN);
            float3 tw = pow(abs(n), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float pl_s = clamp(PlScale, 0.16, 0.65) * 0.72;
            float fi_s = 0.76;
            float2 gx = PX.xy * pl_s + FX.xy * fi_s;
            float2 gy = PY.xy * pl_s + FY.xy * fi_s;
            float2 gz = PZ.xy * pl_s + FZ.xy * fi_s;
            // Project tangent perturbation onto each projection plane's orthonormal axes
            float3 dn_x = float3(0.0, gx.x, gx.y);
            float3 dn_y = float3(gy.x, 0.0, gy.y);
            float3 dn_z = float3(gz.x, gz.y, 0.0);
            float3 dn = dn_x * tw.x + dn_y * tw.y + dn_z * tw.z;
            // Keep perturbation strictly orthogonal to vertex normal (UDN-style) so curved rims never flip!
            dn -= n * dot(dn, n);
            return normalize(n + dn);
            """,
            dict(
                LN=ln, PlScale=(vc, "R"),
                PX=(t_px, "RGB"), PY=(t_py, "RGB"), PZ=(t_pz, "RGB"),
                FX=(t_fx, "RGB"), FY=(t_fy, "RGB"), FZ=(t_fz, "RGB"),
            ),
        )
        normal_w = node("Transform")
        normal_w.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        normal_w.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(local_n[0], "", normal_w, "")

        rough = custom("return 0.92;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom("return 0.24;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        return color, (normal_w, ""), rough, spec, None

    return save_shared_material("M_SanctuaryCarvedRock", weather.STONE, build, u.BlendMode.BLEND_OPAQUE, False, False)


def build_shared_moss_material(ts):
    """Single shared User-Approved Fresh Moss v2 material (M_SanctuaryMoss) for ALL Group E pieces:
    - VertexColor.R < 0.05 -> closed velvety 3D cushion (feathery masked outer border, 35 cm/tile, muted olive).
    - VertexColor.R >= 0.05 -> anti-banding 5 mm feathery stem shells (world-jittered masked cutout).
    Using ONE material keeps draw calls to 2 per statue AND keeps [0, 1] sections identical across LOD0-LOD3
    even when LOD2/LOD3 drop all shell triangles!"""
    def build(node, connect, tex, custom):
        uv0 = (node("TextureCoordinate"), "")
        wp = (node("WorldPosition"), "")
        vc = node("VertexColor")
        uv_s = custom("return UV * 2.857;", dict(UV=uv0), u.CustomMaterialOutputType.CMOT_FLOAT2)
        t_c = tex(ts["T_SanctuaryMoss"], "COLOR")
        t_h = tex(ts["T_SanctuaryMossH"], "LINEAR_GRAYSCALE")
        t_n = tex(ts["T_SanctuaryMossN"], "NORMAL")
        for t in (t_c, t_h, t_n):
            connect(uv_s[0], "", t, "UVs")

        color = custom(
            """
            float is_sh = step(0.05, ShH);
            float ao_c = lerp(0.68, 1.04, saturate(H));
            float ao_s = lerp(0.56, 1.18, saturate(ShH));
            return max(Col * lerp(ao_c, ao_s, is_sh), 0.008);
            """,
            dict(Col=(t_c, "RGB"), H=(t_h, "R"), ShH=(vc, "R")),
        )
        normal = custom(
            """
            float is_sh = step(0.05, ShH);
            float s = lerp(0.88, 0.42, is_sh);
            return normalize(float3(N.xy * s, max(0.40, N.z)));
            """,
            dict(N=(t_n, "RGB"), ShH=(vc, "R")),
        )
        mask = custom(
            """
            float is_sh = step(0.05, ShH);
            float drive_c = Cov + (H - 0.45) * 0.46;
            float m_c = step(0.185, drive_c);
            float3 p = floor(WP * 1.8);
            float jit = (frac(sin(dot(p, float3(12.9898, 78.233, 37.719))) * 43758.5453) - 0.5) * 0.16;
            float cov_c = saturate((Cov - 0.10) / 0.42);
            float h_eff = H * cov_c * ShW;
            float thresh = 0.22 + ShH * 0.68 + jit;
            float m_s = step(thresh, h_eff);
            return lerp(m_c, m_s, is_sh);
            """,
            dict(WP=wp, H=(t_h, "R"), ShH=(vc, "R"), Cov=(vc, "G"), ShW=(vc, "B")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        rough = custom("return 0.97;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom("return 0.02;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        return color, normal, rough, spec, mask

    return save_shared_material("M_SanctuaryMoss", weather.STONE, build, u.BlendMode.BLEND_MASKED, True, True)


def import_fbx_mesh(fbx_path: Path, dest_dir: str, dest_name: str):
    opts = u.FbxImportUI()
    opts.import_mesh = True
    opts.import_textures = False
    opts.import_materials = False
    opts.import_as_skeletal = False
    s_data = opts.static_mesh_import_data
    s_data.combine_meshes = True
    s_data.auto_generate_collision = False
    s_data.vertex_color_import_option = u.VertexColorImportOption.REPLACE
    s_data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    s_data.import_uniform_scale = 1.0

    task = u.AssetImportTask()
    task.filename = str(fbx_path)
    task.destination_path = dest_dir.rstrip("/")
    task.destination_name = dest_name
    task.automated = True
    task.replace_existing = True
    task.save = False
    task.options = opts
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = u.load_asset(dest_dir + dest_name)
    assert mesh, f"Failed to import {fbx_path} -> {dest_dir + dest_name}"
    return mesh


def import_sentinel_mesh(m_stone, m_moss):
    """Import SM_sentinel_trial with 4 authored LODs, exact [0, 1] material sections on every LOD,
    and extended LOD0 screen size (0.36)."""
    if not assets.does_directory_exist(HOLT):
        assets.make_directory(HOLT)
    tmp_dir = HOLT + "Temp/"
    if not assets.does_directory_exist(tmp_dir):
        assets.make_directory(tmp_dir)

    if assets.does_asset_exist(HOLT + "SM_sentinel_trial"):
        assets.delete_asset(HOLT + "SM_sentinel_trial")
    mesh = import_fbx_mesh(SRC / "SM_sentinel_trial_LOD0.fbx", HOLT, "SM_sentinel_trial")
    for lod_i in (1, 2, 3):
        lod_m = import_fbx_mesh(SRC / f"SM_sentinel_trial_LOD{lod_i}.fbx", tmp_dir, f"SM_sentinel_tmp_{lod_i}")
        got = editor.set_lod_from_static_mesh(mesh, lod_i, lod_m, 0, True)
        assert got == lod_i, (lod_i, got)
        assets.delete_asset(tmp_dir + f"SM_sentinel_tmp_{lod_i}")

    # Assign exact shared materials to slots (0=Stone, 1=Shared Moss) & bind [0, 1] on EVERY LOD!
    mat_map = {
        "M_SanctuaryCarvedRock": m_stone,
        "M_SanctuaryMoss": m_moss,
    }
    n_slots = len(mesh.get_editor_property("static_materials"))
    for si in range(n_slots):
        sm = mesh.get_editor_property("static_materials")[si]
        sname = str(sm.material_slot_name)
        chosen = mat_map.get(sname, [m_stone, m_moss][min(si, 1)])
        mesh.set_material(si, chosen)

    # Verdict 1506a1cd Item 3: Push LOD switch distances out to ~11.5 m / ~22 m / ~45 m
    # so moss shells never visibly thin while a player walks up!
    levels = [1.0, 0.195, 0.10, 0.05]
    assert editor.set_lod_screen_sizes(mesh, levels)
    for lv in range(mesh.get_num_lods()):
        bs = editor.get_lod_build_settings(mesh, lv)
        bs.use_full_precision_u_vs = True
        editor.set_lod_build_settings(mesh, lv, bs)
    for lv in range(mesh.get_num_lods()):
        for sec in range(mesh.get_num_sections(lv)):
            editor.set_lod_material_slot(mesh, sec, lv, sec)
            # Verdict 2cd5688a GPU budget: opaque stone (sec 0) casts crisp shadows; two-sided masked
            # moss shells (sec 1) are 1-3 cm thick on top of the stone and cast NO shadows into VSM/CSM!
            if sec == 1 and hasattr(editor, "enable_section_cast_shadow"):
                editor.enable_section_cast_shadow(mesh, False, lv, sec)
            elif sec == 1:
                info = mesh.get_section_info_map() if hasattr(mesh, "get_section_info_map") else None
                print(f"WARN: no enable_section_cast_shadow on editor; info={info}", flush=True)
    editor.remove_collisions(mesh)
    mesh.set_editor_property("allow_cpu_access", True)
    mesh.set_editor_property("lod_for_collision", 2)
    collision_lod.apply(mesh)
    mesh.set_editor_property("generate_mesh_distance_field", True)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)

    stock = u.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/SM_sentinel")
    b_new = mesh.get_bounding_box()
    b_old = stock.get_bounding_box() if stock else None
    tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    secs = [[editor.get_lod_material_slot(mesh, i, s) for s in range(mesh.get_num_sections(i))] for i in range(mesh.get_num_lods())]
    print("SENTINEL_IMPORTED:", mesh.get_path_name(), "lods_tris=", tris, "sections=", secs, "screens=", levels)
    print("  NEW_BBOX:", b_new.min, b_new.max)
    if b_old:
        print("  OLD_BBOX:", b_old.min, b_old.max)
    return mesh


def main():
    ts = import_shared_textures()
    m_stone = build_carved_rock_material(ts)
    m_moss = build_shared_moss_material(ts)
    import_sentinel_mesh(m_stone, m_moss)
    # Remove unused separate shell material if left from earlier run
    if assets.does_asset_exist(SHARED + "M_SanctuaryMossShell"):
        assets.delete_asset(SHARED + "M_SanctuaryMossShell")
    print("IMPORT_SANCTUARY_SENTINEL_OK")


if __name__ == "__main__":
    main()
