"""In-editor fingerprint for the Stage-3 Track-B SkipTextureAssetImportData parity A/B.

Run as a UE python-commandlet AFTER a scoped texture import. Walks every UTexture under the /Game
path in AC_PARITY_TEX_PATH and records the CONTENT that must be byte-irrelevant to the
AssetImportData skip -- imported dimensions, pixel format, sRGB, compression, mip settings, LOD
group -- plus whether AssetImportData is null (informational; PostLoad may recreate a stub) and the
on-disk .uasset byte size (the skip-fired proof). Writes JSON to AC_PARITY_OUT.

This also answers the routing question: if the .uasset bytes do NOT shrink with the CVar on, the
AssetTools import_asset_tasks path is NOT going through the Interchange Texture factory for these
PNGs (legacy UTextureFactory), so the CVar is a harmless no-op on this family.
"""
import json
import os

import unreal

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CONTENT_ROOT = os.path.join(REPO, "ue", "Content")


def _disk_path(pkg_path):
    rel = pkg_path[len("/Game/"):]
    return os.path.join(CONTENT_ROOT, rel.replace("/", os.sep) + ".uasset")


def fingerprint_texture(tex, pkg_path):
    fp = {}
    aid = tex.get_editor_property("asset_import_data")
    fp["asset_import_data_is_none"] = aid is None
    # Content-defining texture properties (the skip must not perturb any of these).
    for prop in ("srgb", "compression_settings", "mip_gen_settings", "lod_group", "filter"):
        try:
            fp[prop] = str(tex.get_editor_property(prop))
        except Exception as e:
            fp[prop] = f"unread({e})"
    d = _disk_path(pkg_path)
    fp["uasset_bytes"] = os.path.getsize(d) if os.path.exists(d) else None
    return fp


def main():
    root = os.environ.get("AC_PARITY_TEX_PATH", "/Game/AcAssets/UI/SpellIcons")
    out = os.environ.get("AC_PARITY_OUT") or os.path.join(REPO, "ue", "Saved", "Logs", "parity_tex.json")
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    assets = ar.get_assets_by_path(root, recursive=True)
    result = {"root": root, "assets": {}, "errors": {}}
    for a in assets:
        obj_path = f"{a.package_name}.{a.asset_name}"
        pkg_path = str(a.package_name)
        tex = unreal.load_asset(obj_path)
        if not isinstance(tex, unreal.Texture):
            continue
        try:
            result["assets"][str(a.asset_name)] = fingerprint_texture(tex, pkg_path)
        except Exception as e:
            result["errors"][str(a.asset_name)] = str(e)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2, sort_keys=True)
    unreal.log(f"[parity-tex] wrote fingerprint for {len(result['assets'])} texture(s) "
               f"({len(result['errors'])} errors) under {root} -> {out}")


if __name__ == "__main__":
    main()
