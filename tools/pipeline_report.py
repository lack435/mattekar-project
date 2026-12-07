"""Stitched run report for the content-pack pipeline.

Plan sections 3.5 and 3.7. Until now the pipeline emitted `[ACPACK]` markers for
seven coarse phases and nothing else: the 19 datpipe export commands were one
`step=export`, the three import families were one `step=import`, and the cook --
203,864 packages and the largest single block of install time -- was one opaque
`run_step("cook+stage+pak")`. A measurement run costs 1-2+ hours, so anything not
recorded costs another run to learn.

WHAT THIS RECORDS

- one entry per SUBSTEP (each export command, each import family, the label, the
  cook), not per phase;
- process-tree telemetry for each: CPU, I/O, peak memory, process counts, taken
  through `ue/Tools/proc_telemetry.py`'s job-object accounting, which is why a
  wrapper like `cmd /c RunUAT.bat` no longer hides the work beneath it;
- an environment block, because a number without its provenance is not evidence
  (plan section 1's rule): product and engine commit, editor config, machine,
  cache posture.

WRITTEN INCREMENTALLY. Ground rule 2: a failure at minute 70 must still yield 70
minutes of data. Every completed substep is flushed as it lands, so the report is
readable at any moment and a killed run keeps everything before the kill. It goes
through manifest_io's atomic writer, so a kill mid-write cannot truncate it.

THE ACTIVE SUBSTEP survives a kill too, but through a SEPARATE tiny sidecar
(`<report>.progress`), not the report proper. Rewriting the whole report every
second would rewrite the full sample series of every completed substep -- the
cook alone accumulates thousands of samples -- so the in-progress substep's live
figures (elapsed, sample count, latest cumulative CPU and peak commit) go to a
constant-size sidecar instead. A mid-cook kill therefore still shows what was
running and how far it got; the full per-second series is folded into the report
when the substep completes, and the sidecar is removed.

READER CONTRACT for the sidecar: the MAIN REPORT is authoritative. The sidecar is
retained deliberately when its substep was interrupted (never durably recorded),
and only best-effort-removed otherwise, so a reader must treat a sidecar as live
ONLY when its `active_substep.label` is absent from the report's `substeps`. A
sidecar whose substep already appears in the report -- or that is marked
`stale` -- is a leftover, not a running step. This is why a delete that loses a
race to a lock is harmless: the report already disproves it.

Sidecar writes are strictly best-effort and can NEVER disable the main report: a
transient lock on the sidecar must not cost the completed substeps.

REPORTING NEVER FAILS A BUILD. Main-report writes go through `_write`, which on
the first I/O error logs once, disables all further writing, and returns rather
than raising. Sidecar writes go through `_best_effort_write`, which swallows
errors and never disables the report -- a lock on the optional sidecar must not
cost the completed substeps. Either way nothing raises: the report is
instrumentation, not a prerequisite, and a full disk must not turn a successful
cook into a failed install.

NOT A REPLACEMENT FOR THE MARKERS. The wizard parses `[ACPACK]` from stdout to
drive its progress bar and ETA; that contract is unchanged. This is the machine
-readable record the markers were never meant to be.
"""

import json
import os
import platform
import subprocess
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ue", "Tools"))
import manifest_io  # noqa: E402
import proc_telemetry  # noqa: E402

SCHEMA = "mattekar.content-pack-run.v1"

# Written into the bundle's tools/ directory at bundle-build time (see
# make_product_bundle.py). An installed bundle has no .git, so this is the only
# way product/engine commits reach a report produced on a player's machine.
BUNDLE_STAMP = "build_stamp.json"


def _git(repo, *args):
    """A short git read, or None. Never fatal: a shipped bundle has no .git."""
    if not repo:
        return None
    try:
        out = subprocess.run(["git", "-C", repo, *args], capture_output=True,
                             text=True, timeout=15)
    except (OSError, subprocess.SubprocessError):
        return None
    return out.stdout.strip() or None if out.returncode == 0 else None


def _git_dirty(repo):
    """True, False, or None -- and None is not the same as False.

    The previous code wrote `bool(_git(repo, "status", "--porcelain"))`, which
    reports a clean tree AND a git-less bundle AND a failed git call all as
    `False`. In a bundle that is a confident lie: it stamps every report "clean"
    when it simply could not look. So this distinguishes cannot-tell (None) from a
    verified clean/dirty answer.
    """
    if not repo:
        return None
    try:
        out = subprocess.run(["git", "-C", repo, "status", "--porcelain"],
                             capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.SubprocessError):
        return None
    if out.returncode != 0:
        return None
    return bool(out.stdout.strip())


def _bundle_stamp():
    """The commits stamped into the bundle at build time, or None on a dev tree."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), BUNDLE_STAMP)
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return None


def environment_block(repo, engine_dir=None, extra=None):
    """Provenance for every number this run produces.

    Plan section 1: no measurement enters the record without run id, product and
    engine commit, editor config, cache state, tree, and machine. On a dev tree
    the commits come from git; a shipped bundle has no `.git`, so they fall back
    to the build-time stamp, and `provenance_source` records which path applied.
    When neither is available a commit is None -- recording the absence rather
    than inventing a value.
    """
    product_commit = _git(repo, "rev-parse", "HEAD")
    engine_commit = _git(engine_dir, "rev-parse", "HEAD") if engine_dir else None
    provenance = "git" if (product_commit or engine_commit) else None
    if product_commit is None or engine_commit is None:
        stamp = _bundle_stamp()
        if stamp:
            if product_commit is None:
                product_commit = stamp.get("product_commit")
            if engine_commit is None:
                engine_commit = stamp.get("engine_commit")
            provenance = "bundle_stamp" if provenance is None else "git+bundle_stamp"
    block = {
        "recorded_unix_seconds": time.time(),
        "product_commit": product_commit,
        "product_branch": _git(repo, "rev-parse", "--abbrev-ref", "HEAD"),
        "product_dirty": _git_dirty(repo),
        "engine_commit": engine_commit,
        "provenance_source": provenance or "unknown",
        "machine": platform.node(),
        "os_version": platform.version(),
        "python": sys.version.split()[0],
        "cpu_count_logical": os.cpu_count(),
    }
    system = proc_telemetry.sample_system()
    if system:
        block["total_physical_bytes"] = system.get("system_total_physical_bytes")
        block["available_physical_bytes"] = system.get(
            "system_available_physical_bytes")
    if extra:
        block.update(extra)
    return block


class RunReport:
    """Accumulates substep records and flushes after each one.

    Every write is best-effort: the first I/O failure disables the report and no
    later call raises. A report that cannot be written must never be the reason a
    build fails.
    """

    def __init__(self, path, environment):
        self.path = path
        self.progress_path = path + ".progress"
        self.writable = True
        # False while a substep has been checkpointed to the sidecar but not yet
        # durably recorded into the report. finish() must not drop the sidecar in
        # that state, or an interrupted substep leaves no record at all.
        self._active_recorded = True
        self.data = {
            "schema": SCHEMA,
            "environment": environment,
            "started_unix_seconds": time.time(),
            "phases": [],
            "substeps": [],
            "completed": False,
        }
        self.flush()

    def _write(self, path, data):
        """Atomic write that never raises. Disables the report on first failure.

        Returns True only on a durable write, so callers can order side effects
        (dropping the progress sidecar) strictly AFTER the main report has the data.
        """
        if not self.writable:
            return False
        try:
            manifest_io.write_json_atomic(path, data, indent=1, encoding="utf-8",
                                          newline="\n")
            return True
        except (OSError, ValueError) as exc:
            self.writable = False
            try:
                sys.stderr.write(
                    f"[pipeline_report] write to {path} failed ({exc}); disabling "
                    "the run report for the rest of this run\n")
            except (OSError, ValueError):
                pass  # a broken stderr must not be the thing that raises
            return False

    def flush(self):
        return self._write(self.path, self.data)

    def _best_effort_write(self, path, data):
        """Write for the SIDECAR only. Never raises, and never disables the run
        report: a lock on the optional sidecar must not suppress the main report's
        own flushes (that would trade completed substeps for a live convenience)."""
        try:
            manifest_io.write_json_atomic(path, data, indent=1, encoding="utf-8",
                                          newline="\n")
        except (OSError, ValueError):
            pass

    def checkpoint_active(self, active):
        """Live summary of the in-progress substep, to the small sidecar file.

        Constant size, so it is cheap to rewrite every poll; the full sample series
        is only ever written into the report proper, on substep completion. A
        checkpoint marks the report as having an unrecorded active substep.
        """
        self._active_recorded = False
        self._best_effort_write(self.progress_path, {
            "schema": SCHEMA, "report": os.path.basename(self.path),
            "active_substep": active})

    def _clear_active(self):
        """Nothing needs the sidecar now -- drop it.

        If the file cannot be deleted (a share/AV lock), leave an explicit tombstone
        instead, so a reader never mistakes a leftover for a live substep. Both the
        delete and the tombstone are best-effort: the main report is authoritative
        (see the module docstring), so a sidecar that outlives a race is harmless.
        """
        try:
            os.remove(self.progress_path)
            return
        except FileNotFoundError:
            return
        except OSError:
            pass
        self._best_effort_write(self.progress_path, {
            "schema": SCHEMA, "active_substep": None, "stale": True})

    def record_substep(self, phase, label, command, result):
        """Record one measured child, flush the report, THEN drop the sidecar.

        Order matters for crash-survivability: the sidecar is the only record of
        this substep until the report is durably rewritten with the full entry. If
        the main write fails (or a kill lands between the two), the sidecar is kept,
        so no interval ever has neither record.

        `result` is a `proc_telemetry.run_monitored` result. The whole sample series
        is kept: subphase attribution (plan 3.6) correlates log-derived intervals
        against it afterwards, and that is impossible from summaries alone.
        """
        entry = {
            "phase": phase,
            "label": label,
            "command": command if isinstance(command, str)
            else subprocess.list2cmdline(command),
            "return_code": result.get("return_code"),
            "elapsed_seconds": result.get("elapsed_seconds"),
            "started_unix_seconds": result.get("process_started_unix_seconds"),
            # False when this substep fell back to the plain runner (no telemetry
            # was available), so the record is never mistaken for a measured one.
            "telemetry_available": result.get("telemetry_available", True),
        }
        for key, value in result.items():
            if key.startswith("tree_") or key.startswith("observed_") or key in (
                    "cpu_seconds", "average_cpu_cores", "peak_commit_bytes",
                    "peak_working_set_bytes", "peak_private_bytes",
                    "read_bytes", "write_bytes", "sample_count"):
                entry[key] = value
        entry["samples"] = result.get("samples", [])
        self.data["substeps"].append(entry)
        if self.flush():
            # Durably recorded: only now is it safe to drop the sidecar.
            self._active_recorded = True
            self._clear_active()
        return entry

    def record_phase(self, label, ok, elapsed_seconds):
        self.data["phases"].append({
            "label": label, "ok": bool(ok),
            "elapsed_seconds": round(elapsed_seconds, 3),
        })
        self.flush()

    def finish(self, ok):
        self.data["completed"] = True
        self.data["ok"] = bool(ok)
        self.data["finished_unix_seconds"] = time.time()
        flushed = self.flush()
        # Drop the sidecar only when the final report is durable AND no active
        # substep went unrecorded. A post-launch failure raises out of measured_step
        # before record_substep runs, so its substep is only in the sidecar -- a
        # failing finish() must keep it, not delete the one record of what died.
        if flushed and self._active_recorded:
            self._clear_active()
        return self.path
