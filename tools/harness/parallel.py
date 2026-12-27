"""Run a unittest discovery across worker processes.

    python -B -m tools.harness.parallel [-j N] [-s tools/harness] [-p 'test_*.py']

Same discovery and verdict as `python -B -m unittest discover -s tools/harness -t .
-p 'test_*.py'`, but jobs run concurrently in a pool of worker processes, so the
wall time approaches the slowest job instead of the sum of all of them. A job is a
module with module fixtures, a class with class fixtures, or else a single test, so
every fixture still brackets the tests that share it exactly once. Jobs share one
process per worker, as tests share one process in a serial run. Captured output is
shown only for failing tests (unittest's buffer mode). Each run records its job
durations in out/harness/durations.json under the discovery root, and the next run
starts the slowest jobs first.

Tests run inside the workers, so a test can damage or kill its worker. A worker that
exits abnormally fails the run, which reports the worker's exit code and the job it
was running or had last finished, and still reports every job that did finish. Jobs
are never retried: a retry could turn a real failure into a pass. On Windows the
workers, and any process a test starts, end when the runner ends, so a runner killed
by a caller's timeout leaves nothing behind.

By default there is one worker per core, but no more than the memory the machine has
free carries (_WORKER_MEMORY_BYTES each): the largest payload checks need over a
gigabyte, and on a VM with many cores and little memory the kernel would kill workers.

The suite reads tracked payloads, content and scripts across the tree, so it needs a
full checkout. Before discovery the runner asks git which tracked files are marked
skip-worktree (a sparse checkout's excluded cone) and absent from disk; if any are, it
names them and stops, since the run would fail on setup rather than on the branch.
--allow-absent-inputs runs anyway: tests that read those files still fail, never skip.

--exclude-modules FILE leaves out the test modules FILE names. CI's Linux checks passes the
modules its Public export gate job already runs identically in the exported tree.
"""
import argparse
import ctypes
from concurrent.futures import ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
import io
import json
import math
import multiprocessing
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest

# The memory one worker is budgeted when the default worker count is chosen. Most jobs
# need a few hundred megabytes; the largest mesh-payload checks parse JSON past a gigabyte.
_WORKER_MEMORY_BYTES = 1 << 30

# How many of a worker's earlier jobs to name when it dies between jobs.
_RECENT_JOBS = 5

# How many directories of absent inputs to name before summarizing the rest.
_ABSENT_GROUPS_SHOWN = 8

# This worker's job journal. Each worker appends to its own file, named for its pid.
_journal = None


def _flatten(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from _flatten(test)
        else:
            yield test


def _has_class_fixture(test_class):
    return (test_class.setUpClass.__func__ is not unittest.TestCase.setUpClass.__func__
            or test_class.tearDownClass.__func__ is not unittest.TestCase.tearDownClass.__func__)


def _has_module_fixture(test_class):
    module = sys.modules[test_class.__module__]
    return hasattr(module, "setUpModule") or hasattr(module, "tearDownModule")


def _without_modules(suite, modules):
    """The suite minus every test whose module is named in `modules` (dotted names). A test
    the loader could not import (unittest's _FailedTest) is always kept, so an import failure
    still fails the run."""
    kept = unittest.TestSuite()
    for test in _flatten(suite):
        module = type(test).__module__
        if module.startswith("unittest.") or module not in modules:
            kept.addTest(test)
    return kept


def _jobs(suite):
    """Split the suite into jobs in discovery order: a module with module fixtures is
    one job, a class with class fixtures is one job (their tests share that setup),
    and any other test is a job of its own. A test the loader could not import
    (unittest's _FailedTest) has no addressable id, so it runs in the parent."""
    jobs = {}
    inline = unittest.TestSuite()
    for test in _flatten(suite):
        test_class = type(test)
        if test_class.__module__.startswith("unittest."):
            inline.addTest(test)
            continue
        if _has_module_fixture(test_class):
            key = test_class.__module__
        elif _has_class_fixture(test_class):
            key = f"{test_class.__module__}.{test_class.__qualname__}"
        else:
            key = test.id()
        jobs.setdefault(key, []).append(test.id())
    return list(jobs.items()), inline


class _Outcome:
    def __init__(self, name, result, seconds):
        self.name = name
        self.seconds = seconds
        self.run = result.testsRun
        self.failures = [(test.id(), text) for test, text in result.failures]
        self.errors = [(test.id(), text) for test, text in result.errors]
        self.skipped = len(result.skipped)
        self.skipped_ids = [test.id() for test, _reason in result.skipped]
        self.expected_failures = len(result.expectedFailures)
        self.unexpected_successes = [test.id() for test in result.unexpectedSuccesses]


def _run(suite, name):
    started = time.perf_counter()
    result = unittest.TextTestResult(io.StringIO(), descriptions=True, verbosity=0)
    result.buffer = True
    suite.run(result)
    return _Outcome(name, result, time.perf_counter() - started)


def _detach_stdin():
    """Point fd 0 (and on Windows STD_INPUT_HANDLE) at os.devnull so workers and their
    subprocesses never inherit a caller's stdin pipe.

    multiprocessing.util._close_stdin() replaces sys.stdin on a new fd without closing fd 0,
    leaving subprocesses spawned without stdin=DEVNULL attached to the caller's pipe. On
    Windows a pending read on an inherited anonymous pipe blocks later children in
    GetFileType(STD_INPUT_HANDLE) at startup.
    """
    devnull = os.open(os.devnull, os.O_RDONLY)
    if devnull != 0:
        try:
            os.dup2(devnull, 0)
        finally:
            os.close(devnull)
    if os.name == "nt":
        import msvcrt
        from ctypes import wintypes
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.SetStdHandle.restype = wintypes.BOOL
        kernel32.SetStdHandle.argtypes = (wintypes.DWORD, wintypes.HANDLE)
        kernel32.SetStdHandle(wintypes.DWORD(-10), msvcrt.get_osfhandle(0))


def _init_worker(journal_directory):
    global _journal
    _detach_stdin()
    _journal = Path(journal_directory) / str(os.getpid())


def _note(event, name):
    with _journal.open("a", encoding="utf-8") as journal:
        journal.write(f"{event} {name}\n")


def _run_job(name, test_ids):
    _note("start", name)
    suite = unittest.defaultTestLoader.loadTestsFromNames(test_ids)
    outcome = _run(suite, name)
    _note("end", name)
    return outcome


class _TrackedContext:
    """The default multiprocessing context, keeping every worker the pool starts: a
    broken pool forgets its workers, and their exit codes say which one died."""

    def __init__(self):
        self._context = multiprocessing.get_context()
        self.workers = []

    def __getattr__(self, name):
        return getattr(self._context, name)

    def Process(self, *args, **kwargs):
        worker = self._context.Process(*args, **kwargs)
        self.workers.append(worker)
        return worker


def _collect(pool, jobs):
    """Run the jobs, returning the outcomes of those that finished and the names of
    those that did not because a worker's death broke the pool."""
    futures = []
    try:
        for name, ids in jobs:
            futures.append((name, pool.submit(_run_job, name, ids)))
    except BrokenProcessPool:
        pass  # jobs[len(futures):] were never submitted
    outcomes = []
    unfinished = [name for name, _ in jobs[len(futures):]]
    for name, future in futures:
        try:
            outcomes.append(future.result())
        except BrokenProcessPool:
            unfinished.append(name)
    return outcomes, unfinished


def _pool_broke(pool):
    """Whether a shut-down pool broke, even if every job had already finished: submit
    reports a broken pool ahead of a shut-down one, and runs nothing either way."""
    try:
        pool.submit(int)
    except BrokenProcessPool:
        return True
    except RuntimeError:
        pass
    return False


def _journal_lines(worker, journal_directory):
    try:
        return (Path(journal_directory) / str(worker.pid)).read_text(encoding="utf-8").splitlines()
    except OSError:
        return []


def _describe_death(worker, lines):
    """What a dead worker was doing, from the journal it left."""
    summary = f"Worker {worker.name} (pid {worker.pid}) died with exit code {worker.exitcode}"
    if not lines:
        return f"{summary} before it started a job"
    event, name = lines[-1].split(" ", 1)
    if event == "start":
        return f"{summary} while running {name}"
    # A job that damages its worker (a closed handle, say) can leave it to die while
    # waiting for the next job, so the jobs it already ran are the suspects.
    earlier = [line.split(" ", 1)[1] for line in lines if line.startswith("end ")][-_RECENT_JOBS:]
    suspects = "".join(f"\n    {job}" for job in reversed(earlier))
    return f"{summary} between jobs. It last finished, most recent first:{suspects}"


def _dead_workers(workers, journal_directory, pool_broke):
    """Describe the workers that died; a healthy run has none, because every worker
    then exits 0 between jobs and the pool does not break."""
    journals = {worker.pid: _journal_lines(worker, journal_directory) for worker in workers}

    def died(worker):
        if worker.exitcode == 0:
            return bool(journals[worker.pid]) and journals[worker.pid][-1].startswith("start ")
        return worker.exitcode not in (None, -signal.SIGTERM)

    dead = [worker for worker in workers if died(worker)]
    # A pool that breaks terminates its surviving workers, so a worker that exited 0
    # left by itself. The terminated ones are not the cause unless nothing else is.
    if pool_broke:
        dead = dead or [worker for worker in workers if worker.exitcode == 0]
    dead = dead or [worker for worker in workers if worker.exitcode == -signal.SIGTERM]
    return [_describe_death(worker, journals[worker.pid]) for worker in dead]


def _contain_workers():
    """On Windows, end the workers when the runner ends, however it ends: put the runner in
    a job object that kills every process in it once its last handle closes, and the
    workers it starts join that job. Without it a runner killed by a caller's timeout
    leaves its workers running, and they hold the caller's output pipe open (#3900).
    Only the command-line runner does this: the job lasts as long as the process, so an
    in-process caller of main() would be bound to it after main() returned. Best effort:
    a runner that cannot make the job still runs."""
    if os.name != "nt":
        return
    import ctypes
    from ctypes import wintypes

    class _BasicLimits(ctypes.Structure):
        _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                    ("LimitFlags", wintypes.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                    ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", wintypes.DWORD),
                    ("Affinity", ctypes.c_size_t), ("PriorityClass", wintypes.DWORD),
                    ("SchedulingClass", wintypes.DWORD)]

    class _ExtendedLimits(ctypes.Structure):
        _fields_ = [("BasicLimitInformation", _BasicLimits), ("IoInfo", ctypes.c_uint64 * 6),
                    ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                    ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateJobObjectW.restype = wintypes.HANDLE
    kernel32.CreateJobObjectW.argtypes = (wintypes.LPVOID, wintypes.LPCWSTR)
    kernel32.SetInformationJobObject.restype = wintypes.BOOL
    kernel32.SetInformationJobObject.argtypes = (wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID,
                                                 wintypes.DWORD)
    kernel32.AssignProcessToJobObject.restype = wintypes.BOOL
    kernel32.AssignProcessToJobObject.argtypes = (wintypes.HANDLE, wintypes.HANDLE)
    kernel32.GetCurrentProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    job = kernel32.CreateJobObjectW(None, None)
    if not job:
        return
    limits = _ExtendedLimits()
    # KILL_ON_JOB_CLOSE, and BREAKAWAY_OK so a process started with CREATE_BREAKAWAY_FROM_JOB
    # still may leave, as it may outside the runner.
    limits.BasicLimitInformation.LimitFlags = 0x2000 | 0x800
    if not (kernel32.SetInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits))
            and kernel32.AssignProcessToJobObject(job, kernel32.GetCurrentProcess())):
        kernel32.CloseHandle(job)
        print(f"note: workers are not tied to this runner ({ctypes.WinError(ctypes.get_last_error())})",
              file=sys.stderr)
        return
    # The handle stays open for the life of this process; the system closes it at exit.


def available_memory():
    """The bytes of physical memory free for new work now, or None when unknown."""
    try:
        with open("/proc/meminfo", encoding="ascii") as meminfo:
            for line in meminfo:
                if line.startswith("MemAvailable:"):
                    return int(line.split()[1]) * 1024
    except (OSError, ValueError, IndexError):
        pass
    if sys.platform == "win32":
        class MemoryStatus(ctypes.Structure):
            _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                        ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                        ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                        ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                        ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
        status = MemoryStatus()
        status.dwLength = ctypes.sizeof(MemoryStatus)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            return status.ullAvailPhys
    return None


def _default_jobs(cores, available):
    """One worker per core, capped by what the free memory carries; at least one."""
    if available is None:
        return cores
    return max(1, min(cores, available // _WORKER_MEMORY_BYTES))


def _durations_path(top):
    # Under the discovery root's gitignored out/, so each checkout keeps its own.
    return Path(top) / "out" / "harness" / "durations.json"


def _load_durations(path):
    """The previous runs' job durations, or {} when there are none to trust: the order
    they give is only a scheduling hint, never part of the verdict."""
    try:
        durations = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    if not isinstance(durations, dict):
        return {}
    return {name: seconds for name, seconds in durations.items()
            if isinstance(seconds, (int, float)) and not isinstance(seconds, bool)
            and math.isfinite(seconds)}


def _save_durations(path, durations, outcomes):
    merged = {**durations, **{outcome.name: round(outcome.seconds, 3) for outcome in outcomes}}
    try:
        # Imported here, not at module load: a sparse checkout without ue/ must still reach
        # the absent-input check in main() rather than die importing the runner.
        from ue.Tools.manifest_io import write_json_atomic
        write_json_atomic(str(path), merged, sort_keys=True)
    except (ImportError, OSError):
        pass  # a read-only or sparse checkout still runs; the next run just schedules unsorted


def _git(top, *args):
    """git's stdout in top, or None when git is missing or top is no work tree."""
    try:
        return subprocess.run(["git", "-C", str(top), *args], stdin=subprocess.DEVNULL,
                              capture_output=True, check=True, timeout=60).stdout
    except (OSError, subprocess.SubprocessError):
        return None


def _absent_tracked_inputs(top):
    """The tracked files under top that git marks skip-worktree and that are not on disk,
    relative to top: what a sparse checkout leaves of its excluded cone (#4191). Empty
    outside a git work tree, so a tree git cannot read runs as before."""
    listing = _git(top, "ls-files", "-v", "-z")
    if not listing:
        return []
    absent = []
    for entry in listing.split(b"\0"):
        # -v tags skip-worktree S, or s when the file is also assume-unchanged.
        if entry[:2] in (b"S ", b"s "):
            path = os.fsdecode(entry[2:])
            if not os.path.lexists(os.path.join(top, path)):
                absent.append(path)
    return absent


def _describe_absent_inputs(top, absent):
    """Which inputs are absent, grouped by directory, and how to get them back."""
    groups = {}
    for path in absent:
        parts = path.split("/")
        # The directory three deep (or the file's own, if shallower) names the payload.
        group = "/".join(parts[:min(3, len(parts) - 1)])
        group = f"{group}/" if group else path
        groups[group] = groups.get(group, 0) + 1
    ranked = sorted(groups.items(), key=lambda item: (-item[1], item[0]))
    lines = [f"This checkout lacks {len(absent)} tracked file(s): git marks them skip-worktree "
             "(a sparse checkout leaves its excluded paths so) and they are not on disk."]
    lines += [f"  {group}  ({count})" for group, count in ranked[:_ABSENT_GROUPS_SHOWN]]
    if len(ranked) > _ABSENT_GROUPS_SHOWN:
        lines.append(f"  ... and {len(ranked) - _ABSENT_GROUPS_SHOWN} more")
    lines.append("The suite reads tracked payloads, content and scripts across the tree, so a run "
                 "here fails on the checkout, not on the branch. Run it from a full checkout, or "
                 "restore them:")
    # The paths above are relative to top, so every command runs there.
    git_in_top = f'git -C "{Path(top).resolve()}"'
    if (_git(top, "config", "--bool", "core.sparseCheckout") or b"").strip() == b"true":
        lines.append(f"  {git_in_top} sparse-checkout disable")
    else:
        lines.append(f"  {git_in_top} update-index --no-skip-worktree <path>, then "
                     f"{git_in_top} checkout -- <path>")
    lines.append("--allow-absent-inputs runs anyway: the tests that read them fail, they do not skip.")
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    cores = os.cpu_count() or 1
    parser.add_argument("-j", "--jobs", type=int, default=None,
                        help="worker processes (default: every core the free memory carries)")
    parser.add_argument("-s", "--start", default="tools/harness")
    parser.add_argument("-t", "--top", default=".")
    parser.add_argument("-p", "--pattern", default="test_*.py")
    parser.add_argument("--durations", type=int, default=0, metavar="N",
                        help="print the N slowest jobs")
    parser.add_argument("--allow-absent-inputs", action="store_true",
                        help="run even when a sparse checkout lacks tracked inputs")
    parser.add_argument("--exclude-modules", metavar="FILE",
                        help="skip the test modules named in FILE (one dotted name per line); CI "
                             "passes the ones its export gate runs (tools/public_export/gate_covered.py)")
    parser.add_argument("--skipped-out", metavar="FILE",
                        help="write the id of every skipped test to FILE, one per line")
    args = parser.parse_args(argv)
    absent = _absent_tracked_inputs(args.top)
    if absent:
        print(_describe_absent_inputs(args.top, absent), file=sys.stderr)
        if not args.allow_absent_inputs:
            return 2
    capped_note = ""
    if args.jobs is None:
        args.jobs = _default_jobs(cores, available_memory())
        if args.jobs < cores:
            capped_note = f" (of {cores} cores: free memory carries {args.jobs})"
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")

    started = time.perf_counter()
    loader = unittest.TestLoader()
    suite = loader.discover(args.start, pattern=args.pattern, top_level_dir=args.top)
    excluded_note = ""
    if args.exclude_modules:
        excluded = set(Path(args.exclude_modules).read_text(encoding="ascii").split())
        before = suite.countTestCases()
        suite = _without_modules(suite, excluded)
        excluded_note = f"; left {before - suite.countTestCases()} tests in {len(excluded)} excluded modules"
    jobs, inline = _jobs(suite)
    # Longest first, by the last recorded durations: the run then ends close to its
    # slowest job instead of whenever that job's turn came up. A job with no record
    # (a new test) goes first; with no records at all the order is discovery order.
    durations_path = _durations_path(args.top)
    durations = _load_durations(durations_path)
    jobs.sort(key=lambda job: -durations.get(job[0], math.inf))
    outcomes = [_run(inline, "<import failures>")] if inline.countTestCases() else []
    context = _TrackedContext()
    with tempfile.TemporaryDirectory(prefix="harness-workers-", ignore_cleanup_errors=True) as journal:
        with ProcessPoolExecutor(max_workers=min(args.jobs, len(jobs) or 1), mp_context=context,
                                 initializer=_init_worker, initargs=(journal,)) as pool:
            job_outcomes, unfinished = _collect(pool, jobs)
        pool_broke = _pool_broke(pool) or bool(unfinished)
        dead_workers = _dead_workers(context.workers, journal, pool_broke)
    outcomes += job_outcomes
    elapsed = time.perf_counter() - started
    _save_durations(durations_path, durations, job_outcomes)

    failures = [item for outcome in outcomes for item in outcome.failures]
    errors = [item for outcome in outcomes for item in outcome.errors]
    unexpected = [item for outcome in outcomes for item in outcome.unexpected_successes]
    for label, items in (("ERROR", errors), ("FAIL", failures)):
        for test_id, text in items:
            print("=" * 70)
            print(f"{label}: {test_id}")
            print("-" * 70)
            print(text)
    for test_id in unexpected:
        print(f"UNEXPECTED SUCCESS: {test_id}")
    for death in dead_workers:
        print("=" * 70)
        print(death)
    if unfinished:
        print("=" * 70)
        print(f"The process pool broke: {len(unfinished)} of {len(jobs)} jobs did not finish, "
              "so their tests did not run.")
    elif pool_broke:
        print("=" * 70)
        print("The process pool broke after every job had finished.")
    if args.durations:
        print(f"\nSlowest {args.durations} jobs:")
        for outcome in sorted(outcomes, key=lambda o: -o.seconds)[:args.durations]:
            print(f"  {outcome.seconds:6.2f}s  {outcome.name}")
    ran = sum(outcome.run for outcome in outcomes)
    skipped = sum(outcome.skipped for outcome in outcomes)
    if args.skipped_out:
        Path(args.skipped_out).write_text(
            "".join(f"{test_id}\n" for outcome in outcomes for test_id in outcome.skipped_ids),
            encoding="utf-8")
    print("-" * 70)
    if absent:
        print(f"note: {len(absent)} tracked input(s) are absent from this checkout (listed before "
              "the run); a failure that reads one is the checkout's, not the branch's.")
    print(f"Ran {ran} tests in {elapsed:.3f}s as {len(jobs)} jobs on {args.jobs} workers{capped_note}"
          f"{excluded_note}")
    ok = not (failures or errors or unexpected or loader.errors or dead_workers or pool_broke)
    details = []
    if failures:
        details.append(f"failures={len(failures)}")
    if errors:
        details.append(f"errors={len(errors)}")
    if skipped:
        details.append(f"skipped={skipped}")
    if unexpected:
        details.append(f"unexpected successes={len(unexpected)}")
    if dead_workers:
        details.append(f"dead workers={len(dead_workers)}")
    if unfinished:
        details.append(f"unfinished jobs={len(unfinished)}")
    print(("OK" if ok else "FAILED") + (f" ({', '.join(details)})" if details else ""))
    return 0 if ok and ran else 1


if __name__ == "__main__":
    _detach_stdin()
    _contain_workers()
    raise SystemExit(main())
