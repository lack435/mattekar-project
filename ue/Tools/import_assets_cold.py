"""Launch the static/full-world asset import (ue/Tools/import_assets.py) via the cold `-nullrhi`
commandlet, optionally FILESYSTEM pre-clearing the target asset dirs first so a full (re)build skips
the in-editor delete tax. See docs/asset-pipeline.md for the workflow.

Short version: import_assets.py clears each asset's dest dir with UE's `delete_directory` before
re-importing, which reference-gathers over the whole asset graph (~1s+/dir, growing with
/Game/AcAssets size). On a forced full rebuild of the ~5,935 setups that tax dominates (hours). A
plain filesystem delete costs nothing, but is only SAFE while the editor is CLOSED (a cold start
rebuilds the asset registry from disk). So this launcher rmtrees the target dirs BEFORE it starts
the editor, then runs the same commandlet cold -- so `does_directory_exist` is False and no
in-editor delete runs. (Normal incremental runs never need this: the content-hash skip in
import_assets.py already imports only changed assets. Reach for --preclear only for a bulk rebuild
where most/all assets changed -- e.g. after a datpipe re-export that touched every glTF.)

Run with SYSTEM python (NOT inside the editor), editor closed:
  py ue/Tools/import_assets_cold.py --preclear --all         # full rebuild: rm ALL static dirs, then import
  py ue/Tools/import_assets_cold.py --preclear --all --dry-run # print what --all would clear; delete nothing
  set AC_IMPORT_IDS=0x02000001,0x02000003
  py ue/Tools/import_assets_cold.py --preclear               # clear just those setup dirs, then import
  py ue/Tools/import_assets_cold.py                          # no pre-clear: plain cold commandlet (incremental)

`--preclear` is OPT-IN and DESTRUCTIVE. With AC_IMPORT_IDS it clears only those setup_<id> dirs
(matching import_assets.py's id-scoped setup pass); clearing ALL static dirs additionally requires
`--all`, so an empty/mis-set AC_IMPORT_IDS can't silently escalate to a full wipe. It NEVER touches
legacy skel_* dirs or any *.json
manifest. `--dry-run` prints the target set without deleting. The env contract is import_assets.py's
(AC_IMPORT_IDS / AC_IMPORT_SRC / AC_IMPORT_FORCE / AC_IMPORT_SKIP_* / AC_IMPORT_BATCH / ...), inherited
and forwarded to the commandlet. Optional: --config <Development|DebugGame> (default Development); any
other args pass through to the commandlet.
"""
import os
import sys
import re
import glob
import shutil
import subprocess
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
IMPORT_SCRIPT = os.path.join(REPO, "ue", "Tools", "import_assets.py")
GEN_SHARED = os.path.join(REPO, "ue", "Tools", "gen_shared_materials.py")
ASSET_ROOT = os.path.join(REPO, "ue", "Content", "AcAssets")

# Engine opt-ins (Stage 3 Track B) that omit editor-only Interchange reimport metadata for our
# GENERATED assets -- rebuilt from the player's DATs, never reimported in place, so their
# AssetImportData (source file, node, and pipeline provenance) is pure dead weight that inflates
# the editor .uasset the cook must load. Each is process-wide and independently gated.
#   * StaticMesh: default ON -- parity-validated (scoped A/B: content identical, editor .uasset
#     -79%). This is the setups/gfxobjs/envcells/landblocks win (Run A's 852s target).
#   * Texture: default ON -- parity-validated on spell icons (277 textures content-identical, .uasset
#     -52.8%, all 277 shrank), which also proved the AssetTools import_asset_tasks path routes these
#     PNGs through the Interchange Texture factory. Covers item_icons/spell_icons/cursors + palidx.
# (Material + SkeletalMesh CVars exist too but are only reachable via their own env vars, still
# pending parity -- lower value / higher regression surface.) Set the env var to 0/1 to override.
SKIP_IMPORT_DATA_CVARS = (
    ("Interchange.Import.SkipStaticMeshAssetImportData", "AC_IMPORT_SKIP_STATICMESH_IMPORT_DATA", "1"),
    ("Interchange.Import.SkipTextureAssetImportData", "AC_IMPORT_SKIP_TEXTURE_IMPORT_DATA", "1"),
)


def _env_on(name, default):
    return os.environ.get(name, default).strip().lower() not in ("0", "", "false", "no", "off")


def generated_asset_import_args():
    """Return the -dpcvars opt-in (Stage 3 Track B) that skips editor-only reimport metadata on the
    generated assets this process imports. UE splits -dpcvars on commas and reads every occurrence
    (DeviceProfileManager.cpp), so one comma-joined flag carries all enabled CVars. Each CVar's
    default is per-factory (validated ones default ON); if none are on, no flag is added (stock)."""
    on = [cvar for cvar, env, default in SKIP_IMPORT_DATA_CVARS if _env_on(env, default)]
    return [f"-dpcvars={','.join(f'{c}=1' for c in on)}"] if on else []


def ensure_shared_materials(src):
    """Regenerate the shared_materials_*.gltf harvest files when the export is newer than they are.
    Every orchestrator (setup_and_refresh / make_content_pack / import_all / manual cold runs) funnels
    through this wrapper, so this is the single point that keeps the material-dedup harvest fresh --
    without it a new export would fall back to the slow stock per-asset material path (import_assets.py
    only warns). datpipe rewrites every file per export, so an mtime compare is a correct freshness
    gate here (unlike the import skip, which needs content hashes)."""
    import glob as _glob
    chunks = _glob.glob(os.path.join(src, "shared_materials_*.gltf"))
    newest_model = 0.0
    for fam in ("setup_0x*", "gfxobj_0x*", "envcell_0x*", "skel_0x*"):
        for p in _glob.glob(os.path.join(src, fam + ".gltf")):
            m = os.path.getmtime(p)
            if m > newest_model:
                newest_model = m
    if newest_model == 0.0:
        return  # no models exported yet; nothing to harvest (import will no-op anyway)
    if chunks and min(os.path.getmtime(c) for c in chunks) >= newest_model:
        return  # harvest is at least as new as the newest export
    print("[import_assets_cold] (re)generating shared material harvest glTFs "
          f"({'stale' if chunks else 'missing'})")
    subprocess.run([sys.executable, GEN_SHARED, "--src", src], check=False)

# Every /Game/AcAssets path the static import (re)builds. Dir families are id-keyed (setup_/gfxobj_/
# land_/envcell_); the three dirs + four singleton uassets are the terrain-array/splat/world-origin-MPC
# + override master. Deliberately excludes skel_* (skeletal pipeline) and every *.json manifest.
STATIC_DIR_GLOBS = ("setup_0x*", "gfxobj_0x*", "land_0x*", "envcell_0x*")
STATIC_SINGLETON_DIRS = ("terrain", "terrain_ctrl", "Overrides", "Water")
STATIC_SINGLETON_ASSETS = ("T_AcTerrainArray.uasset", "M_AcTerrainSplat.uasset", "MPC_AcWorld.uasset",
                           "M_AcOverride.uasset")


# A setup id is exactly "0x" + hex. Enforced so an id can NEVER contain a path separator or "..":
# a value like "0x1\..\setup_meshes.json" would otherwise join to a path that lexically collapses
# back into AcAssets and could delete a manifest. Charset-strict is what makes --preclear safe by
# construction, not by lucky OS path semantics.
_ID_RE = re.compile(r"^0x[0-9a-f]+$")


def _norm_id(s):
    """Normalize a setup id to import_assets.py's on-disk casing (lowercase hex: setup_0x02000001)."""
    s = s.strip()
    return ("0x" + s[2:].lower()) if s[:2].lower() == "0x" else s.lower()


def parse_ids(raw):
    """Parse AC_IMPORT_IDS into normalized, VALIDATED setup ids. Anything that isn't a bare 0x<hex>
    is dropped with a warning -- these ids become rmtree paths, so a stray separator must not survive."""
    norm = [_norm_id(s) for s in raw.split(",") if s.strip()]
    ids = [i for i in norm if _ID_RE.match(i)]
    bad = [i for i in norm if not _ID_RE.match(i)]
    if bad:
        print(f"[import_assets_cold] ignoring {len(bad)} malformed AC_IMPORT_IDS value(s) "
              f"(expected 0x<hex>): {bad}")
    return ids


def editor_exe(config):
    # UE naming: the Development editor binary carries NO config suffix.
    name = "UnrealEditor-Cmd.exe" if config == "Development" \
        else f"UnrealEditor-Win64-{config}-Cmd.exe"
    return os.path.join(REPO, "engine", "Engine", "Binaries", "Win64", name)


def ac_editor_running():
    """Best-effort guard: is an editor already holding Mattekar.uproject open? A filesystem pre-clear while
    a live editor has these assets registered would corrupt its in-memory registry, so we refuse in
    that case. Returns True only on a confident hit; on a detection error returns False but says so
    (the normal case is no editor open, and this launcher starts and waits on its own)."""
    try:
        out = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "Get-CimInstance Win32_Process -Filter \"name like 'UnrealEditor%'\" | "
             "Select-Object -ExpandProperty CommandLine"],
            capture_output=True, text=True, timeout=25).stdout
    except Exception as e:
        print(f"[import_assets_cold] WARNING: could not check for a running editor ({e}); "
              f"proceeding -- make sure NO editor has Mattekar.uproject open before a pre-clear.")
        return False
    return "Mattekar.uproject" in (out or "")


def _preclear_targets(ids, do_all):
    """Return the list of on-disk paths --preclear would remove. Scoped to setup_<id> dirs when
    AC_IMPORT_IDS is set; the full static set only when do_all. skel_* is never a target."""
    targets = []
    if ids and not do_all:
        targets = [os.path.join(ASSET_ROOT, f"setup_{i}") for i in ids]
    elif do_all:
        for pat in STATIC_DIR_GLOBS:
            targets += glob.glob(os.path.join(ASSET_ROOT, pat))
        targets += [os.path.join(ASSET_ROOT, d) for d in STATIC_SINGLETON_DIRS]
        targets += [os.path.join(ASSET_ROOT, a) for a in STATIC_SINGLETON_ASSETS]
    # Belt-and-suspenders: resolve each target (collapsing .. and any symlink/junction) and keep ONLY
    # paths that sit DIRECTLY in AcAssets and aren't skel_*. Validating and deleting the SAME realpath
    # means "what the filter approved == what gets removed" -- no lexical-vs-OS-walk gap. Combined with
    # the 0x<hex> id validation, no id can reach here as anything but a plain AcAssets child.
    root = os.path.realpath(ASSET_ROOT)
    safe = []
    for t in targets:
        real = os.path.realpath(t)
        base = os.path.basename(real)
        if base.startswith("skel_"):                          # never the skeletal pipeline
            continue
        if base.endswith(".json"):                            # never a manifest/hashes file
            continue
        if os.path.dirname(real) != root:                     # must be a direct child of AcAssets
            continue
        if os.path.exists(real):
            safe.append(real)
    return safe


def preclear(ids, do_all, dry_run):
    """Filesystem-remove (or, with dry_run, just list) the static asset paths the import will rebuild.
    Manifests/hashes are left untouched -- the import overwrites the entries it rebuilds, and any asset
    left unbuilt by a kill simply has no dir on disk, so a resume re-imports it."""
    targets = _preclear_targets(ids, do_all)
    scope = "AC_IMPORT_IDS setup subset" if (ids and not do_all) else "ALL static assets"
    if dry_run:
        print(f"[import_assets_cold] DRY-RUN: would clear {len(targets)} path(s) ({scope}):")
        for t in targets:
            print(f"    {os.path.relpath(t, REPO)}")
        return
    for t in targets:
        if os.path.isdir(t):
            shutil.rmtree(t, ignore_errors=True)
        elif os.path.exists(t):
            os.remove(t)
    print(f"[import_assets_cold] pre-cleared {len(targets)} static path(s) on disk ({scope}); "
          f"the import will rebuild them fresh")


def main():
    do_preclear = do_all = dry_run = False
    config = "Development"
    passthrough = []
    argv = sys.argv[1:]
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--preclear":
            do_preclear = True
        elif a == "--all":
            do_all = True
        elif a == "--dry-run":
            dry_run = True
        elif a == "--config":
            # Consume the next token as the value only if it isn't itself a flag, so "--config --all"
            # doesn't silently swallow --all.
            if i + 1 < len(argv) and not argv[i + 1].startswith("-"):
                i += 1
                config = argv[i]
        else:
            passthrough.append(a)   # forwarded verbatim (UE single-dash flags survive intact)
        i += 1

    if dry_run and not do_preclear:
        print("[import_assets_cold] --dry-run only previews a --preclear; nothing to preview without it.")
        return 0

    exe = editor_exe(config)
    if not os.path.exists(exe):
        print(f"[import_assets_cold] editor not found: {exe}\n"
              f"  build it, or pass --config Development if that's the build you have.")
        return 2
    if not os.path.exists(IMPORT_SCRIPT):
        print(f"[import_assets_cold] import_assets.py not found at {IMPORT_SCRIPT}")
        return 2

    ids = parse_ids(os.environ.get("AC_IMPORT_IDS", ""))

    if do_preclear:
        # Clearing ALL static dirs is destructive enough to demand an explicit --all, so a mis-set or
        # empty AC_IMPORT_IDS can't silently escalate an intended subset clear to a full wipe.
        if not ids and not do_all:
            print("[import_assets_cold] REFUSING: --preclear with no AC_IMPORT_IDS would clear ALL "
                  "static asset dirs. Pass --all to confirm a full wipe, or set AC_IMPORT_IDS to scope it.")
            return 2
        if not dry_run and ac_editor_running():
            print("[import_assets_cold] ABORT: an editor has Mattekar.uproject open. A filesystem pre-clear "
                  "would corrupt its live asset registry -- close the editor and retry.")
            return 2
        preclear(ids, do_all, dry_run)
        if dry_run:
            return 0   # dry-run inspects the target set only; don't launch the editor

    src = os.path.abspath(os.environ.get("AC_IMPORT_SRC") or os.path.join(REPO, "datpipe", "out"))
    ensure_shared_materials(src)

    # Per-family import detail report (plan 3.3): give the commandlet a path to write
    # its per-chunk timing/memory report to. A caller that already set the var (a measurement
    # run choosing its own path) wins; otherwise default to a timestamped file under
    # the engine logs. The commandlet no-ops the report if the var is somehow empty.
    # The var is PER-IMPORTER: the static and gfx launchers each set their own
    # distinct default, so a normal run (e.g. make_content_pack, which sets neither)
    # gets two separate reports. A caller that sets ONE shared path and then runs
    # both importers would have the second overwrite the first -- set a distinct path
    # per importer, or rely on the defaults.
    child_env = dict(os.environ)
    if not child_env.get("AC_IMPORT_DIAGNOSTICS_FILE"):
        logs_dir = os.path.join(REPO, "ue", "Saved", "Logs")
        os.makedirs(logs_dir, exist_ok=True)
        # PID as well as the 1s timestamp, so two launches in the same second (or a
        # sharded run) never resolve to the same default path and overwrite.
        stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
        child_env["AC_IMPORT_DIAGNOSTICS_FILE"] = os.path.join(
            logs_dir, f"import_static_detail_{stamp}_{os.getpid()}.json")
    print(f"[import_assets_cold] detail report -> "
          f"{child_env['AC_IMPORT_DIAGNOSTICS_FILE']}")

    # -notraceserver: don't spawn UnrealTraceServer (binds 0.0.0.0:1981/1989 -> a Windows
    # Firewall prompt on every fresh machine, incl. end users running the wizard).
    cmd = [exe, UPROJECT, "-run=pythonscript", f"-script={IMPORT_SCRIPT}",
           "-unattended", "-nullrhi", "-stdout", "-notraceserver"] \
          + generated_asset_import_args() + passthrough
    print(f"[import_assets_cold] launching {config} commandlet"
          f"{' (pre-cleared -> no in-editor delete)' if do_preclear else ''}; "
          f"{len(ids) if ids else 'all'} setup id(s)")
    return subprocess.run(cmd, env=child_env).returncode


if __name__ == "__main__":
    sys.exit(main())
