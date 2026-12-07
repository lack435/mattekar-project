"""Shared per-family import detail report (plan 3.2).

Static and GFX importers emit per-chunk timing, memory, and singleton pass details
using `mattekar.import-detail.v2`. `read_detail` also normalizes historical v1
skeletal reports so the generic report viewer can inspect existing files. The
skeletal writer and cohort launcher are retired.

These importers run INSIDE the UE editor commandlet, so `sample_self_memory`
measures THEIR OWN process (GetProcessMemoryInfo on the current process) -- unlike
`proc_telemetry.py`, which samples an external child from the orchestrator. The
two are complementary: the launcher's external tree samples give wall-clock CPU/IO,
these in-process snapshots give the importer's own working set and private bytes at
each phase boundary.

WRITTEN INCREMENTALLY through `manifest_io`'s atomic writer: each chunk is appended
and flushed as its phases complete, so a run killed mid-family still yields every
completed phase (ground rule 2), and a kill mid-write cannot truncate the report.
Stdlib-only and no `unreal` dependency, so it imports both inside the editor and in
plain-Python tests. Rides along with the `ue` component, so no bundle allowlist
entry is needed (unlike modules under `tools/`).
"""

import ctypes
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import manifest_io  # noqa: E402  (same dir; path bootstrap above)

SCHEMA = "mattekar.import-detail.v2"
SCHEMA_V1_SKELETAL = "mattekar.skeletal-import-detail.v1"


class _ProcessMemoryCountersEx(ctypes.Structure):
    _fields_ = [
        ("cb", ctypes.c_ulong),
        ("PageFaultCount", ctypes.c_ulong),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
        ("PrivateUsage", ctypes.c_size_t),
    ]


def sample_self_memory():
    """This (Unreal) process's memory counters, or None off Windows / on failure.

    Keep counter names aligned with proc_telemetry's per-process reports so worker
    sizing can compare peak_private_bytes and peak_working_set_bytes. These are
    process lifetime peaks, not a process tree's simultaneous memory use."""
    if os.name != "nt":
        return None
    counters = _ProcessMemoryCountersEx()
    counters.cb = ctypes.sizeof(counters)
    try:
        get_current = ctypes.windll.kernel32.GetCurrentProcess
        get_current.restype = ctypes.c_void_p
        get_memory = ctypes.windll.psapi.GetProcessMemoryInfo
        get_memory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong]
        get_memory.restype = ctypes.c_int
        if not get_memory(get_current(), ctypes.byref(counters), counters.cb):
            return None
    except (AttributeError, OSError, TypeError, ValueError):
        return None
    return {
        "working_set_bytes": int(counters.WorkingSetSize),
        "peak_working_set_bytes": int(counters.PeakWorkingSetSize),
        "private_bytes": int(counters.PrivateUsage),
        "peak_private_bytes": int(counters.PeakPagefileUsage),
        "page_faults": int(counters.PageFaultCount),
    }


def _record_phase(record, name, t0, end):
    """Write one phase's seconds, unix interval, and process memory-after onto a
    record dict (a chunk's, or the report's top level). Shared by the `with`-style
    _PhaseTimer and the imperative record_phase, so both produce identical fields."""
    record.setdefault("phase_seconds", {})[name] = round(end - t0, 3)
    record.setdefault("phase_intervals_unix_seconds", {})[name] = [t0, end]
    record[f"memory_after_{name}"] = sample_self_memory()


class _PhaseTimer:
    """Times one named phase and, on exit, records its seconds, unix interval, and
    the process memory AFTER it -- onto whichever record dict it was opened on
    (a chunk, or the report's top level)."""

    def __init__(self, report, record, name):
        self._report = report
        self._record = record
        self._name = name
        self._t0 = None

    def __enter__(self):
        if self._t0 is not None:
            raise RuntimeError(f"phase timer {self._name!r} re-entered; open a fresh "
                               "one per phase")
        self._t0 = time.time()
        return self

    def __exit__(self, *_exc):
        _record_phase(self._record, self._name, self._t0, time.time())
        self._report.flush()
        return False  # never swallow: a failing phase must still propagate


class _ChunkRecord:
    """One chunk of a family import. Appended to the report at begin, so a kill
    mid-chunk still leaves the phases that had completed."""

    def __init__(self, report, record):
        self._report = report
        self.record = record

    def phase(self, name):
        return _PhaseTimer(self._report, self.record, name)

    def record_phase(self, name, t0, end):
        """Imperative alternative to `phase()`, for callers that already bracket a
        phase with their own `t0 = time.time()` ... timing (e.g. run_pass keeps its
        own accumulators): records the same fields without a nested `with`."""
        _record_phase(self.record, name, t0, end)
        self._report.flush()

    def note(self, key, value):
        self.record[key] = value
        self._report.flush()


class DetailReport:
    """A `mattekar.import-detail.v2` report, written incrementally.

    `path=None` disables PERSISTENCE only: the in-memory report still builds and
    every method still runs (the overhead is negligible), but nothing is ever
    written. So a caller can pass an unset env var straight through without
    branching -- measurement is optional and its absence must never change the
    import or fail on a missing path.
    """

    def __init__(self, path, family, source, extra=None):
        self.path = path
        # Fail-OPEN: the first write error disables the report and no method raises.
        # Measurement must never break an import -- the cold launcher enables the
        # report on every run, so a disk-full/locked/non-writable path must cost a
        # logged warning, not an aborted import.
        self.writable = True
        self.data = {
            "schema": SCHEMA,
            "family": family,
            "status": "running",
            "started_unix_seconds": time.time(),
            "source": source,
            "memory_at_start": sample_self_memory(),
            "chunks": [],
            "singleton_passes": [],
            "coverage": [],
        }
        if extra:
            self.data.update(extra)
        self.flush()

    def record_coverage(self, family, total, imported, skipped, empty):
        """Record a model family's per-run accounting so a consumer can verify that EVERY source
        file was resolved: imported + skipped(unchanged) + empty(no-geometry) must equal total. A
        StaticMesh that fails to import is logged and the pass continues, so it shows up here as a
        shortfall (total > imported+skipped+empty) even though status finishes 'ok'. The sharded
        launcher fails a worker whose coverage is short (a silent partial import)."""
        self.data.setdefault("coverage", []).append({
            "family": family, "total": total, "imported": imported,
            "skipped": skipped, "empty": empty,
            "accounted": imported + skipped + empty,
        })
        self.flush()

    def flush(self):
        if not self.path or not self.writable:
            return
        try:
            manifest_io.write_json_atomic(self.path, self.data, indent=2,
                                          encoding="ascii", newline="\n",
                                          trailing_newline=True)
        except (OSError, ValueError) as exc:
            self.writable = False
            try:
                sys.stderr.write(
                    f"[import_detail] write to {self.path} failed ({exc}); disabling "
                    "the import detail report for the rest of this run\n")
            except (OSError, ValueError):
                pass  # a broken stderr must not be the thing that breaks the import

    def note(self, key, value):
        """Record a top-level field (e.g. a family-wide hash-scan time) and flush."""
        self.data[key] = value
        self.flush()

    def top_phase(self, name):
        """A phase timer that records onto the report's TOP level -- for family-wide
        steps outside the chunk loop (hash scan, shared-material preload)."""
        return _PhaseTimer(self, self.data, name)

    def begin_chunk(self, index, extra=None):
        record = {
            "index": index,
            "memory_before": sample_self_memory(),
            "phase_seconds": {},
            "phase_intervals_unix_seconds": {},
        }
        if extra:
            record.update(extra)
        self.data["chunks"].append(record)
        self.flush()
        return _ChunkRecord(self, record)

    def pass_timer(self, name, extra=None):
        """Time one SINGLETON pass (a one-shot pass with no chunk loop) and append
        its record to `singleton_passes`. The record is appended at __enter__ so a
        kill during the pass still shows it was running, and finalized on __exit__.
        """
        return _SingletonPass(self, name, extra)

    def finish(self, status="ok", extra=None):
        self.data["status"] = status
        self.data["finished_unix_seconds"] = time.time()
        self.data["memory_at_finish"] = sample_self_memory()
        if extra:
            self.data.update(extra)
        self.flush()
        return self.path


class _SingletonPass:
    def __init__(self, report, name, extra):
        self._report = report
        self._name = name
        self._extra = extra
        self._t0 = None

    def __enter__(self):
        if self._t0 is not None:
            raise RuntimeError(f"singleton pass {self._name!r} re-entered; open a "
                               "fresh one per pass")
        self._t0 = time.time()
        # Boundary memory is sampled HERE, not at construction: __enter__ is the
        # actual start of the pass, and appending the record only now means a
        # constructed-but-never-entered timer leaves nothing in the report.
        self._record = {"name": self._name, "status": "running",
                        "memory_before": sample_self_memory()}
        if self._extra:
            self._record.update(self._extra)
        self._report.data["singleton_passes"].append(self._record)
        self._report.flush()
        return self

    def __exit__(self, exc_type, *_rest):
        end = time.time()
        self._record["seconds"] = round(end - self._t0, 3)
        self._record["interval_unix_seconds"] = [self._t0, end]
        self._record["memory_after"] = sample_self_memory()
        # A pass that raised is recorded as failed rather than silently timed: the
        # report is the whole output of a measurement run, so a lie is worse than a
        # gap. The exception still propagates (we never swallow).
        self._record["status"] = "ok" if exc_type is None else "failed"
        self._report.flush()
        return False

    def note(self, key, value):
        self._record[key] = value
        self._report.flush()


def read_detail(path, description="import detail report"):
    """Parse a v2 report, or a v1 skeletal report normalized to look like one.

    Returns None when absent (ordinary first run); raises `ManifestReadError` on a
    present-but-unreadable file AND on an unsupported schema, matching the repo
    convention that a corrupt or unrecognized report is reported, not silently
    accepted. A normalized report always has the v2-required `family`,
    `singleton_passes`, and `chunks`, so a generic v2 consumer can read either kind
    without a `KeyError` -- v1 reports get `family="skeletal"` (forced, not
    defaulted, since a v1 report has no legitimate family of its own) and keep
    their original schema under `schema_original`.
    """
    report = manifest_io.read_json_manifest(path, default=None, description=description,
                                            expect=dict)
    if report is None:
        return None
    schema = report.get("schema")
    if schema == SCHEMA_V1_SKELETAL:
        report["family"] = "skeletal"
        report["schema_original"] = SCHEMA_V1_SKELETAL
        report["schema"] = SCHEMA
    elif schema != SCHEMA:
        raise manifest_io.ManifestReadError(
            f"{description} at {path} has unsupported schema {schema!r}; expected "
            f"{SCHEMA!r} or {SCHEMA_V1_SKELETAL!r}. {manifest_io.GENERATED_REMEDY}")
    # Validate, do not merely fill: a present-but-wrong value (chunks: null,
    # singleton_passes: {}, an empty family) would sail through a setdefault and
    # TypeError in a downstream consumer instead of being reported here.
    family = report.get("family")
    if not isinstance(family, str) or not family:
        raise manifest_io.ManifestReadError(
            f"{description} at {path}: 'family' must be a non-empty string, got "
            f"{family!r}. {manifest_io.GENERATED_REMEDY}")
    for key in ("chunks", "singleton_passes"):
        value = report.setdefault(key, [])
        if not isinstance(value, list):
            raise manifest_io.ManifestReadError(
                f"{description} at {path}: {key!r} must be a list, got "
                f"{type(value).__name__}. {manifest_io.GENERATED_REMEDY}")
    return report
