"""Driver for the Stage-3 Track-B SkipTextureAssetImportData parity A/B.

Runs with SYSTEM python, editor CLOSED. Force-reimports a small already-imported texture family
(default: spell icons, 277 PNGs -- same import_texture/import_asset_tasks path as the 22,978 item
icons) twice: skip-texture OFF then ON. Fingerprints the textures each arm and asserts every content
property (sRGB, format, mips, LOD group, imported size, ...) is IDENTICAL, while the on-disk .uasset
shrinks (skip fired). If bytes do NOT shrink, reports that the AssetTools path is not routing these
PNGs through the Interchange Texture factory -- a harmless no-op, not a failure.

Usage: py tools/harness/parity_texture_skip.py [--only SPELL_ICONS] [--path /Game/...] [--config Development]
"""
import argparse
import json
import os
import subprocess
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
IMPORT_COLD = os.path.join(REPO, "ue", "Tools", "import_assets_cold.py")
FINGERPRINT = os.path.join(os.path.dirname(__file__), "parity_texture_fingerprint.py")
LOGS = os.path.join(REPO, "ue", "Saved", "Logs")

ALLOWED_TO_DIFFER = {"asset_import_data_is_none", "uasset_bytes"}

# family flag -> content path the fingerprint scans
FAMILIES = {
    "SPELL_ICONS": "/Game/AcAssets/UI/SpellIcons",
    "CURSORS": "/Game/AcAssets/UI/Cursors",
    "ITEM_ICONS": "/Game/AcAssets/UI/ItemIcons",
}


def editor_exe(config):
    name = "UnrealEditor-Cmd.exe" if config == "Development" \
        else f"UnrealEditor-Win64-{config}-Cmd.exe"
    return os.path.join(REPO, "engine", "Engine", "Binaries", "Win64", name)


def run_import(only_flag, skip_on, config):
    env = dict(os.environ)
    # <FAMILY>_ONLY early-returns after that single pass, so AC_IMPORT_FORCE re-imports ONLY it.
    env[f"AC_IMPORT_{only_flag}_ONLY"] = "1"
    env["AC_IMPORT_FORCE"] = "1"
    env["AC_IMPORT_SKIP_STATICMESH_IMPORT_DATA"] = "0"   # isolate the texture CVar
    env["AC_IMPORT_SKIP_TEXTURE_IMPORT_DATA"] = "1" if skip_on else "0"
    cmd = [sys.executable, IMPORT_COLD, "--config", config]
    print(f"[parity-tex] import {only_flag} skip_texture={'ON' if skip_on else 'OFF'}")
    rc = subprocess.run(cmd, env=env).returncode
    if rc != 0:
        raise SystemExit(f"[parity-tex] import (skip={'on' if skip_on else 'off'}) failed rc={rc}")


def run_fingerprint(tex_path, out_path, config):
    env = dict(os.environ)
    env["AC_PARITY_TEX_PATH"] = tex_path
    env["AC_PARITY_OUT"] = out_path
    cmd = [editor_exe(config), UPROJECT, "-run=pythonscript", f"-script={FINGERPRINT}",
           "-unattended", "-nullrhi", "-stdout", "-notraceserver"]
    print(f"[parity-tex] fingerprint {tex_path} -> {out_path}")
    rc = subprocess.run(cmd, env=env).returncode
    if rc != 0:
        raise SystemExit(f"[parity-tex] fingerprint failed rc={rc}")
    with open(out_path, encoding="utf-8") as f:
        return json.load(f)


def compare(off, on):
    problems, shrunk, total = [], 0, 0
    off_a, on_a = off["assets"], on["assets"]
    names = sorted(set(off_a) | set(on_a))
    if not names:
        problems.append("no textures fingerprinted -- wrong path or import produced nothing")
    for n in names:
        if n not in off_a or n not in on_a:
            problems.append(f"{n}: present in only one arm")
            continue
        a, b = off_a[n], on_a[n]
        for k in sorted(set(a) | set(b)):
            if k in ALLOWED_TO_DIFFER:
                continue
            if a.get(k) != b.get(k):
                problems.append(f"{n}: content field '{k}' differs: {a.get(k)!r} != {b.get(k)!r}")
        ob, nb = a.get("uasset_bytes"), b.get("uasset_bytes")
        if isinstance(ob, int) and isinstance(nb, int):
            total += 1
            if nb < ob:
                shrunk += 1
    return problems, shrunk, total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="SPELL_ICONS", choices=sorted(FAMILIES))
    ap.add_argument("--path", default="")
    ap.add_argument("--config", default="Development")
    args = ap.parse_args()
    tex_path = args.path or FAMILIES[args.only]

    os.makedirs(LOGS, exist_ok=True)
    off_out = os.path.join(LOGS, "parity_tex_off.json")
    on_out = os.path.join(LOGS, "parity_tex_on.json")

    run_import(args.only, skip_on=False, config=args.config)
    off = run_fingerprint(tex_path, off_out, args.config)
    run_import(args.only, skip_on=True, config=args.config)
    on = run_fingerprint(tex_path, on_out, args.config)

    problems, shrunk, total = compare(off, on)
    print("\n" + "=" * 60)
    if problems:
        print(f"[parity-tex] FAIL ({len(problems)} problem(s)):")
        for p in problems[:20]:
            print("  - " + p)
        print("=" * 60)
        return 1
    if shrunk == 0:
        print(f"[parity-tex] CONTENT PARITY OK ({total} textures identical), but NO .uasset shrank: "
              f"the AssetTools path is NOT routing these PNGs through the Interchange Texture factory "
              f"-- the CVar is a harmless no-op on this family. Do not claim a texture win.")
        print("=" * 60)
        return 0
    print(f"[parity-tex] PASS: {total} texture(s) content-identical; {shrunk} shrank with skip on "
          f"(Texture factory IS on the path, skip fires cleanly).")
    print("=" * 60)
    return 0


if __name__ == "__main__":
    sys.exit(main())
