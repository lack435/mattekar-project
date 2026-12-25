r"""Run the static asset import SHARDED across N parallel editor commandlets.

The fresh static import is file-partitionable: DDC is content-keyed, per-model
destination directories are disjoint, and manifests merge. Therefore N commandlets
each importing every Nth glTF cut the wall time toward 1/N. Three phases:

  1. HARVEST (solo)  -- one commandlet with AC_IMPORT_HARVEST_ONLY=1 builds/refreshes the
                        shared material/texture harvest; workers must never race on it.
  2. WORKERS (xN)    -- N commandlets with AC_IMPORT_SHARD=i/N. Each imports its stride of
                        the setup/gfxobj/envcell lists and writes its model maps + hashes
                        to .shard<i> files; worker 0 additionally runs every singleton
                        pass (landblocks, terrain, manifest copies, overrides, particles).
  3. MERGE           -- union the .shard<i> maps/hashes back into the canonical
                        manifests, then apply explicit removal tombstones.

Every phase runs under
proc_telemetry memory/wall monitoring with a conservative simultaneous-peak aggregate;
each worker's completion is validated against its import-detail.v2 report status (UE can
exit 0 after a handled startup crash -- a return code alone is a false-zero trap); a
`-ddc=Cold` request is rewritten to one unique per-run Zen sandbox shared by harvest and
all workers (concurrent stock Cold processes flush and terminate each other's server);
and a crash-survivable JSON run report is flushed per phase. This is the machinery a
concurrency/memory sweep reads to size worker count for the available RAM and CPU capacity.

Usage (editor CLOSED; system python):
  py tools/import_shard_static.py [--workers 3] [--config Development] [--force] [-- <ue args>]
Extra args after `--` (e.g. -ddc=Cold) are forwarded to every commandlet.

GFX (import_gfx.py) is a separate importer and is out of scope here (static only).

Exit codes: 0 ok; 1 a worker failed (merge still runs for the survivors' shards --
completed work is kept; a re-run imports only what's missing); 2 bad input/editor open.
"""
import argparse
import concurrent.futures
import datetime
import glob
import json
import os
import socket
import sys
import time
import uuid

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(REPO, "ue", "Tools"))
from manifest_io import (read_json_manifest,  # noqa: E402
                         write_json_atomic)
import proc_telemetry  # noqa: E402
import ddc_identity  # noqa: E402
from import_assets_cold import (ac_editor_running, editor_exe,  # noqa: E402
                                ensure_shared_materials, preclear as solo_preclear)

UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")
IMPORT_SCRIPT = os.path.join(REPO, "ue", "Tools", "import_assets.py")
MANIFESTS = os.path.join(REPO, "ue", "Content", "AcAssets", "manifests")
LOGS_DIR = os.path.join(REPO, "ue", "Saved", "Logs")
# Model maps run_pass writes (each with a sibling .hashes file). Landblocks ride worker 0.
MERGE_MAPS = ("setup_meshes.json", "envcell_meshes.json", "landblock_meshes.json")


def log(msg):
    print(f"[import_shard] {msg}", flush=True)


# --- worker-count auto-sizing (player-install path) -------------------------------------------
# Size to the machine in hand: use more workers when RAM is available, drop to solo on a small
# (e.g. 16 GiB) box -- the two goals the maintainer set. Sizing is the MIN of two bounds:
#   * by RAM: (available_physical - reserve) // per_worker. AVAILABLE physical (a loaded machine
#             shards less), minus a reserve kept free for the OS + shared Zen server + transient
#             pressure over the multi-minute run (available is a point-in-time snapshot).
#   * by CPU: cpus // 4 -- leave cores for each worker's ShaderCompileWorker/Zen children.
# then floored at 1 (== the solo importer, the graceful low-RAM degrade) and capped at WORKER_CAP
# (the sweep's wall plateau -- >3 workers bought ~0 wall, so more RAM there would be spent for
# nothing). There is no fixed private-bytes ceiling. Full-cold measurements use about
# 10-11 GiB per worker including child processes, so the per-worker estimate rounds up
# for headroom. The sweep's warm/scoped/editor-only ~6 GiB would understate that need.
# The full-cold estimate is what makes a 16 GiB machine fall to solo.
# All four constants are env-overridable so a specific fleet can be tuned without a code change.
def _env_int(name, default):
    """Positive int from env, or the default -- a bad/absent value must not brick module import."""
    try:
        v = int(os.environ[name])
        return v if v >= 1 else default
    except (KeyError, ValueError, TypeError):
        return default


WORKER_CPU_DIVISOR = _env_int("AC_SHARD_CPU_DIVISOR", 4)
WORKER_GIB_PER_WORKER = _env_int("AC_SHARD_GIB_PER_WORKER", 12)  # full-cold estimate, including children
WORKER_RAM_RESERVE_GIB = _env_int("AC_SHARD_RAM_RESERVE_GIB", 4)  # OS + shared Zen headroom
# WALL plateau (the sweep saw >3 buy ~0 wall). It bounds CONCURRENCY, not memory: cap*per_worker
# (~36 GiB at defaults) is an ESTIMATE, not an enforced ceiling -- a worker can exceed its budget,
# the cap is env-overridable, and an explicit --workers bypasses sizing entirely. Sizing is
# therefore best-effort, not crash-safe: on a machine whose commit limit / pagefile is exhausted an
# editor allocation can still fail. There is no runtime memory backstop or adaptive backoff.
WORKER_CAP = _env_int("AC_SHARD_WORKER_CAP", 3)


def plan_worker_count(cpus, avail_ram_bytes, cap=WORKER_CAP):
    """Pure: choose a worker count from logical CPUs and AVAILABLE physical RAM -- min(by-RAM,
    by-CPU), floor 1 (solo), capped at `cap` (the wall plateau). Scales UP with available RAM (no
    hard memory ceiling) but a realistic per-worker budget makes a small box degrade to solo. Any
    input that cannot be read as a finite number degrades to solo rather than over-committing a
    machine we could not measure -- the fail-safe direction."""
    try:
        cpus = max(1, int(cpus))
        avail_gib = max(0, int(avail_ram_bytes)) / (1024 ** 3)
        cap = max(1, int(cap))
    except (TypeError, ValueError, OverflowError):
        return 1
    usable_gib = max(0.0, avail_gib - WORKER_RAM_RESERVE_GIB)
    by_cpu = cpus // WORKER_CPU_DIVISOR
    by_ram = int(usable_gib // WORKER_GIB_PER_WORKER)
    # Floor 1: when even one worker's budget does not fit (small box), fall to a SINGLE worker. That
    # is EXPECTED to be comparable to the existing non-sharded importer (both do the same work; the
    # N=1 sharded path just splits harvest/model/singleton into SEQUENTIAL commandlets, so peak
    # memory should be ~= the solo importer's peak) -- but this is UNVERIFIED on a real 16 GiB box,
    # so treat 16 GiB safety as a follow-up measurement, not a guarantee. detect_worker_count logs
    # when RAM forced solo, so a tight install is diagnosable.
    return max(1, min(by_cpu, by_ram, cap))


def detect_worker_count(cap=WORKER_CAP):
    """plan_worker_count against the live machine. os.cpu_count() + proc_telemetry.sample_system()'s
    GlobalMemoryStatusEx (psutil is absent in the bundle). Any missing reading -> solo. Logs the
    inputs and the choice so a slow (solo-degraded) install is diagnosable from the run log.

    Detect this as LATE as possible -- ideally right before spawning workers, after the solo harvest
    has run and released its memory -- so the available-RAM snapshot reflects the state the workers
    will actually contend for, not the orchestrator's start."""
    cpus = os.cpu_count() or 1
    sysmem = proc_telemetry.sample_system()   # None off-Windows or on query failure
    avail = sysmem.get("system_available_physical_bytes") if sysmem else None
    workers = plan_worker_count(cpus, avail if avail is not None else 0, cap=cap)
    avail_gib = round(avail / (1024 ** 3), 1) if isinstance(avail, int) else "unavailable"
    log(f"auto-sized to {workers} worker(s): cpus={cpus}, available_ram_gib={avail_gib}, "
        f"reserve={WORKER_RAM_RESERVE_GIB} GiB, per_worker={WORKER_GIB_PER_WORKER} GiB, cap={cap}"
        + ("  (no RAM reading -> solo fail-safe)" if avail is None else ""))
    return workers


def _base_command(exe):
    return [exe, UPROJECT, "-run=pythonscript", f"-script={IMPORT_SCRIPT}",
            "-unattended", "-nullrhi", "-stdout", "-notraceserver"]


def _available_loopback_port(excluded):
    """Ask Windows for an unused loopback port. The MCP editor plugin is enabled in the uproject
    and binds one port even in a commandlet; -DisablePlugins CANNOT override an explicit uproject
    entry, so N concurrent editors sharing the default port make
    every instance but one log an Error that the pythonscript commandlet turns into exit 1. Give
    each its own port instead."""
    for _attempt in range(128):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
            listener.bind(("127.0.0.1", 0))
            port = listener.getsockname()[1]
        if port not in excluded:
            return port
    raise RuntimeError("could not reserve a distinct editor MCP port")


# A sandbox server stops whichever server holds its port, and an open editor's own cache is a sandbox too
# (DefaultEngine.ini [DerivedDataCacheStores], #9388): a cold run asks for another port.
_COLD_PORT_ARG = "-ini:Engine:[Zen.AutoLaunch]:DesiredPort=8578"


def _rewrite_cold_ddc(passthrough, sandbox):
    """Rewrite a `-ddc=Cold` request to one unique ZenLocal sandbox shared by harvest + workers.

    Stock `-ddc=Cold` flushes and owns the ONE fixed 'Cold' Zen sandbox, so concurrent Cold
    commandlets terminate each other's server. A unique run sandbox is already empty (so it
    delivers the requested cold cache without Flush=true) and is safely shared across processes --
    and harvest and the workers MUST share it, or the workers cook against a DDC that lacks what
    harvest produced. Returns (rewritten_args, replaced?)."""
    out, replaced = [], False
    for arg in passthrough:
        if arg.lower() == "-ddc=cold":
            out.append(f"-ddc=(ZenLocal(Sandbox={sandbox}))")
            replaced = True
        else:
            out.append(arg)
    return out, replaced


def _detail_report_path(kind):
    return os.path.join(LOGS_DIR, f"import_static_shard_detail_{kind}.json")


def _detail_ok(path):
    """Validate a worker's import-detail.v2 report: it must exist, have finished status='ok', AND
    have no sub-pass that raised (status='failed'). UE's process exit code is a false-zero after a
    handled startup crash; the detail report is finalized to 'ok' only when import_assets.py actually
    completed (import_detail.py:236), and any pass that raised is recorded failed (import_detail.py:277).

    LIMITATION: a StaticMesh that fails to import is LOGGED and the pass continues without raising, so
    it does not surface here -- run_pass simply records fewer entries. Full per-asset coverage
    (imported+skipped == expected) needs a
    datpipe-emitted static catalog with importable flags; that reconciliation is a follow-on."""
    if not os.path.isfile(path):
        return False, "no import-detail report written (worker exited before the importer finished)"
    try:
        with open(path, "r", encoding="utf-8") as fh:
            report = json.load(fh)
    except (OSError, ValueError) as exc:
        return False, f"unreadable import-detail report: {exc}"
    status = report.get("status")
    if status != "ok":
        return False, f"import-detail status is {status!r}, not 'ok'"
    failed = [p.get("name") for p in report.get("singleton_passes", [])
              if isinstance(p, dict) and p.get("status") == "failed"]
    if failed:
        return False, f"import-detail records failed pass(es): {', '.join(map(str, failed))}"
    # Coverage: every model family's source files must be accounted for (imported+skipped+empty ==
    # total). A shortfall is a silently-partial import -- a StaticMesh that failed to import is
    # logged but does not flip status, so this is the check that catches it. Validate the fields
    # strictly (a malformed/mis-counted entry must fail, not be skipped) and RECOMPUTE the sum rather
    # than trust the stored `accounted`.
    coverage = report.get("coverage")
    if not isinstance(coverage, list):
        return False, "import-detail 'coverage' is missing or malformed"
    for cov in coverage:
        if not isinstance(cov, dict):
            return False, f"malformed coverage entry: {cov!r}"
        fam = cov.get("family")
        vals = {k: cov.get(k) for k in ("total", "imported", "skipped", "empty")}
        if not all(isinstance(v, int) and v >= 0 for v in vals.values()):
            return False, f"coverage entry for {fam!r} has non-integer/negative fields: {vals}"
        accounted = vals["imported"] + vals["skipped"] + vals["empty"]
        if accounted != vals["total"]:
            return False, (f"coverage mismatch in {fam!r}: imported+skipped+empty="
                           f"{accounted} != total={vals['total']} "
                           f"({vals['total'] - accounted} source file(s) unresolved)")
    return True, None


def _detail_coverage(path):
    """The per-family coverage list from a worker's import-detail report ([] if unreadable). Lets a
    consumer verify WHICH families a worker actually imported vs hash-skipped -- e.g. that a
    setup-only measurement did not silently import gfxobjs/envcells on some other tree state."""
    try:
        with open(path, "r", encoding="utf-8") as fh:
            report = json.load(fh)
    except (OSError, ValueError):
        return []
    cov = report.get("coverage")
    return cov if isinstance(cov, list) else []


def clear_stale_shards():
    """Delete leftover READABLE .shard*.json before spawning workers. A crashed prior run (or one
    with more workers) leaves shard files that carry a full canonical SNAPSHOT of their day --
    merging one later would resurrect since-deleted entries. Fresh run, clean slate.

    But NEVER delete a file we cannot parse: a prior merge deliberately RETAINS unreadable shards/
    tombstones (their disjoint updates/removals were not applied), and silently wiping them here
    would make that loss permanent -- an unreadable tombstone for a source file dropped from the
    export can't be regenerated by run_pass. Leave unreadable files in place (loudly) for manual
    recovery; they are excluded from the fresh workers' output because workers write their own
    shard<i> names, and the next merge will again retain-and-flag them until resolved."""
    stale = set(glob.glob(os.path.join(MANIFESTS, "*.shard*.json")))
    stale.update(glob.glob(os.path.join(MANIFESTS, "*.removed.shard*.json")))
    removed, retained = 0, 0
    for sp in stale:
        try:
            with open(sp, encoding="utf-8") as f:
                json.load(f)
        except (OSError, ValueError):
            retained += 1
            log(f"WARNING: NOT clearing unreadable shard file {sp} (retained from a prior "
                "incomplete merge; recover or delete it manually)")
            continue
        os.remove(sp)
        removed += 1
    if removed or retained:
        log(f"cleared {removed} stale shard file(s)"
            + (f"; RETAINED {retained} unreadable" if retained else ""))


# Solo import_assets.py builds each canonical map by iterating sorted(glob(<family>)) and appending,
# so a map's on-disk KEY ORDER is: each family's keys in sorted-source order, with families in the
# order main() calls run_pass. setup_meshes.json holds TWO families -- setups THEN gfxobjs (the
# run_pass("setups") / run_pass("gfxobjs") calls in import_assets.py main()) -- in one additive map.
# The sharded workers each import a stride and the merge
# unions their shard files in shard-INDEX order, so the merged key order differs both from solo and
# between worker counts. Because the manifests stage byte-for-byte into pakchunk1 (manifest_io
# BYTE-FORMAT NOTE), that ordering is part of the chunk hash -- and auto-sizing hands different players
# different N. Reorder the merged map to this canonical source order before writing: it reproduces
# solo's order exactly (solo's insertion order IS sorted-source order), so a solo cook, any worker
# count, and a solo fallback over a partial shard run all converge to byte-identical manifests. Keyed
# by the map basename, shared by the .json and its .hashes.json sibling (both keyed by the same id).
CANONICAL_ORDER_SOURCES = {
    "setup_meshes": ("setup_0x*.gltf", "gfxobj_0x*.gltf"),
    "envcell_meshes": ("envcell_0x*.gltf",),
    "landblock_meshes": ("land_0x*.gltf",),
}


def _canonical_key_order(map_base, src):
    """The key order solo import_assets.py writes for `map_base`: each family's manifest key (the
    glTF basename minus its family prefix, e.g. gfxobj_0x0100AA -> 0x0100AA) in sorted-source order,
    families concatenated in solo's run_pass call order. Unknown map_base -> [] (caller then falls
    back to plain sorted order, still deterministic)."""
    order = []
    for pattern in CANONICAL_ORDER_SOURCES.get(map_base, ()):
        for f in sorted(glob.glob(os.path.join(src, pattern))):
            order.append(os.path.splitext(os.path.basename(f))[0].split("_", 1)[1])
    return order


def _reorder_to_solo(merged, existing_order, canonical_order):
    """Reorder `merged` to match what solo import_assets.py would write, in BOTH modes:
      * existing keys keep their prior on-disk order (`existing_order`) -- solo run_pass leaves a
        hash-skipped/unchanged entry in place and never rewrites the whole map; and
      * newly-added keys follow `canonical_order` (families in run_pass call order, each sorted) --
        solo appends a freshly-imported key in source-iteration order.
    On a FRESH import `existing_order` is empty, so every key is 'new' and the whole map lands in
    canonical source order (== solo fresh, and independent of --workers). Returns
    (ordered_dict, unplaced) where `unplaced` are keys in NEITHER list -- a source-drift signal the
    caller fails closed on for a known map base (they are still appended sorted so the dict is
    deterministic if the caller chooses to proceed for an unknown base)."""
    out = {}
    for k in existing_order:            # preserve prior order (solo keeps skipped entries in place)
        if k in merged:
            out[k] = merged[k]
    for k in canonical_order:           # append new keys in solo's source/run_pass order
        if k in merged and k not in out:
            out[k] = merged[k]
    unplaced = [k for k in merged if k not in out]
    for k in sorted(unplaced):          # deterministic placement even when we don't fail closed
        out[k] = merged[k]
    return out, unplaced


def merge_shards(canonical_orders):
    """Union every .shard<i> map/hash file (globbed -- not assumed to match --workers)
    into its canonical file, then apply map tombstones after every worker snapshot so
    another shard cannot resurrect a removed key. Worker shards contain only disjoint
    stride updates, never full canonical snapshots. The merged map/hashes are reordered to match
    solo import_assets.py's key order (see _reorder_to_solo) using `canonical_orders` -- a
    {map_base: [keys in source order]} snapshot taken BEFORE the workers ran (so a src that drifts
    mid-run cannot silently reorder the output) -- and the merge FAILS CLOSED for a known map base
    whose merged keys are not all placeable from that snapshot. So the sharded output is
    byte-identical to a solo cook and independent of worker count. Shard files are removed after a
    successful merge. Returns a per-map summary for the run report."""
    summary = {}
    for name in MERGE_MAPS:
        for suffix in ("", ".hashes"):
            base = os.path.splitext(name)[0] + suffix
            canon = os.path.join(MANIFESTS, base + ".json")
            # Fail loud rather than merging into {}. Treating an unreadable canonical
            # map as empty and then rewriting it DISCARDS every id outside this run's
            # shards -- the merge would silently destroy the rest of the roster.
            merged = read_json_manifest(canon, default={}, description=base + ".json",
                                        expect=dict)
            # Prior on-disk order, captured BEFORE the shard updates: solo run_pass leaves an
            # unchanged/skipped entry where it was and only appends new keys, so the reorder below
            # preserves this for incremental parity (empty on a fresh/precleared import).
            existing_order = list(merged.keys())
            # Only files we successfully parsed may be deleted. A file we could not read still
            # holds a worker's disjoint updates/removals; deleting it silently DROPS that work
            # (the message used to claim it "re-imports next run", but the hash for those ids may
            # already be canonical, so a re-run would hash-SKIP them -- the loss is permanent).
            # Retain every unreadable input so the next run can recover it, and do not delete the
            # canonical's inputs when any were unreadable.
            shard_files = sorted(glob.glob(os.path.join(MANIFESTS, base + ".shard*.json")))
            parsed_shards, unreadable = [], 0
            for sp in shard_files:
                try:
                    with open(sp, encoding="utf-8") as f:
                        data = json.load(f)
                    if not isinstance(data, dict):
                        raise ValueError("shard file is not a JSON object")
                except (OSError, ValueError) as e:
                    unreadable += 1
                    log(f"WARNING: RETAINING unreadable shard file {sp}: {e} "
                        "(recover it on the next run rather than lose its updates)")
                    continue
                merged.update(data)
                parsed_shards.append(sp)
            removal_files, parsed_removals = [], []
            removed = set()
            if suffix == "":
                removal_files = sorted(glob.glob(
                    os.path.join(MANIFESTS, base + ".removed.shard*.json")))
                for rp in removal_files:
                    try:
                        with open(rp, encoding="utf-8") as f:
                            keys = json.load(f)
                        if not isinstance(keys, list):
                            raise ValueError("tombstone file is not a JSON list")
                    except (OSError, ValueError) as e:
                        unreadable += 1
                        log(f"WARNING: RETAINING unreadable shard tombstone {rp}: {e}")
                        continue
                    removed.update(str(key) for key in keys)
                    parsed_removals.append(rp)
                for key in removed:
                    merged.pop(key, None)
            if parsed_shards or parsed_removals:
                # Reorder to solo's key order (existing entries preserved, new keys in the up-front
                # source snapshot's order) so the sharded manifest is byte-identical to a solo cook's
                # and independent of --workers (determinism, rule 7).
                map_base = os.path.splitext(name)[0]
                merged, unplaced = _reorder_to_solo(merged, existing_order,
                                                    canonical_orders.get(map_base, []))
                # Fail closed for a KNOWN map base: a merged key that is neither pre-existing nor in
                # the source snapshot means the source drifted between snapshot and merge, so we can
                # no longer prove the byte order matches a solo cook. Refuse rather than write (and
                # then delete the shards for) an unproven manifest that stages into pakchunk1.
                if unplaced and map_base in CANONICAL_ORDER_SOURCES:
                    raise RuntimeError(
                        f"merge {base}.json: {len(unplaced)} key(s) absent from the source-order "
                        f"snapshot (source drift between import and merge?): {unplaced[:5]}"
                        f"{'...' if len(unplaced) > 5 else ''} -- refusing to write a manifest whose "
                        "byte order is not proven to match a solo cook (determinism, rule 7)")
                # Atomic, and BEFORE the parsed inputs are removed: a kill between the two must
                # leave the shards recoverable, never a truncated canonical map plus deleted inputs.
                write_json_atomic(canon, merged, indent=1, encoding="utf-8")
                for sp in parsed_shards + parsed_removals:
                    os.remove(sp)
            summary[base] = {"shards": len(parsed_shards), "entries": len(merged),
                             "removals": len(removed), "unreadable_retained": unreadable}
            if parsed_shards or parsed_removals or unreadable:
                log(f"merged {len(parsed_shards)} shard(s) -> {os.path.basename(canon)} "
                    f"({len(merged)} entries, {len(removed)} removal(s)"
                    + (f", {unreadable} unreadable RETAINED" if unreadable else "") + ")")
    return summary


def _write_report(report):
    os.makedirs(LOGS_DIR, exist_ok=True)
    stamp = report["started_utc"].replace("-", "").replace(":", "").replace("+00:00", "Z")
    path = os.path.join(LOGS_DIR, f"import_static_shard_{stamp}.json")
    write_json_atomic(path, report, indent=2, encoding="utf-8", newline="\n",
                      trailing_newline=True)
    return path


def _peak_text(result):
    ws, pv = result.get("peak_working_set_bytes"), result.get("peak_private_bytes")
    if ws is None or pv is None:
        return "memory telemetry unavailable"
    return f"peak_ws={ws / (1024 ** 2):.0f} MiB, peak_private={pv / (1024 ** 2):.0f} MiB"


def _run_phase(command, env, aggregate=None, worker_index=0):
    cb = (lambda sample: aggregate.update(worker_index, sample)) if aggregate is not None else None
    return proc_telemetry.run_monitored(command, env=env, sample_callback=cb)


def _read_log_text(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            return fh.read()
    except OSError:
        return None


def _verify_cold_phase(phase, sandbox, log_paths, expected_dir=None):
    """Verify (ddc_identity) that `phase` opened the cold `sandbox`, from its editor log(s).

    Fails CLOSED if ANY requested log is missing/unreadable: an absent log is not "no evidence to
    weigh", it is a process whose cache identity we cannot prove, and letting the remaining logs
    carry a pass would rate a run cold that we never verified (a missing worker log next to a
    readable harvest log must NOT pass). For a multi-process phase pass the whole set; among them at
    least one must have LAUNCHED the sandbox (verify_from_logs needs a launcher) and the rest must be
    connectors on a sandbox port -- see the workers call site for why harvest is included."""
    named, missing = [], []
    for p in log_paths:
        text = _read_log_text(p)
        if text is None:
            missing.append(os.path.basename(p))
        else:
            named.append((os.path.basename(p), text))
    if missing:
        return ddc_identity.PhaseVerdict(
            phase, False, "none",
            f"editor log(s) missing/unreadable ({', '.join(missing)}); cannot prove the cold cache "
            "was used -- failing closed")
    if not named:
        return ddc_identity.PhaseVerdict(
            phase, False, "none", "no editor log(s) supplied for this phase")
    return ddc_identity.verify_from_logs(phase, sandbox, named, expected_dir=expected_dir)


def _parse_args():
    """Parse and validate argv. Returns (args, explicit_workers, exit_code): exit_code is 2 on a bad
    input (the guards log why) and None when main may proceed."""
    ap = argparse.ArgumentParser(description="Sharded static import across N editor commandlets.")
    # 'auto' (the default) sizes to the machine AFTER harvest via detect_worker_count() -- see that
    # helper for the model (CPU and reserved-available-RAM bounds, capped at WORKER_CAP).
    # An explicit integer overrides it (the concurrency sweep and manual runs pass one).
    # Auto drops toward 1 (== solo) as available RAM / cores shrink; this is an estimate,
    # not a guarantee against allocation failure.
    ap.add_argument("--workers", default="auto", help="parallel commandlets: an integer, or 'auto' "
                    "(default) to size to the machine after harvest (see detect_worker_count)")
    ap.add_argument("--config", default="Development", help="editor config (default Development)")
    ap.add_argument("--force", action="store_true", help="AC_IMPORT_FORCE=1 for every worker")
    ap.add_argument("--preclear", action="store_true",
                    help="filesystem-remove the static asset dirs before importing (avoids the "
                         "in-editor per-dir delete tax on a full rebuild); requires --all")
    ap.add_argument("--all", action="store_true",
                    help="confirm a FULL static wipe for --preclear (no id-subset here)")
    ap.add_argument("passthrough", nargs="*",
                    help="extra UE args for every commandlet (e.g. after --: -ddc=Cold)")
    args = ap.parse_args()
    if args.workers != "auto":
        try:
            explicit_workers = int(args.workers)
        except ValueError:
            log("--workers must be an integer or 'auto'")
            return args, None, 2
        if explicit_workers < 1:
            log("--workers must be >= 1")
            return args, None, 2
    else:
        explicit_workers = None
    if args.preclear and not args.all:
        # Mirror import_gfx_cold's all-or-nothing guard: the sharded launcher has no id subset, so a
        # bare --preclear must not silently wipe the ENTIRE static tree.
        log("REFUSING --preclear without --all: it clears the ENTIRE static asset tree. Pass --all.")
        return args, explicit_workers, 2
    return args, explicit_workers, None


def _start_report(args, exe, src):
    """Mint this run's identity and cold-DDC sandbox and build the initial run report. Returns
    (report, run_id, sandbox, passthrough, cold_replaced, base_command)."""
    started_utc = datetime.datetime.now(datetime.timezone.utc).isoformat()
    # A unique id for THIS invocation, stamped into the run report so an orchestrator (the sweep)
    # can match a report to the exact run it launched -- not merely the newest same-worker report.
    # Honors an externally supplied id so the caller can assert the identity it passed in.
    run_id = os.environ.get("AC_STATIC_SHARD_RUN_ID") or uuid.uuid4().hex
    # The cold Zen sandbox shared by harvest + all workers. The ORCHESTRATOR (make_content_pack)
    # threads ONE sandbox through every pipeline phase so they share a cold cache, handing it here
    # as -ddc=(ZenLocal(Sandbox=X)); use that verbatim (it already checked the dir does not pre-
    # exist). Only a direct -ddc=Cold invocation mints a fresh per-run sandbox -- the nonce (this
    # run's id) then keeps an immediate retry from silently reusing a populated sandbox as "cold".
    run_stamp = started_utc.replace("-", "").replace(":", "").replace("+00:00", "Z")
    external_sandbox = next(
        (s for s in (ddc_identity.sandbox_from_ddc_arg(a) for a in args.passthrough) if s), None)
    if external_sandbox:
        sandbox = external_sandbox
        passthrough, cold_replaced = list(args.passthrough), True
    else:
        sandbox = ddc_identity.sandbox_name(run_stamp, nonce=run_id[:8], prefix="AcStaticShard")
        passthrough, cold_replaced = _rewrite_cold_ddc(args.passthrough, sandbox)
    if cold_replaced:
        passthrough.append(_COLD_PORT_ARG)
    base_command = _base_command(exe)
    report = {
        "schema": "mattekar.static-shard-run.v1",
        "run_id": run_id,
        "started_utc": started_utc,
        "config": args.config,
        "workers_requested": args.workers,     # 'auto' or the explicit integer as given
        "workers": None,                        # resolved to a concrete count after harvest
        "preclear": bool(args.preclear),
        "force": bool(args.force),
        "source": src,
        "passthrough": passthrough,
        "phases": {},
    }
    # Cold-DDC open-verification state (ddc_identity). A cold run is a valid baseline only if every
    # phase PROVED it opened `sandbox`; a failed verdict fails the run closed (rule 6, section 5).
    report["ddc_isolation"] = {
        "requested": bool(cold_replaced),
        "sandbox": sandbox if cold_replaced else None,
        "sandbox_dir": None,
        "all_ok": None,
        "verdicts": [],
    }
    if cold_replaced:
        report["cold_ddc_sandbox"] = sandbox
        log(f"NOTE: -ddc=Cold rewritten to unique Zen sandbox {sandbox} (shared by harvest + "
            "workers); prune AcStaticShard* sandboxes via the local Zen dashboard when done")
    return report, run_id, sandbox, passthrough, cold_replaced, base_command


def _record_cold(report, verdict):
    """Append a ddc_identity verdict to the report, log it, and return whether it passed."""
    report["ddc_isolation"]["verdicts"].append(verdict.as_dict())
    if verdict.sandbox_dir and not report["ddc_isolation"]["sandbox_dir"]:
        report["ddc_isolation"]["sandbox_dir"] = verdict.sandbox_dir
    if verdict.ok:
        log(f"cold-DDC ok [{verdict.phase}] via {verdict.signal}: {verdict.detail}")
    else:
        log(f"cold-DDC ASSERTION FAILED [{verdict.phase}]: {verdict.detail}")
    return verdict.ok


def _run_harvest(args, report, base_command, passthrough, aggregate):
    """Phase 1: the solo shared-material harvest. Returns (harvest_log, exit_code): exit_code is 1
    when the harvest failed (the report is flushed first) and None when it succeeded."""
    # Deliberately WITHOUT AC_IMPORT_FORCE. --force means "reimport the models"; the harvest stays
    # hash-gated on its own inputs (import_assets.py also exempts it via force_exempt).
    # NOTE: AC_IMPORT_HARVEST_ONLY returns BEFORE import_assets.py creates its import-detail report
    # (that report covers the model passes), so this phase is validated by exit code + a positive
    # on-disk check that the shared-material harvest actually produced output -- not a detail status.
    log(f"phase 1: shared harvest (solo, {args.config})")
    harvest_log = os.path.join(LOGS_DIR, "ue_import_shard_harvest.log")
    # Remove any prior harvest log so the completion-marker check reads only THIS run's output
    # (belt-and-braces: -abslog truncates on open, but a failed open would otherwise leave a stale
    # marker that reads as success).
    try:
        os.remove(harvest_log)
    except FileNotFoundError:
        pass
    harvest_env = dict(os.environ)
    harvest_env["AC_IMPORT_HARVEST_ONLY"] = "1"
    harvest_env.pop("AC_IMPORT_FORCE", None)
    harvest_cmd = base_command + [f"-abslog={harvest_log}"] + passthrough
    hresult = _run_phase(harvest_cmd, harvest_env, aggregate, worker_index=0)
    shared_materials = os.path.join(REPO, "ue", "Content", "AcAssets", "Shared", "Materials")
    harvest_present = os.path.isdir(shared_materials) and bool(os.listdir(shared_materials))
    # False-zero guard: import_shared_materials logs "[import_assets] shared materials:" on BOTH the
    # imported and the hash-skipped path (import_assets.py import_shared_materials), and only there -- so its
    # presence proves the harvest ran its completion path THIS invocation, not that a prior run's
    # stale Shared/Materials merely still exists on disk (a startup crash returns exit 0 with the
    # dir present but no marker). AC_IMPORT_HARVEST_ONLY returns before the import-detail report is
    # created, so this marker is the harvest's completion signal.
    harvest_marker = False
    try:
        with open(harvest_log, "r", encoding="utf-8", errors="replace") as fh:
            harvest_marker = "[import_assets] shared materials:" in fh.read()
    except OSError:
        harvest_marker = False
    report["phases"]["harvest"] = {
        "return_code": hresult["return_code"],
        "elapsed_seconds": hresult["elapsed_seconds"],
        "peak_working_set_bytes": hresult.get("peak_working_set_bytes"),
        "peak_private_bytes": hresult.get("peak_private_bytes"),
        "missing_samples": hresult.get("missing_samples"),
        "shared_materials_present": harvest_present,
        "completion_marker": harvest_marker,
    }
    report_path = _write_report(report)
    if hresult["return_code"] != 0 or not harvest_present or not harvest_marker:
        if hresult["return_code"] != 0:
            why = f"exit {hresult['return_code']}"
        elif not harvest_marker:
            why = "harvest completion marker absent from its log (likely a false-zero startup crash)"
        else:
            why = "no shared materials under /Game/AcAssets/Shared/Materials after harvest"
        log(f"harvest FAILED ({why}); {_peak_text(hresult)}; report {report_path}")
        return harvest_log, 1
    log(f"harvest ok in {hresult['elapsed_seconds']:.0f}s; {_peak_text(hresult)}")
    return harvest_log, None


def _verify_harvest_cold(report, sandbox, harvest_log, cold_expected_dir):
    """Cold-DDC proof for the solo harvest. Returns (cold_expected_dir, exit_code): exit_code is 1
    when the harvest did not provably open the cold sandbox, else None."""
    verdict = _verify_cold_phase("harvest", sandbox, [harvest_log])
    cold_expected_dir = verdict.sandbox_dir or cold_expected_dir
    if not _record_cold(report, verdict):
        report["ddc_isolation"]["all_ok"] = False
        report["status"] = "FAILED"
        _write_report(report)
        return cold_expected_dir, 1
    return cold_expected_dir, None


def _run_workers(args, report, n_workers, run_id, base_command, passthrough, aggregate):
    """Phase 2: run the N sharded model workers concurrently, flushing the report as each one
    finishes. Returns the sorted indices of the workers that failed."""
    clear_stale_shards()
    log(f"phase 2: {n_workers} worker(s)")
    workers_started = time.monotonic()
    allocated_ports = set()

    def make_worker(i):
        env = dict(os.environ)
        env["AC_IMPORT_SHARD"] = f"{i}/{n_workers}"
        # Model passes only. Singletons (particles etc.) read the CANONICAL model manifests, which
        # are complete only AFTER phase-3 merge, so they run once in the phase-4 SINGLETONS_ONLY pass.
        env["AC_IMPORT_SINGLETONS_ONLY"] = "0"
        env["AC_IMPORT_SKIP_SINGLETONS"] = "1"
        if args.force:
            env["AC_IMPORT_FORCE"] = "1"
        else:
            env.pop("AC_IMPORT_FORCE", None)
        # import_assets.py inserts `.shard<I>` before the extension of AC_IMPORT_DIAGNOSTICS_FILE
        # ONLY when SHARD_N > 1 (import_assets.py, the SHARD_N>1 branch); with --workers 1 (SHARD_N==1) it writes the
        # unsuffixed name. Validate whichever the importer actually wrote.
        # run_id in the name so a concurrent launcher cannot clobber the detail file this run's
        # coverage/telemetry validation reads (the top-level report's run_id alone would not protect it).
        detail_base = _detail_report_path(f"worker{i}_{run_id[:8]}")
        env["AC_IMPORT_DIAGNOSTICS_FILE"] = detail_base
        if n_workers > 1:
            root, ext = os.path.splitext(detail_base)
            detail = f"{root}.shard{i}{ext}"
        else:
            detail = detail_base
        worker_log = os.path.join(LOGS_DIR, f"ue_import_shard_{i}.log")
        for stale in (detail, worker_log):
            # Remove BEFORE launch: -abslog truncates on open, but a worker that never starts would
            # otherwise leave a PRIOR run's log for the cold assertion to read as this run's evidence.
            try:
                os.remove(stale)
            except FileNotFoundError:
                pass
        mcp_port = _available_loopback_port(allocated_ports)
        allocated_ports.add(mcp_port)
        command = base_command + [
            # N concurrent editors would all rotate the ONE project log; give each its own.
            f"-abslog={worker_log}",
            # Distinct MCP port per worker (the uproject-enabled plugin binds one; sharing it
            # makes every instance but one exit 1). See _available_loopback_port.
            f"-ModelContextProtocolPort={mcp_port}",
            # Removes the shared Asset Registry discovery cache as a cross-process write race;
            # workers only READ the cache.
            "-NoAssetRegistryCacheWrite"] + passthrough
        return {"index": i, "env": env, "command": command, "detail": detail, "mcp_port": mcp_port}

    worker_results = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=n_workers) as executor:
        futures = {}
        for i in range(n_workers):
            job = make_worker(i)
            futures[executor.submit(_run_phase, job["command"], job["env"], aggregate, i)] = job
        for future in concurrent.futures.as_completed(futures):
            job = futures[future]
            i = job["index"]
            try:
                result = future.result()
            except Exception as exc:  # a monitor/OS failure must not lose the other workers
                aggregate.update(i, None)
                result = {"return_code": 2, "elapsed_seconds": 0.0,
                          "peak_working_set_bytes": None, "peak_private_bytes": None,
                          "launcher_error": str(exc)}
            ok, err = _detail_ok(job["detail"])
            worker_results[i] = {
                "index": i,
                "mcp_port": job["mcp_port"],
                "return_code": result["return_code"],
                "elapsed_seconds": result.get("elapsed_seconds"),
                "peak_working_set_bytes": result.get("peak_working_set_bytes"),
                "peak_private_bytes": result.get("peak_private_bytes"),
                "missing_samples": result.get("missing_samples"),
                "detail_ok": ok, "detail_error": err,
                # Per-family {family,total,imported,skipped,empty} so a consumer can confirm WHICH
                # families this worker imported vs hash-skipped (e.g. a setup-only measurement).
                "coverage": _detail_coverage(job["detail"]),
                "launcher_error": result.get("launcher_error"),
            }
            report["phases"]["workers"] = [worker_results[k] for k in sorted(worker_results)]
            report["worker_wall_seconds"] = round(time.monotonic() - workers_started, 3)
            report["aggregate_telemetry"] = aggregate.summary()
            _write_report(report)
            status = "ok" if (result["return_code"] == 0 and ok) else "FAILED"
            log(f"worker {i}: {status} (exit {result['return_code']}; {err or 'detail ok'}) "
                f"in {result.get('elapsed_seconds', 0):.0f}s; {_peak_text(result)}")

    failed = sorted(i for i, r in worker_results.items()
                    if r["return_code"] != 0 or not r["detail_ok"])
    return failed


def _verify_workers_cold(report, sandbox, harvest_log, n_workers, cold_expected_dir):
    """Cold-DDC proof that every worker used the SAME cold sandbox. Returns (cold_expected_dir,
    exit_code): exit_code is 1 when a worker did not provably open it, else None."""
    # Cold-DDC: prove every worker used the SAME cold sandbox (the same on-disk Data_<sandbox> dir).
    # The workers are concurrent and self-establish the shared sandbox exactly like the skeletal
    # cohorts: whichever process is first to touch it LAUNCHES it and the rest CONNECT on its Zen
    # port. Harvest ran solo first and opened the same-named dir; its server may or may not still be
    # up when the workers start, so the harvest log is included to GUARANTEE the set has a launcher
    # either way -- verify_from_logs treats one-or-more launchers of the SAME data dir as one cache
    # and checks that every connector joined one of those launchers' ports (a worker that went warm
    # opened the DEFAULT dir and fails closed). Pinned to harvest's data dir for cross-phase
    # consistency. all_ok is NOT set here -- the singleton phase below must still be proven.
    paths = [harvest_log] + [os.path.join(LOGS_DIR, f"ue_import_shard_{i}.log")
                             for i in range(n_workers)]
    verdict = _verify_cold_phase("workers (sharded static import)", sandbox, paths,
                                 expected_dir=cold_expected_dir)
    cold_expected_dir = cold_expected_dir or verdict.sandbox_dir
    if not _record_cold(report, verdict):
        report["ddc_isolation"]["all_ok"] = False
        report["status"] = "FAILED"
        _write_report(report)
        return cold_expected_dir, 1
    return cold_expected_dir, None


def _merge_phase(report, failed, canonical_orders):
    """Phase 3: merge the shard manifests. Returns (merge_unreadable, exit_code): exit_code is 1 when
    the merge failed closed on source drift (the report is flushed first), else None."""
    log("phase 3: merge shard manifests")
    report["failed_workers"] = failed
    try:
        report["merge"] = merge_shards(canonical_orders)
    except RuntimeError as exc:
        # Source-drift fail-closed (a merged key absent from the up-front snapshot). The shards are
        # left intact by the raise; record the reason and flush the crash-survivable report (rule 2)
        # before failing, so the run log explains why it stopped and the next run can recover.
        log(f"merge FAILED (fail-closed): {exc}")
        report["merge_error"] = str(exc)
        report["status"] = "FAILED"
        _write_report(report)
        return None, 1
    # An unreadable shard/tombstone was RETAINED (not merged), so the canonical manifests are
    # incomplete. Treat it like a failed worker: skip phase 4 and fail, so we neither publish
    # singletons over a partial manifest nor let the next run's clear_stale_shards() quietly delete
    # the retained inputs as if the work were done.
    merge_unreadable = sum(m.get("unreadable_retained", 0) for m in report["merge"].values())
    _write_report(report)
    return merge_unreadable, None


def _run_singletons(args, report, run_id, base_command, passthrough, aggregate):
    """Phase 4: the post-merge singleton passes, run solo and unsharded. Returns (sresult, serr,
    singleton_log, singleton_failed)."""
    log("phase 4: post-merge singleton passes (solo)")
    singleton_detail = _detail_report_path(f"singletons_{run_id[:8]}")  # SHARD_N==1 -> no .shard suffix; run_id-stamped
    singleton_log = os.path.join(LOGS_DIR, "ue_import_shard_singletons.log")
    for stale in (singleton_detail, singleton_log):
        try:
            os.remove(stale)   # see the worker log removal: a no-start would else leave stale evidence
        except FileNotFoundError:
            pass
    singleton_env = dict(os.environ)
    singleton_env["AC_IMPORT_SINGLETONS_ONLY"] = "1"
    singleton_env["AC_IMPORT_SKIP_SINGLETONS"] = "0"
    singleton_env.pop("AC_IMPORT_SHARD", None)   # unsharded: SHARD_N==1
    # --force must reach the singleton pass too: pass_should_skip() honors AC_IMPORT_FORCE
    # (import_assets.py pass_should_skip), so without this a forced run would silently hash-skip unchanged
    # singleton passes. Mirror the model workers' force setting.
    if args.force:
        singleton_env["AC_IMPORT_FORCE"] = "1"
    else:
        singleton_env.pop("AC_IMPORT_FORCE", None)
    singleton_env["AC_IMPORT_DIAGNOSTICS_FILE"] = singleton_detail
    singleton_cmd = base_command + [f"-abslog={singleton_log}"] + passthrough
    sresult = _run_phase(singleton_cmd, singleton_env, aggregate, worker_index=0)
    sok, serr = _detail_ok(singleton_detail)
    report["singletons"] = {
        "return_code": sresult["return_code"],
        "elapsed_seconds": sresult["elapsed_seconds"],
        "peak_working_set_bytes": sresult.get("peak_working_set_bytes"),
        "peak_private_bytes": sresult.get("peak_private_bytes"),
        "missing_samples": sresult.get("missing_samples"),
        "detail_ok": sok, "detail_error": serr,
    }
    singleton_failed = sresult["return_code"] != 0 or not sok
    return sresult, serr, singleton_log, singleton_failed


def _verify_singletons_cold(report, sandbox, harvest_log, n_workers, singleton_log,
                            cold_expected_dir, run_started):
    """Cold-DDC proof for the singleton pass; on success marks the whole run's ddc_isolation all_ok.
    Returns 1 when the singleton pass did not provably open the sandbox, else None."""
    paths = [harvest_log] + [os.path.join(LOGS_DIR, f"ue_import_shard_{i}.log")
                             for i in range(n_workers)] + [singleton_log]
    verdict = _verify_cold_phase("singletons", sandbox, paths, expected_dir=cold_expected_dir)
    if not _record_cold(report, verdict):
        report["ddc_isolation"]["all_ok"] = False
        report["status"] = "FAILED"
        report["wall_elapsed_seconds"] = round(time.monotonic() - run_started, 3)
        _write_report(report)
        return 1
    report["ddc_isolation"]["all_ok"] = True
    return None


def _finish_run(report, aggregate, run_started, sresult, serr, singleton_failed):
    """Flush the final report with the whole-run telemetry, log the summary, and return the exit
    code (1 if the singleton pass failed, else 0)."""
    agg = aggregate.summary()
    # Whole-run conservative simultaneous peak (workers + phase 4). The mid-run value written in the
    # worker loop was worker-only; overwrite it with the final figure the console prints.
    report["aggregate_telemetry"] = agg
    report["wall_elapsed_seconds"] = round(time.monotonic() - run_started, 3)
    report_path = _write_report(report)
    if singleton_failed:
        log(f"phase 4 FAILED (exit {sresult['return_code']}; {serr or 'detail ok'}); "
            f"{_peak_text(sresult)}; report {report_path}")
    else:
        log(f"phase 4 ok in {sresult['elapsed_seconds']:.0f}s; {_peak_text(sresult)}")
    agg_ws = agg.get("peak_working_set_bytes")
    peak_note = (f"conservative simultaneous peak_ws={agg_ws / (1024 ** 2):.0f} MiB"
                 if agg_ws else "simultaneous peak unavailable")
    log(f"total {report['wall_elapsed_seconds']:.0f}s; {peak_note}; report: {report_path}")
    return 1 if singleton_failed else 0


def main():
    args, explicit_workers, exit_code = _parse_args()
    if exit_code is not None:
        return exit_code

    # -ddc=Cold is now ACCEPTED: it is rewritten to one unique Zen sandbox shared by harvest + all
    # workers (_rewrite_cold_ddc), and each phase is PROVEN to have opened that sandbox from its
    # editor log via ddc_identity (harvest below, then all workers), failing CLOSED on any process
    # that went warm -- so a cold sharded run is trustworthy for Run C.
    exe = editor_exe(args.config)
    if not os.path.isfile(exe):
        log(f"editor not found: {exe}")
        return 2
    if ac_editor_running():
        log("an editor has Mattekar.uproject open -- close it first.")
        return 2

    if args.preclear:
        # Filesystem rmtree the static dirs BEFORE any editor loads (reusing the solo cold wrapper's
        # target set + safety filter: direct children of AcAssets, never skel_*/manifests), so the
        # workers import into a clean tree and pay no in-editor delete tax. A fresh install has no
        # dirs to remove, so this is a no-op there and only earns its keep on a forced rebuild.
        solo_preclear(ids=[], do_all=True, dry_run=False)

    src = os.path.abspath(os.environ.get("AC_IMPORT_SRC") or os.path.join(REPO, "datpipe", "out"))
    ensure_shared_materials(src)   # harvest glTFs must exist/be fresh before phase 1

    # Snapshot each canonical map's source key order NOW, before any worker runs, so the merge
    # reorders to a stable reference and a src that drifts mid-run is caught (a new key absent from
    # this snapshot makes merge_shards fail closed) rather than silently reordering the chunk bytes.
    canonical_orders = {os.path.splitext(name)[0]: _canonical_key_order(os.path.splitext(name)[0], src)
                        for name in MERGE_MAPS}

    report, run_id, sandbox, passthrough, cold_replaced, base_command = _start_report(args, exe, src)
    cold_expected_dir = None

    aggregate = proc_telemetry.AggregateTelemetry()
    run_started = time.monotonic()

    # ----- phase 1: shared harvest (solo) --------------------------------------------------------
    harvest_log, exit_code = _run_harvest(args, report, base_command, passthrough, aggregate)
    if exit_code is not None:
        return exit_code

    # Cold-DDC: prove the SOLO harvest opened the cold sandbox (it is the first process to touch it,
    # so it must be the launcher that logs the sandbox data dir). Establishes the expected dir the
    # workers are then pinned to. Fail closed before spending worker time on an unprovable-cold run.
    if cold_replaced:
        cold_expected_dir, exit_code = _verify_harvest_cold(report, sandbox, harvest_log,
                                                            cold_expected_dir)
        if exit_code is not None:
            return exit_code

    # Resolve the worker count NOW -- after harvest has run and released its memory, right before the
    # workers spawn -- so 'auto' sizes against the RAM the workers will actually contend for, not the
    # orchestrator's start state. An explicit --workers integer overrides.
    if explicit_workers is not None:
        n_workers = explicit_workers
        log(f"using {n_workers} worker(s) (explicit --workers)")
    else:
        n_workers = detect_worker_count()   # logs its own inputs + reasoning
    report["workers"] = n_workers
    _write_report(report)

    # ----- phase 2: N sharded model workers (concurrent) -----------------------------------------
    failed = _run_workers(args, report, n_workers, run_id, base_command, passthrough, aggregate)

    if cold_replaced:
        cold_expected_dir, exit_code = _verify_workers_cold(report, sandbox, harvest_log, n_workers,
                                                            cold_expected_dir)
        if exit_code is not None:
            return exit_code

    # ----- phase 3: merge shard manifests --------------------------------------------------------
    merge_unreadable, exit_code = _merge_phase(report, failed, canonical_orders)
    if exit_code is not None:
        return exit_code

    # ----- phase 4: post-merge singleton passes (unsharded) --------------------------------------
    # Singletons (particles, manifest copies, overrides, ...) read the CANONICAL model manifests,
    # now complete after the merge. Skip this if any model worker failed OR any shard was unreadable:
    # the manifests are missing that shard's meshes, so a singleton like import_particles would bind
    # dead mesh paths. The failed/retained shards re-import on the next run, which then runs
    # singletons over the complete set.
    if failed or merge_unreadable:
        reason = f"model worker(s) failed: {failed}" if failed \
            else f"{merge_unreadable} unreadable shard file(s) retained (incomplete merge)"
        report["singletons"] = {"skipped": True, "reason": reason}
        report["wall_elapsed_seconds"] = round(time.monotonic() - run_started, 3)
        report_path = _write_report(report)
        log(f"phase 4: SKIPPED singletons ({reason}; affected shards re-import next run); "
            f"total {report['wall_elapsed_seconds']:.0f}s; report: {report_path}")
        return 1

    sresult, serr, singleton_log, singleton_failed = _run_singletons(
        args, report, run_id, base_command, passthrough, aggregate)

    # Cold-DDC: the singleton pass ALSO runs with the cold sandbox arg (passthrough), so it too must
    # be proven to have opened the sandbox before the run may report a trustworthy cold baseline.
    # It runs SOLO after the workers, so by now it may CONNECT to a still-running sandbox server
    # (no launcher data-dir line of its own) -- so verify it alongside the harvest + worker logs,
    # which carry the launcher evidence verify_from_logs needs, pinned to the same data dir. Only
    # now, with harvest + workers + singleton all verified, is ddc_isolation all_ok true.
    if cold_replaced and not singleton_failed:
        exit_code = _verify_singletons_cold(report, sandbox, harvest_log, n_workers, singleton_log,
                                            cold_expected_dir, run_started)
        if exit_code is not None:
            return exit_code

    return _finish_run(report, aggregate, run_started, sresult, serr, singleton_failed)


if __name__ == "__main__":
    sys.exit(main())
