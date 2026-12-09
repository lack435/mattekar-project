r"""Refresh the build prerequisites and binaries for a Mattekar development checkout.

The command checks prerequisites, syncs a clean project checkout to main and a clean engine checkout
to release when possible (never while an editor holds the project), fetches the music recordings the
manifest names (ADR 0048; warns without the art repository credential) and the latest ACE world database
dump (tools/ace_world.py; warns when GitHub is unreachable), and builds datpipe,
MattekarEditor, and (when unlocked) the bridge. When
the engine advances, its dependencies, project files, editor, and runtime Program tools are refreshed
through build_engine.py instead of doing only an incremental editor build. It then reconciles the
DAT-derived Classic content and builds the validated world-map pair at the editor runtime's default
installed path. Authored Base/Restored/Remastered recipes remain explicit developer commands in their
owning docs.

A running client only skips the locked bridge build; it is never killed.

  py tools/setup_and_refresh.py                 # full run (bootstrap or nightly)
  py tools/setup_and_refresh.py --check         # prerequisites only; report + exit (no builds)
  py tools/setup_and_refresh.py --config DebugGame     # editor build config (default Development)
Exit code: 0 = prerequisite/build refresh succeeded; nonzero = something a scheduler should see
(2 = a blocking prerequisite is missing; 1 = a build step failed).
A per-run summary is written to ue/Saved/Logs/setup_refresh_<ts>.log.

Schedule (Windows Task Scheduler), nightly at 03:00 -- `tools/bootstrap.py` registers this
(ADR 0009). The task action uses the ABSOLUTE interpreter path (sys.executable), not `py`,
because the scheduled context often lacks the interactive PATH (per-user Python installs):
  schtasks /create /f /tn "Mattekar nightly" /sc daily /st 03:00 /ru <user> /it ^
      /tr "\"<abs-python.exe>\" \"<repo>\tools\setup_and_refresh.py\""

"""
import argparse
import os
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from collections import deque
from datetime import datetime, timezone

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))
from content_pipeline_contract import EDITOR_RECONCILE_DEFERRED, REQUIRED_DATS
import install_hooks  # noqa: E402
import run_ubt  # noqa: E402
import ue_engine  # noqa: E402
from _provision import HOST_BINARIES, bridge_dll_locked  # noqa: E402
from tools.rendition import biome_coverage_tier_v1 as biome_coverage  # noqa: E402
from tools.rendition import biome_family_dressing_tier_v1 as biome_family_dressing  # noqa: E402
from tools.rendition import biome_ground_fields_tier_v1 as biome_ground_fields  # noqa: E402
from tools.rendition import biome_town_wear_tier_v1 as biome_town_wear  # noqa: E402
from tools.rendition import cookless_content_pack_v1 as cookless_pack  # noqa: E402
from tools.rendition import meshrep_cache_v1 as meshrep_cache  # noqa: E402

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

ENGINE = str(ue_engine.engine_root(REPO))
ENGINE_BRANCH = "release"
RUNUBT = str(run_ubt.runubt_path(REPO))
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
# The client-host binaries share AC_BRIDGE_PROTOCOL_VERSION, so they are refreshed together: a
# fresh bridge beside a stale host never finds the bridge's shared section. Each is
# (bridge/*.vcxproj, the binary it builds): achost.vcxproj builds MattekarHost.exe (#1751).
HOST_BUILDS = HOST_BINARIES
COPY_DATS = os.path.join(REPO, "re", "tools", "copy_dats.py")
INSTALL_HOOKS = os.path.join(REPO, "tools", "install_hooks.py")
BUILD_ENGINE = os.path.join(REPO, "tools", "build_engine.py")
COOKLESS_PACK = os.path.join(REPO, "tools", "rendition", "cookless_content_pack_v1.py")
MAP_PACKER = os.path.join(REPO, "tools", "map", "map_pack.py")
FETCH_MUSIC_BANK = os.path.join(REPO, "tools", "music", "fetch_bank.py")
FETCH_ITEM_ICONS = os.path.join(REPO, "tools", "interface_art", "fetch_item_icons.py")
FETCH_ITEM_PAYLOADS = os.path.join(REPO, "tools", "items", "fetch_payloads.py")
FETCH_WORN_PAYLOADS = os.path.join(REPO, "tools", "garments", "fetch_payloads.py")
ACE_WORLD = os.path.join(REPO, "tools", "ace_world.py")
MAP_SOURCE = os.path.join(REPO, "ue", "Content", "AcAssets")
EDITOR_MAP_ROOT = os.path.join(ENGINE, "map", "active")
EDITOR_MAP_PACK = os.path.join(EDITOR_MAP_ROOT, "mattekar.acmap")
EDITOR_MAP_IDENTITY = os.path.join(EDITOR_MAP_ROOT, "mattekar.identity.json")

LOGS_DIR = os.path.join(REPO, "ue", "Saved", "Logs")
# Every run tees its console here; the bake-progress band (.claude/skills/bake-progress) reads
# whichever of the two is newer.
NIGHTLY_LOG_NAME = "nightly_launcher.log"
LIVE_LOG_NAME = "setup_refresh_live.log"
ENGINE_REFRESH_PENDING = os.path.join(ENGINE, "Engine", "Saved", "engine_refresh_pending")

# Honor AC_DAT_CACHE so the consumer here stays in lockstep with copy_dats.py's destination.
DAT_COPY = os.environ.get("AC_DAT_CACHE") or os.path.join(REPO, "dat")
DAT_RETAIL = r"C:\Turbine\Asheron's Call"
VSWHERE = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"

PY = sys.executable or "py"
_log_lines = []


def missing_required_dats(directory):
    return [name for name in REQUIRED_DATS
            if not os.path.isfile(os.path.join(directory, name))]


def editor_exe(config):
    """The editor binary for a UE build config (Development has no config infix)."""
    name = "UnrealEditor.exe" if config == "Development" else f"UnrealEditor-Win64-{config}.exe"
    return os.path.join(ENGINE, "Engine", "Binaries", "Win64", name)


def editor_cmd_exe(config):
    """The headless editor binary for a UE build config (Development has no config infix)."""
    name = ("UnrealEditor-Cmd.exe" if config == "Development"
            else f"UnrealEditor-Win64-{config}-Cmd.exe")
    return os.path.join(ENGINE, "Engine", "Binaries", "Win64", name)


def precompute_meshrep_cache(config):
    """Author the shipped meshrep tier (issue #1182) on this machine from the reconciled corpora.

    The editor reads the props tier from ue/Content/Mattekar/Rendition/MeshRepCache, so a dev
    machine that carries it pays no first-visit distance-field / Lumen-card generation for props
    (terrain stays runtime-generated by decision, ADR 0041 s4). The commandlet is incremental --
    existing entries are hits, so an unchanged corpus is a ~15 s pass and a changed one builds
    only the new geometry, and a passing run deletes the entries it no longer visits (issue
    #1671) -- except across a GMeshRepBuilderVersion bump, when every entry hashes differently:
    a directory whose version marker is missing or names another builder is cleared first, so
    the full ~20-minute walk runs once per bump. The marker doubles as the staging tools'
    guard, so this same output is what a release stages.

    The clear and the run are not serialized against another process by a lock (the commandlet
    takes none); like the reconcile's editor check, a point-in-time look for another
    AcMeshRepPrecompute process is the guard, and the step defers when one is running rather
    than deleting the directory it is writing."""
    if _process_running_with("-run=AcBridgeEditor.AcMeshRepPrecompute", project=UPROJECT):
        log("another AcMeshRepPrecompute run is in progress; skipping the meshrep precompute "
            "(the next nightly picks it up)")
        return 0
    cache = meshrep_cache.project_cache_directory(REPO)
    expected = meshrep_cache.source_versions(REPO)
    if os.path.lexists(cache):
        try:
            marker = meshrep_cache.read_version_marker(cache)
            reason = None if marker == expected else (
                f"authored for builder v{marker.builder_version} file v{marker.file_version}, "
                f"source is builder v{expected.builder_version} file v{expected.file_version}")
        except meshrep_cache.MeshRepCacheError as exc:
            reason = f"no valid version marker ({exc})"
        if reason is not None:
            log(f"meshrep cache at {cache}: {reason}; clearing it for a full rebuild")
            try:
                shutil.rmtree(cache)
            except OSError as exc:
                log(f"--- precompute meshrep cache: FAILED (could not clear {cache}: {exc}) ---")
                return 1
    return run_step(
        "precompute meshrep cache",
        [editor_cmd_exe(config), UPROJECT, "-run=AcBridgeEditor.AcMeshRepPrecompute",
         "-unattended", "-nullrhi", "-stdout", "-notraceserver"],
        cwd=REPO)


COMPACT_COVERAGE = os.path.join(REPO, "tools", "biome", "compact_coverage_v1.py")
FAMILY_DRESSING = os.path.join(REPO, "tools", "biome", "family_dressing_v1.py")
GROUND_FIELDS = os.path.join(REPO, "tools", "biome", "ground_cover_fields_v1.py")
WORLD_SOURCE_DIR = os.path.join(REPO, "ue", "Saved", "BiomeCoverageSource")


def bake_biome_ground_fields_tier():
    """Author the shipped ground-cover field tier (ADR 0049): one whole-world ACBG chunk plus a
    version marker in ue/Content/Mattekar/Rendition/BiomeGroundFields, rasterized from the
    checked-in ground-cover regions. It reads no DATs and takes well under a second. A tier
    whose marker matches the producer (format, raster revision, regions tag) and binds is
    kept; anything else rebakes it."""
    tier_dir = biome_ground_fields.project_cache_directory(REPO)
    expected = biome_ground_fields.source_versions(REPO)
    if os.path.lexists(tier_dir):
        try:
            index = biome_ground_fields.build_index(tier_dir)
            if index.versions == expected:
                log("biome ground fields tier is current; skipping the tier bake")
                return 0
            log(f"biome ground fields tier at {tier_dir}: marker {index.versions} vs producer "
                f"{expected}; rebaking")
        except biome_ground_fields.BiomeGroundFieldsTierError as exc:
            log(f"biome ground fields tier at {tier_dir}: {exc}; rebaking")
    return run_step(
        "bake biome ground fields tier",
        [PY, "-B", GROUND_FIELDS, "--tier", str(tier_dir)],
        cwd=REPO)


def bake_biome_coverage_tier(dat):
    """Author the shipped biome coverage tier (issue #1295) from the reconciled corpora.

    The tier is 225 ACBC v3 chunk files (17x17 landblocks each) plus a version marker in
    ue/Content/Mattekar/Rendition/BiomeCoverage; the editor reads it in place and a release
    stages it. A tier whose marker matches the producer (format, recipe, chunk side) and holds
    every chunk is kept; a format or recipe bump, a missing marker, or a missing chunk rebakes
    the whole tier (~14 minutes on a 32-thread machine). Inputs: the world production source exported
    here, the whole-world footprint artifact and terrain control the reconcile already wrote."""
    tier_dir = biome_coverage.project_cache_directory(REPO)
    expected = biome_coverage.source_versions(REPO)
    if os.path.lexists(tier_dir):
        try:
            # build_index proves the exact world tiling (no missing or foreign chunks) and
            # reads the marker; only a tier that binds AND matches the producer is current.
            index = biome_coverage.build_index(tier_dir)
            if index.versions == expected:
                log("biome coverage tier is current; skipping the tier bake")
                return 0
            log(f"biome coverage tier at {tier_dir}: marker {index.versions} vs producer "
                f"{expected}; rebaking")
        except biome_coverage.BiomeCoverageTierError as exc:
            log(f"biome coverage tier at {tier_dir}: {exc}; rebaking")
    loose = os.path.join(REPO, "ue", "Content", "AcAssets")
    footprints = os.path.join(loose, "biome_scenery_footprints_v1.acbf")
    terrain = os.path.join(loose, "terrain_control.bin")
    for required in (footprints, terrain):
        if not os.path.isfile(required):
            log(f"--- bake biome coverage tier: FAILED (missing reconciled input {required}) ---")
            return 1
    source_dir = os.path.join(REPO, "ue", "Saved", "BiomeCoverageSource")
    os.makedirs(source_dir, exist_ok=True)
    code = run_step(
        "export world biome production source",
        cookless_pack._datpipe(dat, ["export-biome-production-source", "--all", "--out", source_dir]),
        cwd=REPO)
    if code != 0:
        return code
    return run_step(
        "bake biome coverage tier",
        [PY, "-B", COMPACT_COVERAGE, os.path.join(source_dir, "biome_production_source_v1.acbs"),
         footprints, terrain, str(tier_dir), "--tier"],
        cwd=REPO)


def _process_running_with(needle, project=None):
    """Best-effort: is a process whose command line contains `needle` running? With `project`, only
    one that also opens that uproject counts, so another checkout's run on the machine does not.
    Advisory, like cookless_content_pack_v1._editor_holds_project: on a detection error proceed and
    say so."""
    if os.name != "nt":
        return False
    try:
        query = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "Get-CimInstance Win32_Process | ForEach-Object { \"$($_.ProcessId)|$($_.CommandLine)\" }"],
            capture_output=True, text=True, timeout=25)
    except Exception as exc:  # noqa: BLE001 -- detection is advisory; never block the refresh on it
        log(f"WARNING: could not check for a running {needle} process ({exc}); proceeding.")
        return False
    if query.returncode != 0:
        log(f"WARNING: could not check for a running {needle} process (powershell exit "
            f"{query.returncode}: {(query.stderr or '').strip()[:200]}); proceeding.")
        return False
    out = query.stdout or ""
    # This process and its launcher may carry the needle in their own command lines.
    own = {str(os.getpid()), str(os.getppid())}
    for line in out.splitlines():
        pid, _sep, command_line = line.partition("|")
        if pid.strip() not in own and needle in command_line and (
                project is None or cookless_pack._command_line_opens_project(command_line, project)):
            return True
    return False


def bake_biome_family_dressing_tier(dat):
    """Author the shipped biome family dressing tier (issue #1295) from the reconciled corpora.

    Same shape as the coverage tier: 225 ACBK v1 chunk files plus a version marker in
    ue/Content/Mattekar/Rendition/BiomeFamilyDressing. A tier whose marker matches the producer
    (format, recipe tag, chunk side) and holds every chunk is kept; anything else rebakes the
    whole tier (about ten minutes on a 32-thread machine). The world production source is the
    one the coverage bake exports; it is re-exported here so this step stands on its own when
    the coverage tier was current and skipped."""
    tier_dir = biome_family_dressing.project_cache_directory(REPO)
    expected = biome_family_dressing.source_versions(REPO)
    if os.path.lexists(tier_dir):
        try:
            index = biome_family_dressing.build_index(tier_dir)
            if index.versions == expected:
                log("biome family dressing tier is current; skipping the tier bake")
                return 0
            log(f"biome family dressing tier at {tier_dir}: marker {index.versions} vs producer "
                f"{expected}; rebaking")
        except biome_family_dressing.BiomeFamilyDressingTierError as exc:
            log(f"biome family dressing tier at {tier_dir}: {exc}; rebaking")
    loose = os.path.join(REPO, "ue", "Content", "AcAssets")
    footprints = os.path.join(loose, "biome_scenery_footprints_v1.acbf")
    terrain = os.path.join(loose, "terrain_control.bin")
    for required in (footprints, terrain):
        if not os.path.isfile(required):
            log(f"--- bake biome family dressing tier: FAILED (missing reconciled input {required}) ---")
            return 1
    os.makedirs(WORLD_SOURCE_DIR, exist_ok=True)
    code = run_step(
        "export world biome production source",
        cookless_pack._datpipe(dat, ["export-biome-production-source", "--all", "--out", WORLD_SOURCE_DIR]),
        cwd=REPO)
    if code != 0:
        return code
    return run_step(
        "bake biome family dressing tier",
        [PY, "-B", FAMILY_DRESSING, os.path.join(WORLD_SOURCE_DIR, "biome_production_source_v1.acbs"),
         footprints, terrain, str(tier_dir), "--tier"],
        cwd=REPO)


def world_source_outdated():
    """Whether the world production source the town wear bake reads (exported here with --all) is
    missing or older than the loose export's own production source, which the cached export
    rewrites only when the DATs or datpipe change: then the saved one is from older inputs (#7306)."""
    from tools.biome import town_wear
    saved = os.path.join(REPO, town_wear.WORLD_PATHS["source"])
    loose = os.path.join(REPO, "ue", "Content", "AcAssets", "biome_production_source_v1.acbs")
    try:
        saved_at = os.stat(saved).st_mtime
    except OSError:
        return True
    try:
        return saved_at < os.stat(loose).st_mtime
    except OSError:
        return False  # no loose source to compare with; the bake's own input check reports it


def bake_biome_town_wear_tier(dat):
    """Author the shipped town wear tier (ADR 0030 section 15, issue #2620): one whole-world
    ACBW chunk plus a version marker in ue/Content/Mattekar/Rendition/BiomeTownWear. The scope is
    every town of the world town index; datpipe exports exactly those landblocks' building
    apertures, then the producer routes every town on all but one hardware thread (a few
    minutes). A tier whose marker matches the producer (format, wear recipe, town index) and
    binds is kept. Inputs: the world production source the coverage bake exported, and the
    reconciled footprints, terrain cut, terrain control and water masks."""
    from tools.biome import town_wear
    tier_dir = biome_town_wear.project_cache_directory(REPO)
    expected = biome_town_wear.source_versions(REPO)
    if os.path.lexists(tier_dir):
        try:
            index = biome_town_wear.build_index(tier_dir)
            # The marker binds the recipe and town index; the chunk binds its world inputs.
            stale = town_wear.stale_inputs(
                tier_dir / biome_town_wear.chunk_file_name(0x0000, expected.chunk_side),
                {key: os.path.join(REPO, value) for key, value in town_wear.WORLD_PATHS.items()})
            outdated = world_source_outdated()
            if index.versions == expected and not stale and not outdated:
                log("biome town wear tier is current; skipping the tier bake")
                return 0
            log(f"biome town wear tier at {tier_dir}: marker {index.versions} vs producer "
                f"{expected}, changed inputs {stale}, world source outdated {outdated}; rebaking")
        except (biome_town_wear.BiomeTownWearTierError, ValueError, OSError) as exc:
            log(f"biome town wear tier at {tier_dir}: {exc}; rebaking")
    # The coverage bake exports the world source, but skips it when its tier is current (a tier
    # copied from another checkout, #7306): export it here so this step stands on its own.
    if world_source_outdated():
        os.makedirs(WORLD_SOURCE_DIR, exist_ok=True)
        code = run_step(
            "export world biome production source",
            cookless_pack._datpipe(dat, ["export-biome-production-source", "--all", "--out", WORLD_SOURCE_DIR]),
            cwd=REPO)
        if code != 0:
            return code
    for key in ("source", "footprints", "cut", "control", "water"):
        required = os.path.normpath(os.path.join(REPO, town_wear.WORLD_PATHS[key]))
        if not os.path.isfile(required):
            log(f"--- bake biome town wear tier: FAILED (missing reconciled input {required}) ---")
            return 1
    words = os.path.normpath(os.path.join(REPO, town_wear.WORDS_PATH))
    if run_step("town wear scope", [PY, "-B", "-m", "tools.biome.town_wear", "scope", "--out", words],
                cwd=REPO) != 0:
        return 1
    code = run_step(
        "export town building apertures",
        cookless_pack._datpipe(dat, ["export-building-portals", "--words", words, "--out",
                                     os.path.dirname(os.path.normpath(os.path.join(REPO, town_wear.WORLD_PATHS["apertures"])))]),
        cwd=REPO)
    if code != 0:
        return code
    return run_step(
        "bake biome town wear tier",
        [PY, "-B", "-m", "tools.biome.town_wear", "tier", str(tier_dir)],
        cwd=REPO)


def reconcile_editor_content_and_map(dat, config="Development"):
    """Refresh the editor's Local content, publish its validated map pair, then author the
    shipped meshrep tier from the reconciled corpora."""
    reconcile_code = run_step(
        "cookless content reconcile",
        [PY, "-B", COOKLESS_PACK, "--editor-reconcile", "--dat", dat],
        cwd=REPO, success_codes=(0, EDITOR_RECONCILE_DEFERRED))
    if reconcile_code == EDITOR_RECONCILE_DEFERRED:
        log("editor content and world-map refresh deferred while Mattekar.uproject is open")
        return None
    if reconcile_code != 0:
        return "cookless content reconcile"
    # The map's building outlines (ACMP v2's ACMF): exported here for the editor's map only, never by the player's
    # cookless export (AGENTS.md "Hazards"), whose content the runtime streams does not need them.
    if run_step("export world map building footprints",
                cookless_pack._datpipe(dat, ["export-building-footprints", "--out", MAP_SOURCE]),
                cwd=REPO) != 0:
        return "export world map building footprints"
    if run_step("build editor world map",
                [PY, "-B", MAP_PACKER, "build",
                 "--source", MAP_SOURCE,
                 "--output", EDITOR_MAP_PACK,
                 "--identity", EDITOR_MAP_IDENTITY],
                cwd=REPO) != 0:
        return "build editor world map"
    if precompute_meshrep_cache(config) != 0:
        return "precompute meshrep cache"
    if bake_biome_ground_fields_tier() != 0:
        return "bake biome ground fields tier"
    if bake_biome_coverage_tier(dat) != 0:
        return "bake biome coverage tier"
    if bake_biome_family_dressing_tier(dat) != 0:
        return "bake biome family dressing tier"
    # After the coverage bake, whose world source export it reads.
    if bake_biome_town_wear_tier(dat) != 0:
        return "bake biome town wear tier"
    if run_step("bake Northern Direlands canyon tier",
                [PY, "-B", "-m", "tools.biome.canyon_tier"], cwd=REPO) != 0:
        return "bake Northern Direlands canyon tier"
    if run_step("bake tundra outcrop tier",
                [PY, "-B", "-m", "tools.biome.tundra_tier"], cwd=REPO) != 0:
        return "bake tundra outcrop tier"
    if run_step("bake Obsidian Plains tier",
                [PY, "-B", "-m", "tools.biome.obsidian_tier"], cwd=REPO) != 0:
        return "bake Obsidian Plains tier"
    if run_step("bake wetland banks tier",
                [PY, "-B", "-m", "tools.biome.wetland_tier"], cwd=REPO) != 0:
        return "bake wetland banks tier"
    if run_step("bake desert coast tier",
                [PY, "-B", "-m", "tools.biome.desert_coast_tier"], cwd=REPO) != 0:
        return "bake desert coast tier"
    if run_step("bake barren mountain tier",
                [PY, "-B", "-m", "tools.biome.barren_mountains_tier"], cwd=REPO) != 0:
        return "bake barren mountain tier"
    return None


class _Tee:
    """Write to several streams at once (breadcrumb log + console). Swallows per-stream
    errors so a null/absent console in the scheduled context can't break the run."""
    def __init__(self, *streams):
        self._streams = streams

    def write(self, s):
        for st in self._streams:
            try:
                st.write(s)
                st.flush()
            except Exception:
                pass

    def flush(self):
        for st in self._streams:
            try:
                st.flush()
            except Exception:
                pass

    # Delegate stream-identity queries to the real console (first stream) so a library
    # or a subprocess that inspects stdout (fileno/isatty/encoding) doesn't choke on the
    # tee. Guards against a future inherited-stdout subprocess (none today use it).
    def __getattr__(self, name):
        return getattr(self._streams[0], name)


def _enable_breadcrumb(name):
    """Tee stdout/stderr to ue/Saved/Logs/<name> so a crash BEFORE the summary log is
    written still leaves evidence (the behavior the old nightly.cmd gave the scheduled
    task), and so the bake-progress band can follow the run live. Best-effort."""
    try:
        os.makedirs(LOGS_DIR, exist_ok=True)
        fh = open(os.path.join(LOGS_DIR, name), "w",
                  encoding="utf-8", errors="replace")
        sys.stdout = _Tee(sys.stdout, fh)
        sys.stderr = _Tee(sys.stderr, fh)
    except OSError:
        pass


def log(msg):
    line = f"[setup_and_refresh] {msg}"
    print(line, flush=True)
    _log_lines.append(line)


def run_step(label, cmd, cwd=None, env=None, tail_lines=25, success_codes=(0,)):
    """Run one step, timing it and streaming its output; return its process exit code.

    The child's output is TEED: streamed live (an interactive bootstrap still shows progress)
    and the last `tail_lines` non-empty lines are kept -- appended to the summary log when the
    step FAILS. Without this a nightly failure is undiagnosable the next morning: the detailed
    logs rotate away (UE clobbers AC.log per editor run), and the summary only said
    "FAILED (exit 1)" -- seen 2026-07-02, when the static import died after 3457s and the
    cause was already gone by the time anyone looked."""
    log(f"=== {label} ===")
    log(f"    $ {' '.join(cmd)}")
    t0 = time.time()
    tail = deque(maxlen=tail_lines)
    try:
        # ASSUMPTION: a step must not leave a BACKGROUND process holding this stdout handle --
        # the line loop below runs to pipe EOF, which needs every inheriting writer to exit.
        # The current steps are safe (dotnet/MSBuild daemons detach with inheritance off; the
        # UE commandlet runs -notraceserver -nullrhi; verified in the PR #170 review). A future
        # step that daemonizes an inheriting child would hang the nightly here.
        p = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True,
                             encoding="utf-8", errors="replace")
        for line in p.stdout:
            print(line, end="", flush=True)  # live stream, as before
            s = line.rstrip()
            if s:
                tail.append(s)
        rc = p.wait()
    except FileNotFoundError as e:
        log(f"--- {label}: FAILED (not found: {e}) ---")
        return 127
    dt = time.time() - t0
    succeeded = rc in success_codes
    log(f"--- {label}: {'OK' if succeeded else f'FAILED (exit {rc})'} in {dt:.0f}s ---")
    if not succeeded and tail:
        log(f"    last {len(tail)} output line(s) of the failed step:")
        for s in tail:
            log(f"    | {s}")
    return rc


def build_host_binaries(msbuild):
    """Build the client-host binaries into a staging folder and promote them together.

    A failed build leaves bridge/Release holding the previous, mutually compatible set rather
    than a bridge and a host from two protocol versions. Returns whether the set was promoted."""
    release = os.path.join(REPO, "bridge", "Release")
    staging = os.path.join(release, "host-staging")
    outputs = []
    for project, binary in HOST_BUILDS:
        name = os.path.splitext(project)[0]
        symbols = os.path.splitext(binary)[0] + ".pdb"
        # The staging folder persists between runs: clear this build's outputs first, so a copy
        # left by an earlier run can never pass for what this build wrote.
        try:
            for leftover in (binary, symbols):
                if os.path.lexists(os.path.join(staging, leftover)):
                    os.remove(os.path.join(staging, leftover))
        except OSError as exc:
            log(f"cannot clear the staged {name} outputs ({exc}); keeping the previous host "
                "binaries together (non-fatal for assets).")
            return False
        if run_step(f"build {name}",
                    [msbuild, os.path.join(REPO, "bridge", project), "/p:Configuration=Release",
                     "/p:Platform=Win32", f"/p:OutDir={staging}{os.sep}", "/v:minimal",
                     "/nologo"], cwd=REPO) != 0:
            log(f"{name} build failed; keeping the previous host binaries together "
                "(non-fatal for assets).")
            return False
        # A build that succeeds without writing the binary named here (a project renamed its
        # output) must fail loudly: skipping it would leave the previous, stale one in place.
        if not os.path.isfile(os.path.join(staging, binary)):
            log(f"{name} built but wrote no {binary}; keeping the previous host binaries "
                "together (non-fatal for assets).")
            return False
        outputs.append(binary)
        if os.path.isfile(os.path.join(staging, symbols)):
            outputs.append(symbols)
    # Keep the previous set beside the live one until every copy lands, so a copy that fails
    # partway (a binary in use) restores the complete previous set instead of mixing two.
    previous = {}   # only completed backups: a partial one is never restored over its original
    added = []      # outputs the previous set did not have (a first build's symbols, say)
    try:
        for output in outputs:
            target = os.path.join(release, output)
            if os.path.isfile(target):
                shutil.copy2(target, target + ".previous")
                previous[target] = target + ".previous"
            else:
                added.append(target)
        for output in outputs:
            shutil.copy2(os.path.join(staging, output), os.path.join(release, output))
    except OSError as exc:
        for target, backup in previous.items():
            try:
                shutil.copy2(backup, target)
            except OSError:
                pass
        for target in added:
            try:
                os.remove(target)
            except OSError:
                pass
        log(f"host binary promotion failed ({exc}); restored the previous set.")
        return False
    finally:
        for output in outputs:
            try:
                os.remove(os.path.join(release, output + ".previous"))
            except OSError:
                pass
    return True


def find_msbuild():
    """Locate MSBuild.exe via vswhere (the bridge is an x86 MSBuild project). None if unavailable."""
    if not os.path.exists(VSWHERE):
        return None
    try:
        out = subprocess.run(
            [VSWHERE, "-latest", "-products", "*", "-requires", "Microsoft.Component.MSBuild",
             "-find", r"MSBuild\**\Bin\MSBuild.exe"],
            capture_output=True, text=True).stdout.strip().splitlines()
        return out[0] if out and os.path.exists(out[0]) else None
    except OSError:
        return None


def check_build_configuration(path):
    """Report missing build safeguards from UBT's XML elements, never its comments."""
    try:
        config = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as exc:
        return [f"{path}: cannot read UBT configuration ({exc}). "
                "Restore the checked-in project file. See docs/building-ue.md."]

    namespaces = {"ubt": "https://www.unrealengine.com/BuildConfiguration"}
    warnings = []
    provider = config.findtext("ubt:SourceFileWorkingSet/ubt:Provider", "", namespaces).strip()
    if provider != "None":
        warnings.append(
            f"{path}: set <SourceFileWorkingSet><Provider>None</Provider></SourceFileWorkingSet> "
            "to stop UBT's git-status probe; bUseAdaptiveUnityBuild=false does not stop it. "
            "See docs/building-ue.md.")
    compiler = config.findtext("ubt:WindowsPlatform/ubt:CompilerVersion", "", namespaces).strip()
    if not compiler:
        warnings.append(
            f"{path}: no WindowsPlatform/CompilerVersion value (use Latest; it floats to the "
            "newest non-banned MSVC and outranks stale AppData pins). See docs/building-ue.md.")
    return warnings


def stale_git_hooks():
    """The repo git hooks whose installed copy is missing or differs from tools/hooks/.
    Raises RuntimeError when core.hooksPath is tools/hooks itself (nothing to compare)."""
    _root, src_dir, dst_dir = install_hooks.hook_dirs(REPO)
    if install_hooks.hooks_dir_is_source(src_dir, dst_dir):
        raise RuntimeError(install_hooks.HOOKS_PATH_IS_SOURCE)
    return install_hooks.stale_hooks(src_dir, dst_dir)


def check_prereqs(auto_fix, config="Development"):
    """Verify externals. Auto-provision the cheap idempotent ones when auto_fix; otherwise just report.
    Returns (blocking: list[str], warnings: list[str]). `blocking` non-empty => cannot build/export."""
    blocking, warnings = [], []

    # Engine fork built (the heavy, deliberately-manual one-time step).
    if not os.path.exists(editor_exe(config)):
        blocking.append(
            "UE engine not built (missing " + editor_exe(config) + ").\n"
            "    One-time: gh repo clone lack435/UnrealEngine engine -b release\n"
            "      then:   engine\\Setup.bat  ->  engine\\GenerateProjectFiles.bat  ->  build MattekarEditor\n"
            "    (~130 GB, hours. See memory workspace-externals-setup / docs/setup.md.)")

    # Toolchain.
    if shutil.which("dotnet") is None:
        blocking.append("dotnet SDK not on PATH (needed to build/run datpipe). Install .NET 10 SDK.")
    if find_msbuild() is None:
        warnings.append("MSBuild not found via vswhere -- the bridge (x86) build will be skipped. "
                        "Install VS2022/2026 with C++ if you need the bridge DLL.")
    if not os.path.isfile(UPROJECT):
        blocking.append(f"missing UE project {UPROJECT} (wrong repo layout?).")

    # DAT source: prefer the permanent copy; auto-populate or repair it from retail.
    missing_cached = missing_required_dats(DAT_COPY)
    if missing_cached and os.path.isdir(DAT_RETAIL) and os.path.isfile(COPY_DATS):
        if auto_fix:
            log("prereq: DAT copy incomplete -> populating from retail via copy_dats.py")
            run_step("copy DATs", [PY, COPY_DATS])
            missing_cached = missing_required_dats(DAT_COPY)
        else:
            warnings.append(f"DAT copy {DAT_COPY} incomplete; run copy_dats.py "
                            f"(missing {', '.join(missing_cached)}).")
    missing_retail = missing_required_dats(DAT_RETAIL)
    if missing_cached and missing_retail:
        blocking.append(
            f"DAT inputs are incomplete: cache {DAT_COPY} is missing "
            f"{', '.join(missing_cached)}; retail {DAT_RETAIL} is missing "
            f"{', '.join(missing_retail)}.\n"
            "    Install the AC client, then run re/tools/copy_dats.py.")

    # git hooks (ASCII guard, pre-push content gate) -- cheap, auto-install. A copy that
    # differs from tools/hooks/ counts as missing: a stale pre-push skips the gate (GH #5017).
    try:
        stale = stale_git_hooks()
    except RuntimeError as exc:  # core.hooksPath is tools/hooks itself.
        stale = []
        warnings.append(str(exc))
    except (OSError, subprocess.SubprocessError) as exc:
        stale = []
        warnings.append(f"cannot compare the installed git hooks with tools/hooks/ ({exc}); "
                        "run: python tools/install_hooks.py")
    if stale:
        if auto_fix:
            log(f"prereq: git hook(s) {', '.join(stale)} missing or stale -> installing")
            run_step("install git hooks", [PY, INSTALL_HOOKS])
        else:
            warnings.append(f"git hook(s) {', '.join(stale)} missing or stale; "
                            "run: python tools/install_hooks.py")

    # Editor builds pass -project, so the checked-in project config overrides engine/user
    # settings. A full engine refresh provisions its own config before building Program tools.
    # Verify and warn only; do not require a redundant machine-local engine file or auto-write.
    warnings.extend(check_build_configuration(os.path.join(
        REPO, "ue", "Saved", "UnrealBuildTool", "BuildConfiguration.xml")))
    return blocking, warnings


# --------------------------------------------------------------------------------------------------
# Main
# --------------------------------------------------------------------------------------------------

def dat_dir():
    return DAT_COPY if not missing_required_dats(DAT_COPY) else DAT_RETAIL


def _mark_engine_refresh_pending(revision):
    """Persist a retry marker before the full engine refresh starts."""
    try:
        os.makedirs(os.path.dirname(ENGINE_REFRESH_PENDING), exist_ok=True)
        with open(ENGINE_REFRESH_PENDING, "w", encoding="ascii") as fh:
            fh.write(revision + "\n")
        return True
    except OSError as exc:
        log(f"WARNING: could not persist the pending engine refresh marker ({exc}).")
        return False


def _clear_engine_refresh_pending():
    try:
        os.remove(ENGINE_REFRESH_PENDING)
    except FileNotFoundError:
        pass
    except OSError as exc:
        log(f"WARNING: could not clear the pending engine refresh marker ({exc}); "
            "the next refresh may rebuild the engine again.")


class NightlySkip(Exception):
    """A scheduled refresh should stop cleanly because the checkout is busy."""


def require_nightly_idle():
    """Fail closed before starting nightly work or pulling either checkout."""
    try:
        branch = subprocess.run(["git", "branch", "--show-current"], cwd=REPO,
                                capture_output=True, text=True, check=True, timeout=25).stdout.strip()
        # The release runbook keeps a detached pin or hotfix branch for the whole cut.
        if not branch or branch.startswith("release/"):
            raise NightlySkip("a release may be in progress (detached HEAD or release branch).")
        if branch != "main":
            raise NightlySkip(f"the project checkout is on '{branch}'; the nightly requires main.")
        status = subprocess.run(["git", "status", "--porcelain", "--untracked-files=normal"], cwd=REPO,
                                capture_output=True, text=True, check=True, timeout=25).stdout
        if status.strip():
            raise NightlySkip("the project checkout has local changes.")
        if cookless_pack._editor_holds_project(strict=True):
            raise NightlySkip("an editor holds this checkout's Mattekar.uproject.")
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        raise NightlySkip(f"could not confirm the project checkout is idle ({exc}).") from exc


def sync_engine_checkout(*, nightly=False):
    """Fast-forward an existing engine checkout without disturbing local engine work.

    Return True when the caller must run the full engine refresh: HEAD advanced now, or
    a previous full refresh failed and left its retry marker. The marker is considered only
    after the release-branch and clean-tree guards pass, so feature branches remain untouched.

    Untracked files are intentionally ignored here: source-engine installs commonly carry
    machine-local Marketplace plugins such as RiderLink. Git still refuses the pull if an
    incoming tracked path would overwrite one of them.
    """
    if not os.path.exists(os.path.join(ENGINE, ".git")):
        log(f"WARNING: engine checkout metadata is missing under {ENGINE}; not syncing engine.")
        return False

    git_env = os.environ.copy()
    git_env.update({"GIT_TERMINAL_PROMPT": "0", "GCM_INTERACTIVE": "never"})
    try:
        branch_result = subprocess.run(
            ["git", "branch", "--show-current"], cwd=ENGINE,
            capture_output=True, text=True, env=git_env)
    except OSError as exc:
        log(f"WARNING: could not run git for the engine checkout ({exc}); not syncing engine.")
        return False
    if branch_result.returncode != 0:
        log("WARNING: could not determine the engine branch; not syncing engine.")
        return False
    branch = branch_result.stdout.strip()
    if branch != ENGINE_BRANCH:
        log(f"WARNING: engine checkout is on '{branch or 'DETACHED HEAD'}', not "
            f"'{ENGINE_BRANCH}'; not switching or pulling it.")
        return False

    try:
        tracked_status = subprocess.run(
            ["git", "status", "--porcelain", "--untracked-files=no"], cwd=ENGINE,
            capture_output=True, text=True, env=git_env)
    except OSError as exc:
        log(f"WARNING: could not inspect the engine checkout ({exc}); not syncing engine.")
        return False
    if tracked_status.returncode != 0:
        log("WARNING: could not inspect engine tracked changes; not syncing engine.")
        return False
    if tracked_status.stdout.strip():
        log("WARNING: engine checkout has tracked local changes; not pulling or overwriting them.")
        return False
    try:
        old_head = subprocess.run(
            ["git", "rev-parse", "HEAD"], cwd=ENGINE,
            capture_output=True, text=True, env=git_env)
    except OSError as exc:
        log(f"WARNING: could not inspect the engine revision ({exc}); not syncing engine.")
        return False
    if old_head.returncode != 0:
        log("WARNING: could not determine the engine revision; not syncing engine.")
        return False

    if nightly:
        require_nightly_idle()
    if run_step(
            f"git pull engine/{ENGINE_BRANCH}",
            ["git", "pull", "--ff-only", "origin", ENGINE_BRANCH], cwd=ENGINE,
            env=git_env) != 0:
        log("engine git pull failed (offline/diverged?); continuing with the current engine tree.")
        return False
    try:
        new_head = subprocess.run(
            ["git", "rev-parse", "HEAD"], cwd=ENGINE,
            capture_output=True, text=True, env=git_env)
    except OSError as exc:
        log(f"WARNING: engine pull completed but its new revision could not be read ({exc}).")
        return False
    if new_head.returncode != 0:
        log("WARNING: engine pull completed but its new revision could not be read.")
        return False
    advanced = old_head.stdout.strip() != new_head.stdout.strip()
    if advanced:
        log(f"engine advanced {old_head.stdout.strip()[:12]} -> {new_head.stdout.strip()[:12]}; "
            "running the full dependency/tool refresh.")
        _mark_engine_refresh_pending(new_head.stdout.strip())
    elif os.path.isfile(ENGINE_REFRESH_PENDING):
        log("a previous full engine refresh did not complete; retrying it.")
    return advanced or os.path.isfile(ENGINE_REFRESH_PENDING)


def prepare_manual_project_sync():
    """Keep the manual refresh's advisory editor check and clean-tree switch to main."""
    branch = subprocess.run(["git", "branch", "--show-current"], cwd=REPO,
                            capture_output=True, text=True).stdout.strip()
    if cookless_pack._editor_holds_project():
        log(f"WARNING: an editor holds Mattekar.uproject; not switching or pulling the project "
            f"or engine checkouts (a half checkout otherwise) -- exports will reflect the "
            f"current tree ('{branch or 'DETACHED HEAD'}'). Close the editor before the nightly.")
        return False
    dirty = subprocess.run(["git", "status", "--porcelain"], cwd=REPO,
                           capture_output=True, text=True).stdout.strip() != ""
    if branch != "main":
        if dirty:
            log(f"WARNING: checkout is on '{branch or 'DETACHED HEAD'}' with LOCAL CHANGES; not "
                "switching to main -- exports will reflect this tree, NOT main.")
        elif run_step("git checkout main", ["git", "checkout", "main"], cwd=REPO) != 0:
            log("WARNING: could not switch to main; exports will reflect the current tree.")
    return True


def sync_checkouts(*, nightly=False):
    """Sync the project and engine. Return whether the engine needs a full refresh."""
    if nightly:
        require_nightly_idle()
    elif not prepare_manual_project_sync():
        return False
    if run_step("git pull", ["git", "pull", "--ff-only"], cwd=REPO) != 0:
        log("git pull failed (offline/diverged?); continuing with the current tree.")

    # The engine is a separate, gitignored repository. Existing machines must refresh it
    # independently; build_engine.py only clones a missing checkout and otherwise builds the
    # revision already present. Preserve feature branches and tracked local work.
    return sync_engine_checkout(nightly=nightly)


def _clean_tracking_checkout(root, branch, *, tracked_only=False):
    status = ["git", "status", "--porcelain"]
    if tracked_only:  # the engine intentionally carries local plugins
        status.append("--untracked-files=no")
    for args, expected in ((status, ""), (["git", "branch", "--show-current"], branch)):
        result = subprocess.run(args, cwd=root, capture_output=True, text=True, check=True)
        if result.stdout.strip() != expected:
            return False
    revisions = subprocess.run(["git", "rev-parse", "HEAD", f"refs/remotes/origin/{branch}"],
                               cwd=root, capture_output=True, text=True, check=True).stdout.split()
    return len(revisions) == 2 and revisions[0] == revisions[1]


def prewarm_shipping():
    """Warm the existing Shipping build targets after a successful nightly refresh."""
    try:
        if (cookless_pack._editor_holds_project(strict=True) or not _clean_tracking_checkout(REPO, "main")
                or not _clean_tracking_checkout(ENGINE, ENGINE_BRANCH, tracked_only=True)):
            log("Shipping prewarm skipped: close the editor and sync the clean project and engine trees.")
            return
        project_dir = os.path.dirname(UPROJECT)
        remote_ini = f"-remoteini={project_dir}"
        targets = {"Mattekar": [f"-Project={UPROJECT}", remote_ini],
                   "BootstrapPackagedGame": [], "CrashReportClient": [remote_ini]}
        for target, options in targets.items():
            command, env = run_ubt.invocation(REPO, [target, "Win64", "Shipping", *options, "-WaitMutex"],
                                             runubt=RUNUBT)
            if run_step(f"prewarm Shipping {target}", command, cwd=REPO, env=env) != 0:
                log("WARNING: Shipping prewarm failed; the release build will compile what it needs.")
                return
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        log(f"WARNING: Shipping prewarm skipped ({exc}); the release build will compile what it needs.")


def fetch_music_bank():
    """ADR 0048: fetch the recordings the checkout's manifest names that are missing or changed
    (a hash check and no network when the bank is complete). It needs the art repository's
    credential, so like bootstrap it only warns: without the bank everything but music works.
    A checkout without the fetch tool (the public mirror) skips it."""
    if not os.path.isfile(FETCH_MUSIC_BANK):
        return
    if run_step("fetch music bank", [PY, "-m", "tools.music.fetch_bank"], cwd=REPO) != 0:
        log("WARNING: music bank not fetched -- the game runs without music until it is. Add the "
            "art repository credential (docs/setup.md) and run `py -m tools.music.fetch_bank`.")


def fetch_item_icons():
    """ADR 0051: fetch the item icon textures the checkout's provenance.json pins that are missing or
    changed (a hash check and no network when they are all present). Like the music bank it only warns:
    without them the inventory shows retail icons. The public mirror has no fetch tool and skips it."""
    if not os.path.isfile(FETCH_ITEM_ICONS):
        return
    if run_step("fetch item icons", [PY, "-m", "tools.interface_art.fetch_item_icons"], cwd=REPO) != 0:
        log("WARNING: item icon textures not fetched -- the inventory shows retail icons until they are. Add "
            "the art repository credential (docs/setup.md) and run `py -m tools.interface_art.fetch_item_icons`.")


def fetch_item_payloads():
    """ADR 0052: fetch the item payload files the checkout's Items/manifest.json pins that are missing or
    changed. Like the icons it only warns: without them items draw their retail meshes. The public mirror has
    no fetch tool and skips it."""
    if not os.path.isfile(FETCH_ITEM_PAYLOADS):
        return
    if run_step("fetch item payloads", [PY, "-m", "tools.items.fetch_payloads"], cwd=REPO) != 0:
        log("WARNING: item payloads not fetched -- items draw their retail meshes until they are. Add the art "
            "repository credential (docs/setup.md) and run `py -m tools.items.fetch_payloads`.")


def fetch_worn_payloads():
    """ADR 0056: fetch the promoted worn payload files the checkout's Worn/manifest.json pins that are missing or
    changed. It only warns: without them worn clothing draws Restored."""
    if not os.path.isfile(FETCH_WORN_PAYLOADS):
        return
    if run_step("fetch worn payloads", [PY, "-m", "tools.garments.fetch_payloads"], cwd=REPO) != 0:
        log("WARNING: worn payloads not fetched -- worn clothing draws Restored until they are. Add the art "
            "repository credential (docs/setup.md) and run `py -m tools.garments.fetch_payloads`.")


def fetch_ace_world():
    """Bring the ACE world database dump up to the latest ACE-World-16PY-Patches release and reindex it
    (tools/ace_world.py; one API request and no download when current). Like the art fetches it only
    warns: without it only the weenie lookups and the icon ranking stop working."""
    if not os.path.isfile(ACE_WORLD):
        return
    if run_step("fetch ACE world database", [PY, "-B", "-m", "tools.ace_world", "fetch"], cwd=REPO) != 0:
        log("WARNING: ACE world database not refreshed -- weenie lookups use the previous dump, or fail without "
            "one. Run `py -m tools.ace_world fetch` when GitHub is reachable.")


def main():
    ap = argparse.ArgumentParser(description="Set up / refresh an AC dev machine (bootstrap + nightly).")
    ap.add_argument("--check", action="store_true", help="prerequisites only: report and exit (no builds)")
    ap.add_argument("--config", default="Development", help="UE build config (default Development)")
    ap.add_argument("--nightly-log", action="store_true",
                    help=f"tee console to ue/Saved/Logs/{NIGHTLY_LOG_NAME} (scheduled runs); "
                         f"other runs tee to {LIVE_LOG_NAME}")
    args = ap.parse_args()
    if not args.check or args.nightly_log:
        _enable_breadcrumb(NIGHTLY_LOG_NAME if args.nightly_log else LIVE_LOG_NAME)
    try:
        return refresh(args)
    except NightlySkip as exc:
        log(f"Nightly skipped: {exc}")
        return 0


def refresh(args):
    started = datetime.now(timezone.utc)
    log(f"start {started.isoformat()}  (config={args.config}, dat={dat_dir()})")
    if args.nightly_log:
        require_nightly_idle()

    # --- Deliverable 0: prerequisites ---
    blocking, warnings = check_prereqs(auto_fix=not args.check, config=args.config)
    for w in warnings:
        log(f"PREREQ WARNING: {w}")
    if blocking:
        for b in blocking:
            log(f"PREREQ MISSING: {b}")
        log("prerequisites not satisfied; aborting.")
        return 2
    log("prerequisites OK" + (" (report only)" if args.check else ""))
    if args.check:
        return 0

    # --- runtime pre-flight (never kill the client -- that locks the account server-side) ---
    bridge_locked = bridge_dll_locked()
    if bridge_locked:
        log("NOTE: a running client has this checkout's bridge DLL loaded; skipping the bridge "
            "build (the remaining builds continue; the client is never killed).")

    msbuild = find_msbuild()
    failures = []        # steps a scheduler should hear about
    datpipe_ok = True

    # --- phase 1: sync to main (advisory) ---
    engine_refresh_needed = sync_checkouts(nightly=args.nightly_log)
    fetch_music_bank()   # not counted as a failure: needs a credential, only music depends on it
    fetch_item_icons()   # likewise: without them the inventory shows retail icons
    fetch_item_payloads()  # likewise: without them items draw their retail meshes
    fetch_worn_payloads()  # likewise: without them worn clothing draws Restored
    fetch_ace_world()    # likewise: without it only the weenie lookups and the icon ranking stop

    # --- phase 2: build ---
    if run_step("build datpipe", ["dotnet", "build", os.path.join(REPO, "datpipe"), "-c", "Release"],
                cwd=REPO) != 0:
        failures.append("build datpipe"); datpipe_ok = False

    if engine_refresh_needed:
        if run_step("refresh UE engine revision",
                    [PY, BUILD_ENGINE, "--skip-clone", "--config", args.config],
                    cwd=REPO) != 0:
            failures.append("refresh UE engine revision")
        else:
            _clear_engine_refresh_pending()
    else:
        try:
            ubt_cmd, ubt_env = run_ubt.invocation(
                REPO, ["MattekarEditor", "Win64", args.config,
                       f"-project={UPROJECT}", "-WaitMutex"], runubt=RUNUBT)
        except (OSError, ValueError) as exc:
            log(f"build UE editor launcher failed: {exc}")
            failures.append("build UE editor")
        else:
            if run_step("build UE editor", ubt_cmd, cwd=REPO, env=ubt_env) != 0:
                failures.append("build UE editor")

    if not bridge_locked and msbuild is not None:
        build_host_binaries(msbuild)   # not counted as a failure: not needed to import
    else:
        log("skipping bridge build (bridge DLL in use or MSBuild unavailable).")

    # Cookless content reconcile -- the nightly is the per-machine RECONCILER (docs/asset-pipeline.md).
    # It runs the FULL cookless export (fingerprint-gated: a no-op when the DATs, datpipe binary, and
    # tree are unchanged) and reassembles the editor Local set against the CHECKED-IN Base identity, so
    # every machine converges to identical editor content for the same DATs + commit. A machine that
    # generated only part of the content while iterating that day is reconciled to the full set here,
    # instead of appearing to work off whatever a stray script left behind. No cook: the editor renders
    # authored assets from /Game and the native bootstrap tolerates a missing/renamed cooked Base
    # container (the GIsEditor fail-open); the player stage/Base stays a separate developer command.
    if datpipe_ok:
        failed_refresh = reconcile_editor_content_and_map(dat_dir(), args.config)
        if failed_refresh is not None:
            failures.append(failed_refresh)
    else:
        log("skipping cookless content reconcile (datpipe build failed).")

    if args.nightly_log and not failures:
        prewarm_shipping()

    # --- summary ---
    dt = (datetime.now(timezone.utc) - started).total_seconds()
    log(f"DONE with FAILURES in {dt:.0f}s: {', '.join(failures)}" if failures
        else f"DONE ok in {dt:.0f}s")
    try:
        os.makedirs(LOGS_DIR, exist_ok=True)
        with open(os.path.join(LOGS_DIR, f"setup_refresh_{started.strftime('%Y%m%d_%H%M%S')}.log"),
                  "w", encoding="ascii", errors="replace") as fh:
            fh.write("\n".join(_log_lines) + "\n")
    except OSError as e:
        log(f"(could not write summary log: {e})")

    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
