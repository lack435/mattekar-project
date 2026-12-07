"""Concurrency/memory sweep for the sharded static import (Stage 4).

Runs the hardened launcher (import_shard_static.py) at several worker counts over ONE fixed setup
subset and reports, per worker count: the phase-2 worker wall (the part that scales) and a
CONSERVATIVE SIMULTANEOUS bound on private/working-set bytes. Compare the timing and memory
tradeoffs to size workers for the available machine; the sweep enforces no memory budget.

Trustworthiness (every point is fail-closed):
  * PRECLEAR fails closed -- if any dest dir survives (a lock), abort; a stale dir would hash-skip
    and understate work + memory.
  * SANITIZED env -- all pass-selecting AC_IMPORT_* stripped, then exactly the sweep's set applied,
    so an inherited AC_IMPORT_SKIP_SETUPS can't silently disable the pass under test.
  * EXACT report identity -- each launcher run is stamped with a unique AC_STATIC_SHARD_RUN_ID; the
    sweep requires the report's run_id to match (no newest-mtime guessing, no same-worker collision).
  * WORKLOAD isolation VERIFIED -- from each worker's coverage: setups must actually import (>0) and
    non-setup families (gfxobjs/envcells/landblocks) must import 0 (only hash-skip); else INVALID.
  * TELEMETRY complete -- a row is INVALID unless every worker reported peaks, no proc_telemetry
    sample was missing (missing_samples), and the aggregate had no unmeasured samples.
  * PROVENANCE -- mattekar + engine commit (with dirty-tree state), machine, source subset
    fingerprint/count, and cache posture recorded; each count run `--repeats` times and reported
    with median + range, not a lone best-of.

MEMORY CAVEAT: the launcher monitors each worker with proc_telemetry tree=False, so the aggregate is
a conservative bound over the EDITOR processes only (excludes ShaderCompileWorker / Zen children)
and sums independent per-process lifetime peaks -- an upper bound on true simultaneous private bytes,
comparable to how the skeletal cohort numbers were measured. It is a warm, single-machine sweep;
a close worker-count margin needs a matched-pair confirm, not this alone.

Editor CLOSED; system python.
  py tools/harness/sweep_static_shard.py [--n 2000] [--workers 1,2,3,4] [--repeats 2] [--config Development]
"""
import argparse
import ctypes
import datetime
import glob
import hashlib
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import time
import uuid

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "ue", "Tools"))
from manifest_io import write_json_atomic  # noqa: E402
LAUNCHER = os.path.join(REPO, "tools", "import_shard_static.py")
ENGINE = os.path.join(REPO, "engine")
SRC = os.path.abspath(os.environ.get("AC_IMPORT_SRC") or os.path.join(REPO, "datpipe", "out"))
ASSET_ROOT = os.path.join(REPO, "ue", "Content", "AcAssets")
MiB = 1024 ** 2


def _git(repo, *args):
    try:
        out = subprocess.run(["git", "-C", repo, *args], capture_output=True, text=True, timeout=15)
        return out.stdout.strip() if out.returncode == 0 else None
    except (OSError, subprocess.SubprocessError):
        return None


def _commit_state(repo):
    commit = _git(repo, "rev-parse", "--short", "HEAD")
    porcelain = _git(repo, "status", "--porcelain")
    # porcelain is None on error, "" when clean, non-empty when dirty.
    dirty = None if porcelain is None else bool(porcelain.strip())
    return {"commit": commit, "dirty": dirty}


def _total_ram_gib():
    if os.name != "nt":
        return None
    class _MEMSTAT(ctypes.Structure):
        _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                    ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                    ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                    ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                    ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
    try:
        m = _MEMSTAT()
        m.dwLength = ctypes.sizeof(m)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)):
            return round(m.ullTotalPhys / (1024 ** 3), 1)
    except (AttributeError, OSError):
        pass
    return None


def subset_dirs(n):
    """The dest dirs for the first N setup glTFs, in the SAME sorted order import_assets.py caps
    with AC_IMPORT_LIMIT (sorted(glob('setup_0x*.gltf'))[:N]) -- so the preclear matches exactly
    what the limited setup pass will re-import. Returns (dest_dirs, source_gltf_paths)."""
    setups = sorted(glob.glob(os.path.join(SRC, "setup_0x*.gltf")))[:n]
    dirs = [os.path.join(ASSET_ROOT, os.path.splitext(os.path.basename(f))[0]) for f in setups]
    return dirs, setups


def provenance(n, src_files, config, repeats):
    # Fingerprint over (name, size, mtime) of each source glTF -- a cheap content-CHANGE proxy (a
    # re-export changes size/mtime), not a full content hash of ~GBs of glTF. Two exports with
    # byte-identical files at the same mtime would collide, which is acceptable for run identity.
    h = hashlib.sha256()
    for f in src_files:
        try:
            st = os.stat(f)
            h.update(f"{os.path.basename(f)}:{st.st_size}:{int(st.st_mtime)}\n".encode())
        except OSError:
            h.update(f"{os.path.basename(f)}:MISSING\n".encode())
    fp = h.hexdigest()[:16] if src_files else None
    return {
        "mattekar": _commit_state(REPO),
        "engine": _commit_state(ENGINE),
        "machine": {"platform": platform.platform(), "logical_cpus": os.cpu_count(),
                    "total_ram_gib": _total_ram_gib()},
        "source": {"dir": SRC, "requested_n": n, "matched": len(src_files),
                   "subset_fp_name_size_mtime_16": fp},
        "config": config,
        "repeats": repeats,
        # Warm: worker counts run sequentially and share a warm DDC/asset registry across runs.
        "cache_posture": "warm-sequential (shared warm DDC + asset registry across worker counts)",
    }


def preclear(dirs):
    """Remove each dest dir and VERIFY it is gone. Returns (cleared, survivors). A survivor (a
    locked/undeletable dir) must abort the row: the importer's skip predicate is satisfied by an
    existing dest dir, so a survivor would hash-skip and silently understate work + memory."""
    cleared, survivors = 0, []
    for d in dirs:
        if os.path.isdir(d):
            shutil.rmtree(d, ignore_errors=True)
            (survivors.append(d) if os.path.isdir(d) else None)
            cleared += 0 if os.path.isdir(d) else 1
    return cleared, survivors


def _sanitized_env(n, run_id):
    """A child env with EVERY pass-selecting AC_IMPORT_* stripped (so an inherited value cannot
    change what the sweep measures), then exactly the sweep's controls applied. AC_IMPORT_SRC is
    preserved so the source location still resolves. AC_STATIC_SHARD_RUN_ID stamps the launcher's
    report so we can match it uniquely."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("AC_IMPORT_")}
    if "AC_IMPORT_SRC" in os.environ:
        env["AC_IMPORT_SRC"] = os.environ["AC_IMPORT_SRC"]
    env["AC_IMPORT_LIMIT"] = str(n)        # cap the setup pass to the first N
    env["AC_IMPORT_SKIP_SETUPS"] = "0"     # force the pass under test ON regardless of inheritance
    env["AC_IMPORT_SKIP_TERRAIN"] = "1"    # isolate setup-import scaling; terrain hash-skips anyway
    env["AC_IMPORT_SKIP_OVERRIDES"] = "1"
    env["AC_STATIC_SHARD_RUN_ID"] = run_id
    return env


def run_one(workers, n, config):
    run_id = uuid.uuid4().hex
    env = _sanitized_env(n, run_id)
    cmd = [sys.executable, LAUNCHER, "--workers", str(workers), "--config", config]
    proc = subprocess.run(cmd, env=env, capture_output=True, text=True)
    report_path = None
    for line in proc.stdout.splitlines():
        m = re.search(r"report:?\s+(.+import_static_shard_\d[^\s]*\.json)", line)
        if m:
            report_path = m.group(1).strip()
    if not report_path or not os.path.isfile(report_path):
        raise SystemExit(f"[sweep] --workers {workers}: launcher printed no usable report path "
                         f"(rc={proc.returncode}); cannot identify this run's report.")
    with open(report_path, encoding="utf-8") as fh:
        report = json.load(fh)
    # EXACT identity: fail closed unless this is the report our run_id stamped. No mtime fallback --
    # a same-worker concurrent/stale report must never be attributed to this invocation.
    if report.get("run_id") != run_id:
        raise SystemExit(f"[sweep] --workers {workers}: report run_id {report.get('run_id')!r} != "
                         f"launched {run_id!r}; refusing to attribute another run's numbers.")
    return proc.returncode, report, report_path


def _workload_isolated(ws, workers):
    """Verify the measured workload: every worker imported some setups (>0, so it did real work,
    not a hash-skip) and imported ZERO non-setup family assets (gfxobjs/envcells/landblocks only
    hash-skip). Returns (ok, why)."""
    if len(ws) != workers:
        return False, f"only {len(ws)}/{workers} workers reported"
    for w in ws:
        cov = {c.get("family"): c for c in (w.get("coverage") or []) if isinstance(c, dict)}
        setups = cov.get("setups")
        if not setups or not isinstance(setups.get("imported"), int) or setups["imported"] <= 0:
            return False, f"worker {w.get('index')} imported no setups (hash-skip? coverage={cov})"
        # Reject ANY family other than setups that imported -- not just a known list. A family that
        # imports records a coverage entry with imported>0 (run_pass always records on the import
        # path), so "no entry" == "0 imports"; and iterating every entry closes the case of an
        # UNKNOWN family importing. Only setups may import in a setup-scoped sweep.
        for fam, entry in cov.items():
            if fam == "setups":
                continue
            imported = entry.get("imported")
            if isinstance(imported, int) and imported > 0:
                return False, (f"worker {w.get('index')} imported {imported} {fam} -- workload "
                               f"contaminated (only setups may import; the rest must hash-skip)")
    return True, None


def summarize(workers, report, rc, report_path):
    ws = report.get("phases", {}).get("workers", []) or []
    per_worker_priv = [w.get("peak_private_bytes") for w in ws]
    agg = report.get("aggregate_telemetry", {}) or {}
    unmeasured = agg.get("unmeasured_sample_count")
    missing = [w.get("missing_samples") for w in ws]
    wall = report.get("worker_wall_seconds")
    # Every field the decision rests on must be PRESENT and telemetry EXACTLY zero-gap -- a None
    # (missing field) is not "fine", it is unproven, so it fails.
    telem_complete = (len(ws) == workers
                      and all(isinstance(p, int) for p in per_worker_priv)
                      and unmeasured == 0
                      and all(m == 0 for m in missing))
    fields_ok = (isinstance(wall, (int, float))
                 and isinstance(agg.get("peak_private_bytes"), int)
                 and isinstance(agg.get("peak_working_set_bytes"), int))
    iso_ok, iso_why = _workload_isolated(ws, workers)
    reasons = [
        None if rc == 0 else f"rc={rc}",
        None if not report.get("failed_workers") else f"failed_workers={report.get('failed_workers')}",
        None if telem_complete else (f"telemetry incomplete (workers={len(ws)}/{workers}, "
                                     f"unmeasured={unmeasured}, missing={missing})"),
        None if fields_ok else "missing worker_wall or aggregate peak field",
        None if iso_ok else iso_why,
    ]
    valid = (rc == 0 and not report.get("failed_workers")
             and telem_complete and fields_ok and iso_ok)
    return {
        "workers": workers, "rc": rc, "valid": valid,
        "invalid_reason": None if valid else "; ".join(filter(None, reasons)),
        "worker_wall_s": report.get("worker_wall_seconds"),
        "total_wall_s": report.get("wall_elapsed_seconds"),
        "max_worker_priv_mib": round(max(p for p in per_worker_priv) / MiB) if per_worker_priv
        and all(isinstance(p, int) for p in per_worker_priv) else None,
        "simul_ws_mib": round(agg["peak_working_set_bytes"] / MiB) if agg.get("peak_working_set_bytes") else None,
        "simul_priv_mib": round(agg["peak_private_bytes"] / MiB) if agg.get("peak_private_bytes") else None,
        "run_id": report.get("run_id"),
        "report": os.path.basename(report_path),
        "started_utc": report.get("started_utc"),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=2000, help="setup subset size (default 2000)")
    ap.add_argument("--workers", default="1,2,3,4", help="comma list of worker counts")
    ap.add_argument("--repeats", type=int, default=2, help="runs per worker count (default 2)")
    ap.add_argument("--config", default="Development")
    args = ap.parse_args()

    # Dedupe worker counts (preserve order): a repeated count would just do redundant runs.
    worker_counts = list(dict.fromkeys(int(w) for w in args.workers.split(",") if w.strip()))
    if args.n < 1 or args.repeats < 1 or not worker_counts or any(w < 1 for w in worker_counts):
        raise SystemExit("[sweep] --n, --repeats, and every --workers value must be >= 1")
    dirs, src_files = subset_dirs(args.n)
    if len(dirs) != args.n:
        raise SystemExit(f"[sweep] requested n={args.n} but only {len(dirs)} setup glTFs exist under "
                         f"{SRC}; refusing to sweep a subset that does not match the requested size.")
    if 1 not in worker_counts:
        print("[sweep] NOTE: worker count 1 not requested -- no serial baseline, so speedups will "
              "read '-' (each count still reports absolute wall + memory).", flush=True)
    prov = provenance(args.n, src_files, args.config, args.repeats)
    print(f"[sweep] subset: {len(dirs)} setups; worker counts: {worker_counts}; repeats: "
          f"{args.repeats}; mattekar {prov['mattekar']} engine {prov['engine']}", flush=True)

    rows = []
    t0 = time.time()
    for w in worker_counts:
        for rep in range(1, args.repeats + 1):
            cleared, survivors = preclear(dirs)
            if survivors:
                raise SystemExit(f"[sweep] ABORT: {len(survivors)} setup dir(s) could not be "
                                 f"precleared (locked?), e.g. {survivors[0]}; a stale dir would "
                                 f"hash-skip and understate the measurement.")
            print(f"[sweep] --workers {w} rep {rep}/{args.repeats}: precleared {cleared}; launching",
                  flush=True)
            rc, report, path = run_one(w, args.n, args.config)
            row = summarize(w, report, rc, path)
            row["repeat"] = rep
            rows.append(row)
            print(f"[sweep] --workers {w} rep {rep}: valid={row['valid']} "
                  f"worker_wall={row['worker_wall_s']}s simul_priv={row['simul_priv_mib']}MiB"
                  + (f"  INVALID: {row['invalid_reason']}" if not row['valid'] else ""), flush=True)

    def walls(wc):
        return [r["worker_wall_s"] for r in rows
                if r["workers"] == wc and r["valid"] and r["worker_wall_s"] is not None]
    base_med = statistics.median(walls(1)) if walls(1) else None

    print("\n" + "=" * 92)
    print(f"STATIC SHARD SWEEP  (n={args.n}, {args.config}, mattekar {prov['mattekar']['commit']}"
          f"{'+dirty' if prov['mattekar']['dirty'] else ''}, {args.repeats}x, {time.time() - t0:.0f}s)")
    print("=" * 92)
    print(f"{'workers':>7} {'median wall':>12} {'range':>16} {'speedup':>8} {'max_priv/wkr':>13} "
          f"{'simul_priv*':>12} {'valid':>6}")
    for wc in worker_counts:
        w_all = walls(wc)
        reps = [r for r in rows if r["workers"] == wc]
        valid_reps = [r for r in reps if r["valid"]]
        med = statistics.median(w_all) if w_all else None
        rng = f"{min(w_all):.1f}-{max(w_all):.1f}s" if w_all else "-"
        speedup = f"{base_med / med:.2f}x" if base_med and med else "-"
        priv = max((r["simul_priv_mib"] for r in valid_reps if r["simul_priv_mib"]), default=None)
        maxp = max((r["max_worker_priv_mib"] for r in valid_reps if r["max_worker_priv_mib"]), default=None)
        print(f"{wc:>7} {(f'{med:.1f}s') if med else 'n/a':>12} {rng:>16} {speedup:>8} "
              f"{(str(maxp) + 'MiB') if maxp else 'n/a':>13} "
              f"{(str(priv) + 'MiB') if priv else 'n/a':>12} {f'{len(valid_reps)}/{len(reps)}':>6}")
    print("=" * 92)
    print("* simul_priv = conservative bound over EDITOR processes (tree=False; excludes "
          "ShaderCompileWorker/Zen). Compare with available RAM when sizing workers. "
          "Speedup from MEDIAN worker wall; the range "
          "column shows the spread across repeats -- a close margin needs a matched-pair confirm.")

    all_valid = all(len([r for r in rows if r["workers"] == wc and r["valid"]]) == args.repeats
                    for wc in worker_counts)
    out = os.path.join(REPO, "ue", "Saved", "Logs", "static_shard_sweep.json")
    write_json_atomic(out, {"provenance": prov, "rows": rows, "all_valid": all_valid},
                      indent=2, encoding="utf-8")
    print(f"[sweep] wrote {out}  (all worker counts fully valid: {all_valid})")
    return 0 if all_valid else 1


if __name__ == "__main__":
    sys.exit(main())
