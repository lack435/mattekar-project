"""Validate run_pass's incremental-skip predicate: skip iff the prior import's MAPPED MESH still
exists, not merely its dest dir (import_assets.py). Editor CLOSED; system python.

Three fresh cold runs over a small setup subset:
  1. preclear + import  -> establishes the assets + map + hashes.
  2. re-run, no change  -> EVERY setup must SKIP (imported=0). Proves the stronger asset-exists check
                           does not defeat the incremental skip (no perf regression).
  3. delete ONE setup's mapped .uasset on disk (leaving its dest DIR), then re-run -> that setup must
     RE-IMPORT (imported=1) while the rest still skip. The old does_directory_exist check would have
     SKIPPED it (dir still present) and left a dead map entry; the asset-exists check heals it.

Reads each run's import-detail coverage (import_detail.v2) for the per-family imported/skipped counts.
"""
import glob
import json
import os
import subprocess
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
IMPORT_COLD = os.path.join(REPO, "ue", "Tools", "import_assets_cold.py")
ASSET_ROOT = os.path.join(REPO, "ue", "Content", "AcAssets")
SRC = os.path.abspath(os.environ.get("AC_IMPORT_SRC") or os.path.join(REPO, "datpipe", "out"))
LOGS = os.path.join(REPO, "ue", "Saved", "Logs")


def pick_ids(n):
    setups = sorted(glob.glob(os.path.join(SRC, "setup_0x*.gltf")))[:n]
    return [os.path.splitext(os.path.basename(f))[0].split("_", 1)[1] for f in setups]


def mesh_uasset(setup_id):
    name = f"setup_{setup_id}"
    return os.path.join(ASSET_ROOT, name, name, "StaticMeshes", f"{name}.uasset")


def run(ids, tag, preclear):
    env = dict(os.environ)
    env["AC_IMPORT_IDS"] = ",".join(ids)
    env["AC_IMPORT_SKIP_TERRAIN"] = "1"
    env["AC_IMPORT_SKIP_OVERRIDES"] = "1"
    # Force the shared/nested layout so mesh_uasset()'s deterministic path is correct
    # (AC_IMPORT_SHARED=0 would use the flat layout and the victim path would not resolve).
    env["AC_IMPORT_SHARED"] = "1"
    env.pop("AC_IMPORT_FORCE", None)
    detail = os.path.join(LOGS, f"verify_run_pass_{tag}.json")
    env["AC_IMPORT_DIAGNOSTICS_FILE"] = detail
    for p in (detail,):
        try:
            os.remove(p)
        except FileNotFoundError:
            pass
    cmd = [sys.executable, IMPORT_COLD, "--config", "Development"] + (["--preclear"] if preclear else [])
    print(f"[verify] {tag}: {'preclear+import' if preclear else 're-run'} {len(ids)} setup(s)", flush=True)
    rc = subprocess.run(cmd, env=env).returncode
    if rc != 0:
        raise SystemExit(f"[verify] {tag}: import rc={rc}")
    with open(detail, encoding="utf-8") as fh:
        report = json.load(fh)
    cov = {c["family"]: c for c in report.get("coverage", []) if isinstance(c, dict)}
    setups = cov.get("setups", {})
    print(f"[verify] {tag}: setups coverage {setups}", flush=True)
    return setups


def main():
    ids = pick_ids(3)
    if len(ids) < 3:
        raise SystemExit("[verify] need >=3 setup glTFs")
    print(f"[verify] ids: {ids}", flush=True)

    # Use the coverage's SELF-REPORTED `total` (= actual files the setup pass processed, which
    # includes each id's placement variants setup_<id>_p<key>), not len(ids) -- an id with variants
    # imports more than one file.
    s1 = run(ids, "1_fresh", preclear=True)
    total = s1.get("total")
    if s1.get("imported") != total or not total:
        raise SystemExit(f"[verify] FAIL step 1: fresh import did not import all {total} file(s): {s1}")

    s2 = run(ids, "2_rerun", preclear=False)
    if s2.get("imported", -1) != 0 or s2.get("skipped", -1) != total:
        raise SystemExit(f"[verify] FAIL step 2: unchanged setups did not all skip ({s2}); the "
                         f"asset-exists check may be defeating the incremental skip (perf regression).")

    victim = ids[0]
    upath = mesh_uasset(victim)
    if not os.path.isfile(upath):
        raise SystemExit(f"[verify] cannot find mapped mesh to delete: {upath}")
    os.remove(upath)                     # delete the canonical MESH .uasset, leave its dest dir
    print(f"[verify] deleted mapped mesh {os.path.relpath(upath, REPO)} (dir kept)", flush=True)

    # Only the victim's canonical mesh was deleted (its variants, if any, are untouched), so exactly
    # one re-imports and the rest -- including any variants -- still skip.
    s3 = run(ids, "3_heal", preclear=False)
    if s3.get("imported", -1) != 1 or s3.get("skipped", -1) != total - 1:
        raise SystemExit(f"[verify] FAIL step 3: expected exactly the missing-mesh setup to "
                         f"re-import (imported=1, skipped={total - 1}), got {s3}.")
    if not os.path.isfile(upath):
        raise SystemExit(f"[verify] FAIL step 3: the re-import did not recreate {upath}")

    print("\n[verify] PASS: unchanged setups skip (mesh present); a setup whose mapped mesh was "
          "deleted (dir kept) re-imports and heals. The old dir-only check would have skipped it.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
