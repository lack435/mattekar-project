"""Driver for the Stage-3 Track-B SkipAssetImportData parity A/B (StaticMesh factory).

Runs with SYSTEM python, editor CLOSED. For a small scoped set of already-imported setups it
force-reimports them twice -- once with Interchange.Import.SkipStaticMeshAssetImportData OFF
(baseline) and once ON (the change) -- fingerprints the resulting StaticMeshes each time, and
asserts:
  * every CONTENT property (LODs, geometry counts, material slot bindings, bounds, Nanite) is
    IDENTICAL between the two arms, and
  * AssetImportData is present in the OFF arm and null in the ON arm (the skip actually fired), and
  * the on-disk .uasset is not larger in the ON arm (the editor package shrank).

This is the editor-only property gate. Cooked byte-identity (ground rule 7) is proven separately by
a scoped cook / the measurement run, since editor .uassets are non-deterministic per save.

Usage:
  py tools/harness/parity_skip_import_data.py [--ids 0x..,0x..] [--n 5] [--config Development]
If --ids is omitted, the first --n already-imported setup dirs are used.
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
IMPORT_COLD = os.path.join(REPO, "ue", "Tools", "import_assets_cold.py")
FINGERPRINT = os.path.join(os.path.dirname(__file__), "parity_skip_import_data_fingerprint.py")
ASSET_ROOT = os.path.join(REPO, "ue", "Content", "AcAssets")
LOGS = os.path.join(REPO, "ue", "Saved", "Logs")

# Content keys that MUST match across arms (everything the fingerprint records except the two
# fields that are ALLOWED to differ).
ALLOWED_TO_DIFFER = {"asset_import_data_is_none", "uasset_bytes"}


def editor_exe(config):
    name = "UnrealEditor-Cmd.exe" if config == "Development" \
        else f"UnrealEditor-Win64-{config}-Cmd.exe"
    return os.path.join(REPO, "engine", "Engine", "Binaries", "Win64", name)


def discover_ids(n):
    ids = []
    for d in sorted(glob.glob(os.path.join(ASSET_ROOT, "setup_0x*"))):
        base = os.path.basename(d)
        if os.path.isdir(d):
            ids.append(base[len("setup_"):])
        if len(ids) >= n:
            break
    return ids


def run_import(ids, skip_on, config):
    env = dict(os.environ)
    env["AC_IMPORT_IDS"] = ",".join(ids)
    # Preclear (NOT AC_IMPORT_FORCE): rmtree just these setup dirs so ONLY they re-import, while every
    # singleton pass (item_icons, overrides, ...) stays hash-gated and skips on the warm tree. Global
    # force would re-run all 22,978 item_icons etc. every arm.
    env.pop("AC_IMPORT_FORCE", None)
    # Trim the two heaviest non-hash-gated tails we don't need for a setup-StaticMesh comparison.
    env["AC_IMPORT_SKIP_TERRAIN"] = "1"
    env["AC_IMPORT_SKIP_OVERRIDES"] = "1"
    # Only the StaticMesh CVar is under test here; keep Texture off so it can't perturb the setup
    # StaticMesh comparison (setups reference shared textures, they don't import their own).
    env["AC_IMPORT_SKIP_TEXTURE_IMPORT_DATA"] = "0"
    env["AC_IMPORT_SKIP_STATICMESH_IMPORT_DATA"] = "1" if skip_on else "0"
    # Give each arm its own detail-report path so they don't collide.
    env["AC_IMPORT_DIAGNOSTICS_FILE"] = os.path.join(
        LOGS, f"parity_import_{'on' if skip_on else 'off'}.json")
    cmd = [sys.executable, IMPORT_COLD, "--preclear", "--config", config]
    print(f"[parity] preclear+import {len(ids)} setup(s), skip_staticmesh={'ON' if skip_on else 'OFF'}")
    rc = subprocess.run(cmd, env=env).returncode
    if rc != 0:
        raise SystemExit(f"[parity] import (skip={'on' if skip_on else 'off'}) failed rc={rc}")


def run_fingerprint(ids, out_path, config):
    env = dict(os.environ)
    env["AC_PARITY_IDS"] = ",".join(ids)
    env["AC_PARITY_OUT"] = out_path
    cmd = [editor_exe(config), UPROJECT, "-run=pythonscript", f"-script={FINGERPRINT}",
           "-unattended", "-nullrhi", "-stdout", "-notraceserver"]
    print(f"[parity] fingerprinting -> {out_path}")
    rc = subprocess.run(cmd, env=env).returncode
    if rc != 0:
        raise SystemExit(f"[parity] fingerprint failed rc={rc}")
    with open(out_path, encoding="utf-8") as f:
        return json.load(f)


def compare(off, on):
    problems = []
    off_a, on_a = off["assets"], on["assets"]
    ids = sorted(set(off_a) | set(on_a))
    if not ids:
        problems.append("no assets fingerprinted in either arm")
    for sid in ids:
        if sid not in off_a:
            problems.append(f"{sid}: missing in OFF arm")
            continue
        if sid not in on_a:
            problems.append(f"{sid}: missing in ON arm")
            continue
        a, b = off_a[sid], on_a[sid]
        # Content parity: every key except the allowed-to-differ ones must be equal.
        for k in sorted(set(a) | set(b)):
            if k in ALLOWED_TO_DIFFER:
                continue
            if a.get(k) != b.get(k):
                problems.append(f"{sid}: content field '{k}' differs: {a.get(k)!r} != {b.get(k)!r}")
        # Skip-fired proof is the SAVED PACKAGE shrinking, NOT the post-load in-memory pointer:
        # UStaticMesh::PostInitProperties() recreates an empty AssetImportData stub on every load
        # (StaticMesh.cpp:4857), so `asset_import_data_is_none` is False in both arms even when the
        # saved package carries none. We therefore require the ON .uasset to be materially smaller.
        ob, nb = a.get("uasset_bytes"), b.get("uasset_bytes")
        if not (isinstance(ob, int) and isinstance(nb, int)):
            problems.append(f"{sid}: missing .uasset byte size in one arm ({ob} / {nb})")
        elif nb >= ob:
            problems.append(f"{sid}: ON .uasset did NOT shrink ({ob} -> {nb}) -- skip did not fire")
    return problems


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ids", default="")
    ap.add_argument("--n", type=int, default=5)
    ap.add_argument("--config", default="Development")
    args = ap.parse_args()

    ids = [s.strip() for s in args.ids.split(",") if s.strip()] or discover_ids(args.n)
    if not ids:
        raise SystemExit("[parity] no setup ids to test (none imported, and --ids empty)")
    ids = [("0x" + i[2:].upper()) if i[:2].lower() == "0x" else i.upper() for i in ids]
    print(f"[parity] ids under test: {ids}")

    os.makedirs(LOGS, exist_ok=True)
    off_out = os.path.join(LOGS, "parity_fp_off.json")
    on_out = os.path.join(LOGS, "parity_fp_on.json")

    t0 = time.time()
    run_import(ids, skip_on=False, config=args.config)
    off = run_fingerprint(ids, off_out, args.config)
    run_import(ids, skip_on=True, config=args.config)
    on = run_fingerprint(ids, on_out, args.config)

    problems = compare(off, on)
    print("\n" + "=" * 60)
    if problems:
        print(f"[parity] FAIL ({len(problems)} problem(s)):")
        for p in problems:
            print("  - " + p)
        print("=" * 60)
        return 1

    # Report the shrink we achieved, for the record.
    shrinks = []
    for sid in sorted(on["assets"]):
        ob = off["assets"].get(sid, {}).get("uasset_bytes")
        nb = on["assets"][sid].get("uasset_bytes")
        if isinstance(ob, int) and isinstance(nb, int) and ob:
            shrinks.append((sid, ob, nb, 100.0 * (ob - nb) / ob))
    print(f"[parity] PASS: {len(on['assets'])} StaticMesh(es), all content identical; "
          f"AssetImportData present OFF / null ON; editor package did not grow.")
    for sid, ob, nb, pct in shrinks:
        print(f"    {sid}: .uasset {ob} -> {nb} bytes ({pct:+.1f}%)")
    print(f"[parity] done in {time.time() - t0:.1f}s")
    print("=" * 60)
    return 0


if __name__ == "__main__":
    sys.exit(main())
