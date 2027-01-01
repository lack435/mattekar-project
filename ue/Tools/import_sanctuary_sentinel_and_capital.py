"""Import Updated Sentinel (39.8k LOD0-3 + temp 76k parity ref), Flame Bowl (SM_sentinel_flame_bowl),
and Monumental Capital 0x01000B53 (M_SanctuaryCapitalStone + SM_capital_0B53), then refresh all 4
SurfaceTiers via authored_surface_tiers (SurfaceResponse gate).
"""
from __future__ import annotations
import importlib
import sys
from pathlib import Path
import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_roof_weather as weather  # noqa: E402
import collision_lod  # noqa: E402
import import_sanctuary_sentinel as sent_imp  # noqa: E402

assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
HOLT = sent_imp.HOLT
SHARED = sent_imp.SHARED
SRC = sent_imp.SRC


def build_capital_stone_material(ts):
    """M_SanctuaryCapitalStone (Verdict f3e7d769):
    Monumental weathered megalith stone for Capital 0x01000B53:
      - Larger 3.0 m/tile object-space triplanar (LP / 300.0) -> far fewer small pits, NO cork-board look!
      - VertexColor.RGB * 1.18 carries pale ivory <-> weathered grey-brown macro shifts, darker water
        streaks under the overhanging top edge, long weathered cracks, and darker browner coffer floors!
      - Exterior weather.STONE + SurfaceTiers!"""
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

        # 3.0 m/tile monumental scale (LP in instance cm / 300.0) + secondary 1.1 m micro grain!
        uv_x = custom("return float2(LP.y, LP.z) / 300.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_y = custom("return float2(LP.x, LP.z) / 300.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_z = custom("return float2(LP.x, LP.y) / 300.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)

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
            // Keep exact locked quarry stone ratio & brightness (Verdict c6fb1e7a: never brighten to compensate for shade!)
            float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
            col = lerp(float3(lum, lum, lum) * float3(1.06, 0.98, 0.88), col, 0.68);
            return max(col * (VC * 1.18), 0.012);
            """,
            dict(LN=ln, CX=(t_cx, "RGB"), CY=(t_cy, "RGB"), CZ=(t_cz, "RGB"), VC=(vc, "")),
        )

        local_n = custom(
            """
            float3 n = normalize(LN);
            float3 tw = pow(abs(n), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float pl_s = 0.44;
            float fi_s = 0.48;
            float2 gx = PX.xy * pl_s + FX.xy * fi_s;
            float2 gy = PY.xy * pl_s + FY.xy * fi_s;
            float2 gz = PZ.xy * pl_s + FZ.xy * fi_s;
            float3 dn = float3(0.0, gx.x, gx.y) * tw.x + float3(gy.x, 0.0, gy.y) * tw.y + float3(gz.x, gz.y, 0.0) * tw.z;
            dn -= n * dot(dn, n);
            return normalize(n + dn);
            """,
            dict(
                LN=ln,
                PX=(t_px, "RGB"), PY=(t_py, "RGB"), PZ=(t_pz, "RGB"),
                FX=(t_fx, "RGB"), FY=(t_fy, "RGB"), FZ=(t_fz, "RGB"),
            ),
        )
        normal_w = node("Transform")
        normal_w.set_editor_property("transform_source_type", u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        normal_w.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(local_n[0], "", normal_w, "")

        rough = custom("return 0.91;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        spec = custom("return 0.22;", {}, u.CustomMaterialOutputType.CMOT_FLOAT1)
        return color, (normal_w, ""), rough, spec, None

    return sent_imp.save_shared_material("M_SanctuaryCapitalStone", weather.STONE, build, u.BlendMode.BLEND_OPAQUE, False, False)


def import_single_mesh(fbx_name: str, asset_name: str, mats: list, use_collision: bool = True, cast_shadow_sec1: bool = True):
    if assets.does_asset_exist(HOLT + asset_name):
        assets.delete_asset(HOLT + asset_name)
    mesh = sent_imp.import_fbx_mesh(SRC / fbx_name, HOLT, asset_name)
    for si, m in enumerate(mats):
        mesh.set_material(si, m)
    bs = editor.get_lod_build_settings(mesh, 0)
    bs.use_full_precision_u_vs = True
    editor.set_lod_build_settings(mesh, 0, bs)
    for sec in range(mesh.get_num_sections(0)):
        editor.set_lod_material_slot(mesh, sec, 0, sec)
        if sec == 1 and not cast_shadow_sec1 and hasattr(editor, "enable_section_cast_shadow"):
            editor.enable_section_cast_shadow(mesh, False, 0, sec)
    editor.remove_collisions(mesh)
    if use_collision:
        mesh.set_editor_property("allow_cpu_access", True)
        mesh.set_editor_property("lod_for_collision", 0)
        collision_lod.apply(mesh)
    mesh.set_editor_property("generate_mesh_distance_field", True)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    print(f"IMPORTED {asset_name}: tris={mesh.get_num_triangles(0)} bbox={mesh.get_bounding_box()}", flush=True)
    return mesh


def import_fixture_levels(source: Path):
    """Add only the lower levels. Keep the approved base, collision and material."""
    import json
    from sanctuary_grade import check_render_grade

    screens = json.loads((source / "fixture_screens.json").read_text(encoding="ascii"))
    temporary = HOLT + "Temp/"
    if not assets.does_directory_exist(temporary):
        assets.make_directory(temporary)
    for name in ("SM_capital_0B53", "SM_sentinel_flame_bowl"):
        mesh = assets.load_asset(HOLT + name)
        sizes = screens[name]
        if not mesh or len(sizes) != 4 or not all(a > b > 0 for a, b in zip(sizes, sizes[1:])):
            raise ValueError(f"{name} missing fixture or invalid screens {sizes}")
        material = mesh.get_material(0)
        if not material or len(mesh.get_editor_property("static_materials")) != 1:
            raise ValueError(f"{name} expected one approved slot")
        count = mesh.get_num_triangles(0)
        for level in range(1, len(sizes)):
            temp_name = f"{name}_tmp_{level}"
            path = source / f"{name}_LOD{level}.fbx"
            if not path.is_file():
                raise FileNotFoundError(path)
            part = sent_imp.import_fbx_mesh(path, temporary, temp_name)
            try:
                if part.get_num_sections(0) != 1:
                    raise ValueError(f"{name} unexpected section count at LOD{level}")
                part.set_material(0, material)
                if editor.set_lod_from_static_mesh(mesh, level, part, 0, True) != level:
                    raise ValueError(f"{name} failed to copy LOD{level}")
                editor.set_lod_material_slot(mesh, 0, level, 0)
                settings = editor.get_lod_build_settings(mesh, level)
                settings.use_full_precision_u_vs = True
                editor.set_lod_build_settings(mesh, level, settings)
            finally:
                assets.delete_asset(temporary + temp_name)
        if not editor.set_lod_screen_sizes(mesh, sizes):
            raise ValueError(f"{name} failed to set switch distances")
        if mesh.get_num_triangles(0) != count or len(mesh.get_editor_property("static_materials")) != 1:
            raise ValueError(f"{name} base or slots changed")
        check_render_grade(mesh)
        if not assets.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError(f"{name} failed to save")
        print(name, sizes, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


def main(with_76k_ref: bool = True):
    ts = {
        k: u.load_asset(SHARED + k)
        for k in (
            "T_SanctuaryMoss", "T_SanctuaryMossH", "T_SanctuaryMossN",
            "T_SanctuaryCarvedRock", "T_SanctuaryCarvedRockPlanesN", "T_SanctuaryCarvedRockFineN",
        )
    }
    m_stone = u.load_asset(SHARED + "M_SanctuaryCarvedRock")
    m_moss = u.load_asset(SHARED + "M_SanctuaryMoss")
    assert m_stone and m_moss, "Missing shared Sentinel materials"

    # 1. Re-import updated Sentinel 39.8k (LOD0-3, moss cast_shadow=False)
    sent_imp.import_sentinel_mesh(m_stone, m_moss)

    # 2. Optional temp 76k ref for exact matched 76k | 39k parity (deleted right after capture!)
    if with_76k_ref and (SRC / "SM_sentinel_76k_ref_LOD0.fbx").exists():
        import_single_mesh("SM_sentinel_76k_ref_LOD0.fbx", "SM_sentinel_76k_ref", [m_stone, m_moss],
                           use_collision=False, cast_shadow_sec1=True)

    # 3. Flame Bowl companion mesh for 039C & 039D ONLY
    import_single_mesh("SM_sentinel_flame_bowl.fbx", "SM_sentinel_flame_bowl", [m_stone], use_collision=False)

    # 4. Monumental Capital 0x01000B53 (M_SanctuaryCapitalStone + SM_capital_0B53)
    m_cap = build_capital_stone_material(ts)
    import_single_mesh("SM_capital_0B53_LOD0.fbx", "SM_capital_0B53", [m_cap], use_collision=True)

    # 5. Refresh all 4 SurfaceTiers (SurfaceResponse pre-push gate!)
    import authored_surface_tiers
    importlib.reload(authored_surface_tiers)
    print("IMPORT_SENTINEL_AND_CAPITAL_COMPLETE", flush=True)


if __name__ == "__main__":
    main()
