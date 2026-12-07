"""Launch the per-gfx armor-piece import (ue/Tools/import_gfx.py) via the cold `-nullrhi`
commandlet, optionally FILESYSTEM pre-clearing the imported gfx/palidx trees first so a full
(re)build skips the in-editor delete tax. See import_assets_cold.py and docs/asset-pipeline.md for the same static import workflow.

What this imports (ADR 0005 static-attach armor): import_gfx.py turns datpipe export-gfx-all's
~15.3k per-GfxObj glTFs into StaticMeshes (/Game/AcAssets/gfx/gfxobj_0x..), imports the palette
index maps (/Game/AcAssets/palidx), builds M_AcPaletteLUT, and writes the runtime manifests
(gfx_meshes.json, palette_assets.json, setup_parts.json). Those manifests are what UAcObjectMirror's
ApplyPartSwaps needs -- without them SetupPartPaths is empty and equipped armor never renders.

Short version of the cold trick: import_gfx.py clears each gfx dest dir with UE's `delete_directory`
before re-importing, which reference-gathers over the whole asset graph (cost grows with
/Game/AcAssets size). On a forced full rebuild of ~15.3k pieces that tax dominates (hours). A plain
filesystem delete costs nothing, but is only SAFE while the editor is CLOSED (a cold start rebuilds
the asset registry from disk). So --preclear rmtrees the gfx/palidx trees BEFORE it starts the
editor, then runs the same commandlet cold: `does_directory_exist` is False, so no in-editor delete
runs. (Normal incremental runs never need this: the content-hash skip in import_gfx.py already
imports only changed pieces, and the DATs never change, so a warm re-run is a fast no-op. On a FIRST
import there are no dirs to delete either, so --preclear only earns its keep on a forced/exporter-
changed full rebuild.)

Unlike import_assets_cold there is NO AC_IMPORT_IDS subset: import_gfx.py
imports every 0x01 GfxObj it finds, so --preclear is all-or-nothing and requires --all to confirm.

Run with SYSTEM python (NOT inside the editor), editor closed:
  py ue/Tools/import_gfx_cold.py --preclear --all    # full rebuild: rm gfx+palidx trees, then import
  py ue/Tools/import_gfx_cold.py --preclear --all --dry-run  # print what --all would clear; delete nothing
  py ue/Tools/import_gfx_cold.py                     # no pre-clear: plain cold commandlet (incremental)

`--preclear` is OPT-IN and DESTRUCTIVE; it NEVER touches skel_*/setup_* dirs or any *.json manifest
(the import overwrites the manifest entries it rebuilds). The env contract is import_gfx.py's
(AC_IMPORT_SRC / AC_IMPORT_FORCE / AC_IMPORT_BATCH / AC_IMPORT_GC_EVERY / AC_IMPORT_SHARED), inherited
and forwarded to the commandlet. Optional: --config <Development|DebugGame> (default Development); any
other args pass through to the commandlet.
"""
import os
import sys
import shutil
import subprocess
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
IMPORT_SCRIPT = os.path.join(REPO, "ue", "Tools", "import_gfx.py")
ASSET_ROOT = os.path.join(REPO, "ue", "Content", "AcAssets")

# The two /Game/AcAssets subtrees import_gfx.py (re)builds: the per-gfx StaticMesh dirs (gfx/) and
# the palette index-map textures (palidx/). Deliberately excludes setup_*/skel_* (other pipelines)
# and every *.json manifest (import_gfx overwrites the entries it rebuilds).
GFX_TREES = ("gfx", "palidx")

# Engine opt-ins (Stage 3 Track B): skip editor-only Interchange reimport metadata on the generated
# StaticMeshes (gfx/) + palette-index Textures (palidx/) this process imports. Same rationale and
# per-factory default contract as import_assets_cold.py: StaticMesh + Texture both default ON,
# each parity-validated on its own family. See InterchangeStaticMeshFactory.cpp.
SKIP_IMPORT_DATA_CVARS = (
    ("Interchange.Import.SkipStaticMeshAssetImportData", "AC_IMPORT_SKIP_STATICMESH_IMPORT_DATA", "1"),
    ("Interchange.Import.SkipTextureAssetImportData", "AC_IMPORT_SKIP_TEXTURE_IMPORT_DATA", "1"),
)


def _env_on(name, default):
    return os.environ.get(name, default).strip().lower() not in ("0", "", "false", "no", "off")


def generated_asset_import_args():
    """Return the -dpcvars opt-in that skips editor-only reimport metadata on the generated assets
    this process imports (UE splits -dpcvars on commas, so one flag carries all enabled CVars).
    Per-factory default (validated ones ON); if none on, no flag is added (stock behaviour)."""
    on = [cvar for cvar, env, default in SKIP_IMPORT_DATA_CVARS if _env_on(env, default)]
    return [f"-dpcvars={','.join(f'{c}=1' for c in on)}"] if on else []


def editor_exe(config):
    # UE naming: the Development editor binary carries NO config suffix.
    name = "UnrealEditor-Cmd.exe" if config == "Development" \
        else f"UnrealEditor-Win64-{config}-Cmd.exe"
    return os.path.join(REPO, "engine", "Engine", "Binaries", "Win64", name)


def ac_editor_running():
    """Best-effort guard: is an editor already holding Mattekar.uproject open? A filesystem pre-clear
    while a live editor has these assets registered would corrupt its in-memory registry, so we refuse
    in that case. Returns True only on a confident hit; on any detection error returns False but says
    so (the normal case is no editor open, and this launcher starts and waits on its own)."""
    try:
        out = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "Get-CimInstance Win32_Process -Filter \"name like 'UnrealEditor%'\" | "
             "Select-Object -ExpandProperty CommandLine"],
            capture_output=True, text=True, timeout=25).stdout
    except Exception as e:
        print(f"[import_gfx_cold] WARNING: could not check for a running editor ({e}); "
              f"proceeding -- make sure NO editor has Mattekar.uproject open before a pre-clear.")
        return False
    return "Mattekar.uproject" in (out or "")


def _preclear_targets():
    """Return the on-disk paths --preclear --all would remove: the gfx/ and palidx/ subtrees, but
    only when each resolves to a DIRECT child of AcAssets (collapsing .. and any symlink/junction),
    so "what this filter approved == what gets removed" -- no lexical-vs-OS-walk gap."""
    root = os.path.realpath(ASSET_ROOT)
    safe = []
    for name in GFX_TREES:
        real = os.path.realpath(os.path.join(ASSET_ROOT, name))
        if os.path.dirname(real) != root:          # must be a direct child of AcAssets
            continue
        if os.path.isdir(real):
            safe.append(real)
    return safe


def preclear(dry_run):
    """Filesystem-remove (or, with dry_run, just list) the gfx/palidx trees the import will rebuild.
    Manifests/hashes are left untouched -- the import overwrites the entries it rebuilds, and any
    piece left unbuilt by a kill simply has no dir on disk, so a resume re-imports it."""
    targets = _preclear_targets()
    if dry_run:
        print(f"[import_gfx_cold] DRY-RUN: would clear {len(targets)} tree(s):")
        for t in targets:
            print(f"    {os.path.relpath(t, REPO)}")
        return
    for t in targets:
        shutil.rmtree(t, ignore_errors=True)
    print(f"[import_gfx_cold] pre-cleared {len(targets)} gfx tree(s) on disk; "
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
        print("[import_gfx_cold] --dry-run only previews a --preclear; nothing to preview without it.")
        return 0

    exe = editor_exe(config)
    if not os.path.exists(exe):
        print(f"[import_gfx_cold] editor not found: {exe}\n"
              f"  build it, or pass --config Development if that's the build you have.")
        return 2
    if not os.path.exists(IMPORT_SCRIPT):
        print(f"[import_gfx_cold] import_gfx.py not found at {IMPORT_SCRIPT}")
        return 2

    if do_preclear:
        # Clearing the whole gfx roster is destructive; import_gfx has no id subset, so require an
        # explicit --all to confirm a full wipe (a bare --preclear can't silently escalate).
        if not do_all:
            print("[import_gfx_cold] REFUSING: --preclear clears the ENTIRE gfx/palidx trees "
                  "(import_gfx has no AC_IMPORT_IDS subset). Pass --all to confirm a full wipe.")
            return 2
        if not dry_run and ac_editor_running():
            print("[import_gfx_cold] ABORT: an editor has Mattekar.uproject open. A filesystem "
                  "pre-clear would corrupt its live asset registry -- close the editor and retry.")
            return 2
        preclear(dry_run)
        if dry_run:
            return 0   # dry-run inspects the target set only; don't launch the editor

    # Per-family import detail report (plan 3.4): give the commandlet a path to write
    # its per-chunk timing/memory report to, mirroring import_assets_cold. A caller
    # that already set the var wins; otherwise default to a gfx-flavoured timestamped
    # file (distinct from the static importer's) under the engine logs, with the PID
    # so two launches in the same second cannot collide. The var is PER-IMPORTER: a
    # caller must not point static and gfx at one shared path (the second would
    # overwrite the first) -- the distinct defaults handle the normal case.
    child_env = dict(os.environ)
    if not child_env.get("AC_IMPORT_DIAGNOSTICS_FILE"):
        logs_dir = os.path.join(REPO, "ue", "Saved", "Logs")
        os.makedirs(logs_dir, exist_ok=True)
        stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
        child_env["AC_IMPORT_DIAGNOSTICS_FILE"] = os.path.join(
            logs_dir, f"import_gfx_detail_{stamp}_{os.getpid()}.json")
    print(f"[import_gfx_cold] detail report -> {child_env['AC_IMPORT_DIAGNOSTICS_FILE']}")

    # -notraceserver: don't spawn UnrealTraceServer (binds 0.0.0.0:1981/1989 -> a Windows
    # Firewall prompt on every fresh machine, incl. end users running the wizard).
    cmd = [exe, UPROJECT, "-run=pythonscript", f"-script={IMPORT_SCRIPT}",
           "-unattended", "-nullrhi", "-stdout", "-notraceserver"] \
          + generated_asset_import_args() + passthrough
    print(f"[import_gfx_cold] launching {config} commandlet"
          f"{' (pre-cleared -> no in-editor delete)' if do_preclear else ''}")
    return subprocess.run(cmd, env=child_env).returncode


if __name__ == "__main__":
    sys.exit(main())
