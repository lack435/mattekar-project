"""In-editor fingerprint for the Stage-3 Track-B SkipAssetImportData parity A/B.

Run as a UE python-commandlet (-run=pythonscript -script=<this>) AFTER a scoped import.
For each setup id in AC_PARITY_IDS (comma-separated 0x<hex>), it loads that setup's single
generated StaticMesh at the deterministic Interchange path
  /Game/AcAssets/setup_<id>/setup_<id>/StaticMeshes/setup_<id>
and records the CONTENT that must be byte-irrelevant to the AssetImportData skip -- LOD/section
geometry counts, material slot names + assigned material object paths, local bounds, Nanite flag --
plus the two things that are ALLOWED to differ: whether AssetImportData is null (the skip fired) and
the on-disk .uasset byte size (expected smaller when skipped). Writes a JSON fingerprint to
AC_PARITY_OUT so a driver can diff the skip-off vs skip-on arms.

This is deliberately editor-only (property parity). Cooked byte-identity is the separate
determinism gate (ground rule 7) and is proven by a scoped cook / the measurement run, not here --
editor .uassets are non-deterministic per save, so editor bytes can never be the A/B gate.
"""
import json
import os

import unreal

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CONTENT_ROOT = os.path.join(REPO, "ue", "Content")


def _norm_id(s):
    s = s.strip()
    return ("0x" + s[2:].upper()) if s[:2].lower() == "0x" else s.upper()


def _mesh_object_path(setup_id):
    name = f"setup_{setup_id}"
    pkg = f"/Game/AcAssets/{name}/{name}/StaticMeshes/{name}"
    return f"{pkg}.{name}", pkg


def _uasset_disk_path(pkg_path):
    # /Game/... -> <Content>/...
    rel = pkg_path[len("/Game/"):]
    return os.path.join(CONTENT_ROOT, rel.replace("/", os.sep) + ".uasset")


def fingerprint_mesh(mesh):
    """Content-only fingerprint of a UStaticMesh. Excludes AssetImportData (the intended diff)."""
    fp = {}
    # AssetImportData presence is the ALLOWED difference -- record it, don't compare content-wise.
    aid = mesh.get_editor_property("asset_import_data")
    fp["asset_import_data_is_none"] = aid is None

    # Material slots: names + assigned material object paths (the shop-sign / MIC binding surface).
    slots = []
    for sm in mesh.static_materials:
        mi = sm.material_interface
        slots.append({
            "slot_name": str(sm.material_slot_name),
            "material": mi.get_path_name() if mi else None,
        })
    fp["material_slots"] = slots

    # Geometry per LOD: vertex/triangle counts (structural parity, source-order stable). The counts
    # live on StaticMeshEditorSubsystem in UE5.8 (migrated off UStaticMesh / EditorStaticMeshLibrary).
    # NOTE: the subsystem is often unavailable in a -run=pythonscript -nullrhi commandlet (returns
    # None); in that case verts/triangles are omitted and bounds parity is the geometry proxy (bounds
    # derive from vertex positions, so differing geometry would move them).
    sms = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    num_lods = sms.get_lod_count(mesh) if sms else mesh.get_num_lods()
    lods = []
    for lod in range(num_lods):
        entry = {"lod": lod}
        if sms:
            entry["vertices"] = sms.get_number_verts(mesh, lod)
            entry["triangles"] = sms.get_number_triangles(mesh, lod)
        lods.append(entry)
    fp["num_lods"] = num_lods
    fp["num_materials"] = sms.get_number_materials(mesh) if sms else len(mesh.static_materials)
    fp["lods"] = lods

    # Local bounds (origin + box extent) rounded to avoid float print noise.
    b = mesh.get_bounds()
    fp["bounds_origin"] = [round(b.origin.x, 3), round(b.origin.y, 3), round(b.origin.z, 3)]
    fp["bounds_extent"] = [round(b.box_extent.x, 3), round(b.box_extent.y, 3), round(b.box_extent.z, 3)]

    # Nanite enabled flag (settings struct is not trivially serialisable; the flag is the parity bit).
    try:
        fp["nanite_enabled"] = bool(mesh.get_editor_property("nanite_settings").get_editor_property("enabled"))
    except Exception as e:
        fp["nanite_enabled"] = f"unread({e})"
    return fp


def main():
    ids = [_norm_id(s) for s in os.environ.get("AC_PARITY_IDS", "").split(",") if s.strip()]
    out = os.environ.get("AC_PARITY_OUT") or os.path.join(REPO, "ue", "Saved", "Logs", "parity_fp.json")
    result = {"ids": ids, "assets": {}, "missing": [], "errors": {}}
    for sid in ids:
        obj_path, pkg_path = _mesh_object_path(sid)
        mesh = unreal.load_asset(obj_path)
        if not mesh:
            result["missing"].append(sid)
            unreal.log_warning(f"[parity] missing mesh for {sid}: {obj_path}")
            continue
        try:
            fp = fingerprint_mesh(mesh)
            disk = _uasset_disk_path(pkg_path)
            fp["uasset_bytes"] = os.path.getsize(disk) if os.path.exists(disk) else None
            result["assets"][sid] = fp
        except Exception as e:
            result["errors"][sid] = str(e)
            unreal.log_warning(f"[parity] fingerprint error for {sid}: {e}")

    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2, sort_keys=True)
    unreal.log(f"[parity] wrote fingerprint for {len(result['assets'])} asset(s) "
               f"({len(result['missing'])} missing, {len(result['errors'])} errors) -> {out}")


if __name__ == "__main__":
    main()
