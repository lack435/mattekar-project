"""Guards for ue/Tools/proc_telemetry.py -- the shared process/process-tree sampler.

The single most important behaviour here is the distinction between the two kinds
of counter, because getting it wrong silently reports zero:

- single-process counters (`kernel_cpu_seconds`, `read_bytes`, ...) are ABSOLUTE
  readings, so a run total is last-minus-first;
- `tree_*` counters are already ACCUMULATED by the job object over every process
  it has ever held, so a run total is the final reading. Taking a delta there
  subtracts the work the tree had already done by the first poll -- while an
  INTERVAL within a run is the delta, which is the opposite.

The first version of the summarizer treated both as deltas and reported 0.0 tree
CPU for a grandchild that had burned four seconds.
"""

import contextlib
import ctypes
import os
import importlib.util
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock


REPO = pathlib.Path(__file__).resolve().parents[2]
TOOLS = REPO / "ue" / "Tools"


def load_module():
    sys.path.insert(0, str(TOOLS))
    try:
        spec = importlib.util.spec_from_file_location(
            "proc_telemetry_test", TOOLS / "proc_telemetry.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)


pt = load_module()
WINDOWS = os.name == "nt"


@contextlib.contextmanager
def child_scratch():
    """A temporary folder for a monitored child's script. A run that stops monitoring before its
    tree exits (the fail-closed tests) returns while the child may still hold its script open, so
    removal retries for a few seconds instead of failing the test with WinError 32 (#7978). A
    folder still held after that fails the test, unless the test body already raised."""
    folder = tempfile.mkdtemp(prefix="proc-telemetry-")
    try:
        yield folder
    except BaseException:
        _remove_scratch(folder, raise_on_failure=False)
        raise
    _remove_scratch(folder, raise_on_failure=True)


def _remove_scratch(folder, *, raise_on_failure):
    deadline = time.monotonic() + 15
    while True:
        try:
            shutil.rmtree(folder)
            return
        except FileNotFoundError:
            return
        except OSError:
            if time.monotonic() >= deadline:
                if raise_on_failure:
                    raise
                shutil.rmtree(folder, ignore_errors=True)
                return
            time.sleep(0.1)


class SummarizeSamplesTests(unittest.TestCase):
    def test_single_process_counters_are_summarized_as_deltas(self):
        samples = [
            {"elapsed_seconds": 0.0, "kernel_cpu_seconds": 1.0, "user_cpu_seconds": 2.0,
             "read_bytes": 100},
            {"elapsed_seconds": 4.0, "kernel_cpu_seconds": 2.0, "user_cpu_seconds": 5.0,
             "read_bytes": 900},
        ]
        summary = pt.summarize_samples(samples, 4.0)
        self.assertEqual(summary["cpu_seconds"], 4.0)      # (2-1) + (5-2)
        self.assertEqual(summary["average_cpu_cores"], 1.0)
        self.assertEqual(summary["read_bytes"], 800)

    def test_tree_counters_are_summarized_as_totals_not_deltas(self):
        """The regression: the job already accumulates, so a delta reports the
        work done after the first poll and silently loses everything before it."""
        samples = [
            {"elapsed_seconds": 0.0, "tree_cpu_seconds": 0.5, "tree_read_bytes": 10},
            {"elapsed_seconds": 4.0, "tree_cpu_seconds": 4.0, "tree_read_bytes": 900},
        ]
        summary = pt.summarize_samples(samples, 4.0)
        self.assertEqual(summary["tree_cpu_seconds"], 4.0)   # not 3.5
        self.assertEqual(summary["tree_read_bytes"], 900)    # not 890
        self.assertEqual(summary["tree_average_cpu_cores"], 1.0)

    def test_tree_totals_use_the_maximum_not_the_last_sample(self):
        """A final sample taken after exit can see fewer live processes; totals never
        decrease, so max() is the honest reading."""
        samples = [
            {"elapsed_seconds": 0.0, "tree_cpu_seconds": 1.0},
            {"elapsed_seconds": 2.0, "tree_cpu_seconds": 9.0},
            {"elapsed_seconds": 3.0, "tree_cpu_seconds": 9.0},
        ]
        self.assertEqual(pt.summarize_samples(samples, 3.0)["tree_cpu_seconds"], 9.0)

    def test_peaks_are_reported_for_memory_and_process_count(self):
        samples = [
            {"elapsed_seconds": 0.0, "working_set": 10, "private": 11,
             "tree_process_count": 1},
            {"elapsed_seconds": 1.0, "working_set": 99, "private": 120,
             "tree_process_count": 4},
            {"elapsed_seconds": 2.0, "working_set": 20, "private": 21,
             "tree_process_count": 2},
        ]
        summary = pt.summarize_samples(samples, 2.0)
        self.assertEqual(summary["peak_tree_working_set_bytes"], 99)
        self.assertEqual(summary["peak_tree_private_bytes"], 120)
        self.assertEqual(summary["peak_tree_process_count"], 4)

    def test_no_samples_summarizes_to_nothing(self):
        self.assertEqual(pt.summarize_samples([], 1.0), {})


class SummarizeIntervalTests(unittest.TestCase):
    SAMPLES = [{"elapsed_seconds": float(i), "kernel_cpu_seconds": float(i),
                "user_cpu_seconds": 0.0} for i in range(6)]

    def test_a_window_shorter_than_the_sample_interval_is_low_confidence(self):
        # Snaps to samples 0 and 1, so it is measurable -- but the requested window is
        # under one sampling interval, so the attribution is only indicative.
        summary = pt.summarize_interval(self.SAMPLES, 100.0, [100.4, 100.6],
                                        sample_interval=1.0)
        self.assertEqual(summary["sampling_confidence"], "low")

    def test_a_window_that_snapped_to_one_sample_is_insufficient(self):
        summary = pt.summarize_interval(self.SAMPLES, 100.0, [100.1, 100.2],
                                        sample_interval=1.0)
        self.assertEqual(summary["sampling_confidence"], "insufficient")

    def test_a_well_covered_window_is_nominal_and_reports_cpu(self):
        summary = pt.summarize_interval(self.SAMPLES, 100.0, [101.0, 104.0],
                                        sample_interval=1.0)
        self.assertEqual(summary["sampling_confidence"], "nominal")
        self.assertEqual(summary["cpu_seconds"], 3.0)

    def test_a_malformed_interval_returns_nothing_rather_than_guessing(self):
        self.assertIsNone(pt.summarize_interval(self.SAMPLES, 100.0, None))
        self.assertIsNone(pt.summarize_interval(self.SAMPLES, 100.0, [100.0]))
        self.assertIsNone(pt.summarize_interval([], 100.0, [100.0, 101.0]))


@unittest.skipUnless(WINDOWS, "CreateProcessW environment blocks are Windows-only")
class EnvironmentBlockTests(unittest.TestCase):
    def block_names(self, env):
        buffer = pt._environment_block(env)
        text = ctypes.wstring_at(ctypes.addressof(buffer),
                                 len(buffer))  # includes the NULs
        return [entry.split("=", 1)[0] for entry in text.split("\0") if entry]

    def test_entries_are_sorted_case_insensitively(self):
        """Windows requires it, and an unsorted block is accepted by some consumers
        and quietly mishandled by others."""
        names = self.block_names({"zeta": "1", "Alpha": "2", "mid": "3", "BETA": "4"})
        self.assertEqual(names, sorted(names, key=str.upper))
        self.assertEqual(names[0], "Alpha")

    def test_an_embedded_nul_is_rejected_rather_than_truncating_the_block(self):
        """A NUL would silently end the block and drop every later variable."""
        with self.assertRaises(ValueError):
            pt._environment_block({"OK": "fine", "BAD": "a\0b"})
        with self.assertRaises(ValueError):
            pt._environment_block({"BA\0D": "x"})

    def test_a_name_containing_equals_is_rejected(self):
        with self.assertRaises(ValueError):
            pt._environment_block({"A=B": "x"})

    def test_none_means_inherit(self):
        self.assertIsNone(pt._environment_block(None))

    def test_an_empty_environment_is_still_a_valid_block(self):
        self.assertEqual(self.block_names({}), [])


class TreeIdleUpdateTests(unittest.TestCase):
    """The idle-completion decision (_tree_idle_update) is pure, so its safety cases
    are tested here without a job object -- including the query-gap case that must
    not let an UNOBSERVED interval count as idle."""

    def s(self, cpu=0.0, read=0, write=0, other=0, procs=0, observed=True):
        return {"tree_accounting_observed": observed, "tree_cpu_seconds": cpu,
                "tree_read_bytes": read, "tree_write_bytes": write,
                "tree_other_bytes": other, "tree_processes_seen": procs}

    def test_first_sample_initializes_and_is_not_idle(self):
        sig, mono, idle = pt._tree_idle_update(self.s(cpu=5.0), None, 100.0, 200.0)
        self.assertFalse(idle)
        self.assertEqual(mono, 200.0)
        self.assertIsNotNone(sig)

    def test_activity_resets_the_timer(self):
        sig0 = pt._tree_activity_signature(self.s(cpu=5.0))
        _sig, mono, idle = pt._tree_idle_update(self.s(cpu=6.0), sig0, 100.0, 250.0)
        self.assertFalse(idle)
        self.assertEqual(mono, 250.0)          # reset to now

    def test_the_production_cpu_threshold_separates_work_from_noise(self):
        # The busy-descendant integration test lowers the epsilon to survive a loaded
        # machine; this pins the decision at the shipped value.
        epsilon = pt._TREE_IDLE_CPU_EPSILON
        sig0 = pt._tree_activity_signature(self.s(cpu=5.0))
        _s, mono, idle = pt._tree_idle_update(self.s(cpu=5.0 + epsilon * 1.1), sig0, 100.0, 250.0)
        self.assertFalse(idle)                 # more than the epsilon of CPU is work
        self.assertEqual(mono, 250.0)
        _s, mono, idle = pt._tree_idle_update(self.s(cpu=5.0 + epsilon * 0.9), sig0, 100.0, 250.0)
        self.assertTrue(idle)                  # less is scheduler noise: still idle
        self.assertEqual(mono, 100.0)

    def test_io_or_new_process_counts_as_activity(self):
        sig0 = pt._tree_activity_signature(self.s(cpu=5.0))
        _s, _m, idle_io = pt._tree_idle_update(
            self.s(cpu=5.0, other=8 * 1024 * 1024), sig0, 100.0, 250.0)
        self.assertFalse(idle_io)              # other_bytes jump is activity
        _s, _m, idle_proc = pt._tree_idle_update(
            self.s(cpu=5.0, procs=1), sig0, 100.0, 250.0)
        self.assertFalse(idle_proc)            # a new process is activity

    def test_observed_idle_keeps_the_timer_running(self):
        sig0 = pt._tree_activity_signature(self.s(cpu=5.0))
        _sig, mono, idle = pt._tree_idle_update(self.s(cpu=5.0), sig0, 100.0, 260.0)
        self.assertTrue(idle)
        self.assertEqual(mono, 100.0)          # unchanged: grace accrues from 100

    def test_invalid_or_absent_sample_rearms_and_denies_idle(self):
        sig0 = pt._tree_activity_signature(self.s(cpu=5.0))
        for fresh in (self.s(observed=False), None, {}):
            sig, mono, idle = pt._tree_idle_update(fresh, sig0, 100.0, 165.0)
            self.assertFalse(idle)
            self.assertEqual(mono, 165.0)      # RE-ARMED: the gap is not idleness
            self.assertEqual(sig, sig0)

    def test_query_gap_forces_a_fresh_contiguous_grace_window(self):
        """valid idle -> unobserved gap > grace -> valid idle must NOT be treatable as
        a completed grace window: the timer is anchored at the gap, not before it."""
        sig = pt._tree_activity_signature(self.s(cpu=5.0))
        sig, mono, idle = pt._tree_idle_update(self.s(cpu=5.0), sig, 0.0, 0.0)
        self.assertTrue(idle)
        sig, mono, idle = pt._tree_idle_update(self.s(observed=False), sig, mono, 65.0)
        self.assertEqual(mono, 65.0)           # re-armed at the gap
        sig, mono, idle = pt._tree_idle_update(self.s(cpu=5.0), sig, mono, 66.0)
        self.assertTrue(idle)
        self.assertEqual(mono, 65.0)           # anchored at 65, so only 1s contiguous
        self.assertLess(66.0 - mono, 60.0)     # a 60s grace would NOT yet complete


@unittest.skipUnless(WINDOWS, "job objects are Windows-only")
class JobTreeTests(unittest.TestCase):
    """The accounting these replace was reconstructed in Python from polls: carry
    forward for exited processes, (pid, creation_time) identity, monotonic totals.
    The kernel maintains all three for a job, so what is worth testing now is that
    the job genuinely captures the tree -- including the grandchild that defeated
    the post-Popen assignment this design replaced."""

    def hog(self, seconds, megabytes=0):
        # Bounded by the child's own CPU time, not the wall clock, so it burns the CPU
        # the assertions count on even on a loaded machine, and no more. Each pass
        # writes one byte per page of the buffer: under memory pressure Windows trims
        # pages a process has stopped touching, and a sample of the working set then
        # saw ~20 MB instead of the buffer (#5239).
        return "\n".join((
            "import time",
            f"x = bytearray({megabytes} * 1024 * 1024)",
            "pages = b'\\x01' * len(range(0, len(x), 4096))",
            "t = time.process_time()",
            f"while time.process_time() - t < {seconds}:",
            "    x[::4096] = pages",
            "    sum(range(50000))",
        ))

    def run_tree(self, script, poll_seconds=0.25, **kwargs):
        with child_scratch() as tmp:
            path = os.path.join(tmp, "child.py")
            with open(path, "w", encoding="ascii") as fh:
                fh.write(script)
            return pt.run_monitored(["cmd", "/c", sys.executable, path],
                                    tree=True, poll_seconds=poll_seconds, **kwargs)

    def test_a_grandchild_is_in_the_job_and_its_work_is_counted(self):
        """The exact case that defeated assigning a job after Popen: the wrapper is
        idle and every bit of the work happens one level down."""
        result = self.run_tree(self.hog(0.75, megabytes=200))
        self.assertEqual(result["return_code"], 0)
        self.assertGreaterEqual(result["tree_processes_seen"], 2)
        self.assertGreater(result["tree_cpu_seconds"], 0.5)
        self.assertGreater(result["observed_peak_working_set_bytes"], 150 * 1024 * 1024)

    def test_cpu_survives_the_members_exiting(self):
        """Job accounting includes terminated processes, which is the property the
        poll-based version could not provide: a child observed once, doing more work
        and exiting before the next poll, lost its final counters entirely."""
        result = self.run_tree(self.hog(0.5))
        final = result["samples"][-1]
        # The last sample is taken after everything exited: no live members, but the
        # cumulative CPU is still there.
        self.assertEqual(final["tree_process_count"], 0)
        self.assertGreater(final["tree_cpu_seconds"], 0.3)
        self.assertGreaterEqual(result["tree_cpu_seconds"], final["tree_cpu_seconds"])

    def test_peak_commit_is_maintained_without_setting_a_limit(self):
        """Measured, not assumed: PeakJobMemoryUsed is populated on a job with no
        limits configured."""
        result = self.run_tree(self.hog(0.25, megabytes=200))
        self.assertGreater(result["tree_peak_commit_bytes"], 150 * 1024 * 1024)

    def test_tree_samples_populate_the_generic_memory_keys(self):
        """The regression: run_monitored's peak tracking and AggregateTelemetry both
        read working_set/peak_working_set/private/peak_pagefile. A tree sample that
        carried only tree_* keys made BOTH report zero memory while the samples held
        the right numbers -- a measurement tool confidently reporting none.

        The tree's own peaks use distinct names so worker-sizing reports do not
        confuse commit charge with private bytes."""
        result = self.run_tree(self.hog(0.6, megabytes=200))
        self.assertGreater(result["observed_peak_working_set_bytes"],
                           150 * 1024 * 1024)
        self.assertGreater(result["peak_commit_bytes"], 150 * 1024 * 1024)
        # The legacy keys are PRESENT and explicitly None for a tree: nothing here
        # measures a tree's simultaneous private-byte peak. A commit figure wearing
        # that name would mislead worker sizing. Present-and-None beats absent, because a
        # caller doing .get(key, 0) would otherwise turn unavailable into zero.
        self.assertIn("peak_private_bytes", result)
        self.assertIsNone(result["peak_private_bytes"])
        self.assertIsNone(result["peak_working_set_bytes"])
        seen = []
        self.run_tree(self.hog(0.5, megabytes=100),
                      sample_callback=lambda s: seen.append(s) if s else None)
        self.assertTrue(any(s.get("private", 0) > 0 for s in seen),
                        "AggregateTelemetry reads 'private' from the callback sample")

    def test_monitoring_continues_until_the_whole_tree_is_done(self):
        """A launcher can exit while its work continues -- UAT's exact shape. Treating
        the root's exit as completion stops monitoring mid-phase."""
        with child_scratch() as tmp:
            worker = os.path.join(tmp, "worker.py")
            with open(worker, "w", encoding="ascii") as fh:
                fh.write(self.hog(1.0))
            launcher = os.path.join(tmp, "launcher.py")
            with open(launcher, "w", encoding="ascii") as fh:
                fh.write("\n".join((
                    "import subprocess, sys",
                    # Start the real work and exit immediately, leaving it running.
                    f"subprocess.Popen([sys.executable, {worker!r}])",
                )))
            result = pt.run_monitored(["cmd", "/c", sys.executable, launcher],
                                      tree=True, poll_seconds=0.25)
            # The launcher returns in a fraction of a second; the work runs for one.
            self.assertGreater(result["elapsed_seconds"], 0.75)
            self.assertEqual(result["samples"][-1]["tree_process_count"], 0)
            self.assertGreater(result["tree_cpu_seconds"], 0.5)

    def test_a_between_poll_spike_reaches_the_generic_peak(self):
        """peak_commit_bytes must come from the kernel's continuously maintained job
        high-water, not from what the polls happened to catch. Polls
        are deliberately slow here so the 300 MiB spike falls entirely between two of
        them: a sampled-value derivation would report roughly nothing."""
        with child_scratch() as tmp:
            path = os.path.join(tmp, "spike.py")
            with open(path, "w", encoding="ascii") as fh:
                fh.write("\n".join((
                    "import time, gc",
                    "x = bytearray(300 * 1024 * 1024)",
                    "time.sleep(0.3)",
                    "del x",
                    "gc.collect()",
                    "time.sleep(0.9)",
                )))
            result = pt.run_monitored(["cmd", "/c", sys.executable, path],
                                      tree=True, poll_seconds=1.2)
            self.assertGreater(result["peak_commit_bytes"], 250 * 1024 * 1024)

    def test_monitoring_does_not_busy_spin_after_the_root_exits(self):
        """Waiting on the root handle is only a sleep while the root RUNS; once it
        exits the handle stays signaled and the wait returns instantly. Without a
        sleep on that path the loop burns a core and floods the sample series during
        exactly the window this design exists to cover."""
        with child_scratch() as tmp:
            worker = os.path.join(tmp, "worker.py")
            with open(worker, "w", encoding="ascii") as fh:
                fh.write(self.hog(1.0))
            launcher = os.path.join(tmp, "launcher.py")
            with open(launcher, "w", encoding="ascii") as fh:
                fh.write("\n".join((
                    "import subprocess, sys",
                    f"subprocess.Popen([sys.executable, {worker!r}])",
                )))
            result = pt.run_monitored(["cmd", "/c", sys.executable, launcher],
                                      tree=True, poll_seconds=0.5)
            # A spin samples thousands of times a second; a sleeping loop takes about one
            # sample per poll. The worker burns 1 s of its own CPU, so on a loaded machine
            # its wall time (and the honest sample count) stretches: bound the samples by
            # the run's own elapsed time, not by a fixed count (#7978).
            self.assertGreater(result["elapsed_seconds"], 0.75)
            self.assertLessEqual(len(result["samples"]), 2 * result["elapsed_seconds"] / 0.5 + 5)

    def test_an_exit_code_of_259_is_not_mistaken_for_still_running(self):
        """259 is STILL_ACTIVE, and it is also a value a process can legitimately
        exit WITH. Using it as the running sentinel makes completion never arrive --
        Microsoft warns about exactly this loop. Exit is decided by waiting on the
        handle; the code is only read afterwards."""
        result = self.run_tree("import sys; sys.exit(259)")
        self.assertEqual(result["return_code"], 259)

    def test_a_nonpositive_poll_interval_is_rejected(self):
        """Otherwise every wait returns instantly and the loop is a tight spin."""
        with self.assertRaises(ValueError):
            pt.run_monitored(["cmd", "/c", "echo hi"], tree=True, poll_seconds=0)

    def test_unobserved_completion_fails_closed(self):
        """If the job stops answering, descendants may still have been running when
        monitoring gave up. A flag was not enough -- nothing obliged a caller to read
        it while the result carried the root's exit code and looked like success."""
        real_query = pt.JobTree._query

        def refuse_accounting(self, info_class, structure):
            if info_class == pt._JOB_BASIC_AND_IO_ACCOUNTING:
                return None
            return real_query(self, info_class, structure)

        with mock.patch.object(pt.JobTree, "_query", refuse_accounting):
            # Fast polls: the run only waits out the query-failure bound.
            result = self.run_tree("import sys; sys.exit(0)", poll_seconds=0.05)
        self.assertIs(result["tree_completion_observed"], False)
        self.assertEqual(result["process_return_code"], 0)
        self.assertNotEqual(result["return_code"], 0)

    def test_a_failing_wait_cannot_be_promoted_back_to_observed(self):
        """The bound must be STICKY. An earlier version set a synthetic return code
        at the bound, which tree_finished then read as "the root exited" -- so a
        later successful ActiveProcesses==0 could overwrite completion_observed back
        to True, and a non-zero count looped forever instead."""
        real_wait = pt.JobTree.__dict__["poll"]

        def always_fail_wait(self):
            # Drive the wait-failure path directly, past its bound.
            for _ in range(pt._MAX_QUERY_FAILURES):
                self.note_wait_failure()
            return self.returncode

        with mock.patch.object(pt.JobTree, "poll", always_fail_wait):
            result = self.run_tree("import sys; sys.exit(0)")
        self.assertIs(result["tree_completion_observed"], False)
        self.assertNotEqual(result["return_code"], 0)
        del real_wait

    def test_failed_accounting_on_the_final_sample_fails_closed(self):
        """The last sample carries the authoritative cumulative totals. If its
        accounting query failed, every reported total is short -- so the run is not a
        valid measurement even though the process itself may have succeeded."""
        real_query = pt.JobTree._query
        calls = {"n": 0}

        def fail_late_accounting(self, info_class, structure):
            if info_class == pt._JOB_BASIC_AND_IO_ACCOUNTING:
                calls["n"] += 1
                if calls["n"] > 1:      # let the first sample through
                    return None
            return real_query(self, info_class, structure)

        with mock.patch.object(pt.JobTree, "_query", fail_late_accounting):
            result = self.run_tree("import sys; sys.exit(0)", poll_seconds=0.05)
        self.assertIs(result["tree_accounting_observed"], False)
        self.assertNotEqual(result["return_code"], 0)

    def test_a_dropped_memory_sample_is_distinguishable_from_none_dropped(self):
        """tree_memory_observed means "at least one walk worked", which is NOT the
        same as "every interval was measured". Conflating them made a run that lost
        a sample look identical to one that had not, while its observed peak was
        silently a lower bound."""
        real_members = pt.JobTree.member_pids
        calls = {"n": 0}

        def drop_one_walk(self):
            calls["n"] += 1
            if calls["n"] == 2:
                return None          # enumeration failed for this sample only
            return real_members(self)

        with mock.patch.object(pt.JobTree, "member_pids", drop_one_walk):
            result = self.run_tree(self.hog(0.6))
        self.assertTrue(result["tree_memory_observed"])
        self.assertFalse(result["tree_memory_complete"])
        self.assertGreaterEqual(result["tree_memory_samples_dropped"], 1)
        # A dropped memory sample does NOT invalidate the run: the cumulative totals
        # come from the job, not the walk.
        self.assertEqual(result["return_code"], 0)

    def test_a_failed_final_commit_query_fails_closed(self):
        """peak_commit_bytes is a headline figure; a failure on the final sample
        would otherwise fall back to an earlier, lower reading and still report
        success. The previous guard covered only the basic accounting query."""
        real_query = pt.JobTree._query
        calls = {"n": 0}

        def fail_late_commit(self, info_class, structure):
            if info_class == pt._JOB_EXTENDED_LIMIT_INFORMATION:
                calls["n"] += 1
                if calls["n"] > 1:
                    return None
            return real_query(self, info_class, structure)

        with mock.patch.object(pt.JobTree, "_query", fail_late_commit):
            result = self.run_tree("import sys; sys.exit(0)")
        self.assertIs(result["tree_commit_observed"], False)
        self.assertNotEqual(result["return_code"], 0)

    def test_timed_wait_failures_reach_the_bound_on_their_own(self):
        """The counters must be SEPARATE. A normal zero-timeout WAIT_TIMEOUT was
        resetting the shared counter, so repeated timed failures could never
        accumulate to the bound -- which is what the previous commit claimed they
        did."""
        job = object.__new__(pt.JobTree)
        job.completion_observed = None
        job.returncode = None
        job._wait_failures = 0
        job._timed_wait_failures = 0
        job._wait_failed = False
        for _ in range(pt._MAX_QUERY_FAILURES):
            job.note_wait_failure(timed=True)
            job._wait_failures = 0      # as a successful zero-timeout poll would do
        self.assertTrue(job._wait_failed)
        self.assertIs(job.completion_observed, False)

    def test_output_can_be_captured_while_the_tree_is_measured(self):
        """The orchestrator tees child output and keeps the tail for failure
        diagnostics, so a launcher that cannot capture is not usable there. The pipe
        is inherited through PROC_THREAD_ATTRIBUTE_HANDLE_LIST, so the child gets the
        pipe and nothing else."""
        with child_scratch() as tmp:
            path = os.path.join(tmp, "chatty.py")
            with open(path, "w", encoding="ascii") as fh:
                fh.write("\n".join((
                    "import sys",
                    "for i in range(5):",
                    "    print('line', i, flush=True)",
                    "sys.exit(3)",
                )))
            job = pt.JobTree(["cmd", "/c", sys.executable, path], capture_output=True)
            try:
                lines = [line.rstrip() for line in job.stdout]
                job.wait()
                self.assertEqual(lines, [f"line {i}" for i in range(5)])
                self.assertEqual(job.poll(), 3)
                self.assertGreaterEqual(job.sample()["tree_processes_seen"], 2)
            finally:
                job.close()


    def test_capture_without_a_callback_still_drains_and_does_not_deadlock(self):
        """The review's finding 2: capture_output redirects the child's stdout to a
        finite pipe, so SOMETHING must drain it even with no on_output, or a chatty
        child blocks on a full pipe forever. run_monitored must drain-and-discard."""
        # ~2 MiB of output, far past any pipe buffer -- a child that outran an
        # undrained pipe would wedge here and the test would time out.
        chatty = ("import sys\n"
                  "sys.stdout.write('x' * 64 * 1024 + '\\n')\n" * 32 +
                  "sys.exit(0)\n")
        result = self.run_tree(chatty, capture_output=True)  # no on_output
        self.assertEqual(result["return_code"], 0)

    def test_a_callback_that_raises_still_drains_without_deadlock(self):
        """The review's follow-up finding 2: if on_output raises, the reader must
        fall back to draining or a chatty child wedges against a full pipe."""
        def boom(_job):
            raise RuntimeError("tee failed")

        chatty = ("import sys\n"
                  "sys.stdout.write('y' * 64 * 1024 + '\\n')\n" * 32 +
                  "sys.exit(0)\n")
        result = self.run_tree(chatty, capture_output=True, on_output=boom)
        self.assertEqual(result["return_code"], 0)

    def test_a_failed_launch_raises_telemetry_unavailable(self):
        """A launcher failure before any child exists must be distinguishable, so a
        caller can safely fall back to a plain runner without a double launch."""
        with self.assertRaises(pt.TelemetryUnavailable):
            pt.run_monitored([r"C:\nonexistent\definitely-not-here.exe"],
                             tree=True, poll_seconds=0.25)

    def test_an_interrupt_terminates_the_tree(self):
        """A sampling failure before the tree finished must kill it, not orphan a
        long-running cook."""
        calls = []

        def explode(sample):
            calls.append(sample)
            raise RuntimeError("sampling blew up")

        start = time.monotonic()
        with self.assertRaises(RuntimeError):
            self.run_tree("import time; time.sleep(30)", sample_callback=explode)
        # The child would sleep 30s; terminate must bring us back long before that.
        self.assertLess(time.monotonic() - start, 15)

    def test_a_child_that_reads_stdin_gets_eof_not_a_hang(self):
        """The child's stdin is the NUL device, a valid inherited handle -- reading
        it returns EOF at once rather than blocking on an invalid handle or a
        console the child never got."""
        result = self.run_tree(
            "import sys; data = sys.stdin.read(); sys.exit(0 if data == '' else 5)",
            capture_output=True)
        self.assertEqual(result["return_code"], 0)

    def test_close_releases_the_capture_read_end(self):
        """close() must drop job.stdout, or every measured child leaks a descriptor."""
        with child_scratch() as tmp:
            path = os.path.join(tmp, "q.py")
            with open(path, "w", encoding="ascii") as fh:
                fh.write("print('hi')\n")
            job = pt.JobTree(["cmd", "/c", sys.executable, path], capture_output=True)
            job.stdout.read()
            job.close()
            self.assertIsNone(job.stdout)

    def test_an_idle_orphan_pool_does_not_hold_the_run_open(self):
        """The label-editor bug in miniature: the root exits but leaves a DETACHED
        IDLE child behind. run_monitored must complete after the idle grace and reap
        it, not wait out the orphan's full lifetime."""
        script = "\n".join((
            "import subprocess, sys",
            # a detached idle child that would outlive the root by ~20s
            "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(20)'])",
            # root exits immediately
        ))
        start = time.monotonic()
        result = self.run_tree(script, tree_idle_grace_seconds=1)
        elapsed = time.monotonic() - start
        self.assertTrue(result["observed_tree_idle_terminated"])
        self.assertLess(elapsed, 15)  # ~1s grace + startup, NOT the 20s orphan sleep

    def test_idle_completion_reaps_promptly_under_capture_output(self):
        """The production path (capture_output=True): an orphan inherits the capture
        pipe's write end, so its lingering would keep the reader from ever seeing EOF.
        Idle completion terminates the job BEFORE joining the reader, so EOF arrives
        at once instead of waiting out the 30s reader-join timeout."""
        script = "\n".join((
            "import subprocess, sys",
            "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])",
        ))
        start = time.monotonic()
        result = self.run_tree(script, tree_idle_grace_seconds=1, capture_output=True)
        elapsed = time.monotonic() - start
        self.assertTrue(result["observed_tree_idle_terminated"])
        # ~1s grace + startup; NOT the 30s orphan sleep and NOT a 30s reader-join wait.
        self.assertLess(elapsed, 15)

    def test_a_busy_descendant_is_never_cut_off_by_the_grace(self):
        """The cook shape: the root exits early while a descendant keeps WORKING. The
        idle grace must not fire while the tree is burning CPU -- only real idleness
        completes the run."""
        # The root exits only once the descendant reports it is running its loop. On a
        # loaded machine (#5418) a just-spawned process can sit blocked in startup for
        # seconds with no CPU at all -- genuinely idle, so a root that exited at once
        # let the grace fire before any work began.
        busy_child = "\n".join((
            "import sys, time",
            "sys.stdout.write('busy\\n')",
            "sys.stdout.flush()",
            "t = time.time()",
            "while time.time() - t < 3.5:",
            "    sum(range(20000))",
        ))
        script = "\n".join((
            "import subprocess, sys",
            f"child = subprocess.Popen([sys.executable, '-c', {busy_child!r}],",
            "                         stdout=subprocess.PIPE)",
            "child.stdout.readline()",
            # root exits now; the detached child stays busy ~3.5s
        ))
        # The busy child must clear the CPU activity epsilon inside every 2s grace window.
        # On a machine loaded by the parallel harness it may get well under a core, so the
        # production 0.5s is lowered to what a starved but working child still accrues.
        start = time.monotonic()
        with mock.patch.object(pt, "_TREE_IDLE_CPU_EPSILON", 0.01):
            result = self.run_tree(script, tree_idle_grace_seconds=2)
        elapsed = time.monotonic() - start
        self.assertFalse(result["observed_tree_idle_terminated"])  # not an idle cut-off
        self.assertGreaterEqual(elapsed, 3)  # waited for the busy work past the 2s grace

    def test_a_nonzero_exit_code_is_reported(self):
        result = self.run_tree("import sys; sys.exit(7)")
        self.assertEqual(result["return_code"], 7)

    def test_the_environment_reaches_the_child(self):
        script = "\n".join((
            "import os, sys",
            "sys.exit(0 if os.environ.get('AC_JOBTREE_PROBE') == 'yes' else 9)",
        ))
        env = dict(os.environ)
        env["AC_JOBTREE_PROBE"] = "yes"
        self.assertEqual(self.run_tree(script, env=env)["return_code"], 0)


@unittest.skipUnless(WINDOWS, "the sampler is Windows-only by design")
class LiveProcessTests(unittest.TestCase):
    def test_a_wrapper_reports_the_work_its_grandchild_does(self):
        """End to end, and the whole reason tree accounting exists: the cook runs as
        `cmd /c RunUAT.bat` -> AutomationTool -> UnrealEditor-Cmd, so sampling only the
        direct child measures a batch wrapper that does nothing."""
        child = (
            "import sys, time\n"
            "t = time.process_time()\n"
            "while time.process_time() - t < 1.5:\n"
            "    sum(range(50000))\n"
            "with open(sys.argv[1], 'a', encoding='ascii') as handle:\n"
            "    handle.write('%.3f\\n' % time.process_time())\n"
        )
        # Launch through a real batch file, like the cook does. Passing the interpreter
        # straight to `cmd /c` fails on any box whose Python path has a space (the CI
        # runner's does): cmd strips the outer pair of quotes from a quoted command
        # line, so "C:\Program Files\...\python.exe" -c "..." becomes C:\Program. The
        # child lives in its own .py so no source text passes through cmd quoting.
        with child_scratch() as temp:
            script = os.path.join(temp, "child.py")
            with open(script, "w", encoding="ascii") as handle:
                handle.write(child)
            measured = os.path.join(temp, "child_seconds.txt")
            wrapper = os.path.join(temp, "wrapper.cmd")
            with open(wrapper, "w", encoding="ascii", newline="") as handle:
                handle.write('@"%s" "%s" "%s"\r\n' % (sys.executable, script, measured))
            # Control: the same wrapper sampled the old way (root process only) shows
            # what an idle cmd.exe costs; tree mode must see the grandchild's work on
            # top of it. A tree-mode result carries no direct cpu_seconds of its own.
            control = pt.run_monitored(["cmd", "/c", wrapper], poll_seconds=0.25)
            result = pt.run_monitored(["cmd", "/c", wrapper],
                                      tree=True, poll_seconds=0.25)
            with open(measured, encoding="ascii") as handle:
                control_child, tree_child = (float(line) for line in handle)
        self.assertEqual(control["return_code"], 0)
        self.assertEqual(result["return_code"], 0)
        self.assertGreaterEqual(result.get("peak_tree_process_count", 0), 2)
        # The wrapper itself is idle; the tree is not. Each side is judged by the CPU time
        # its own grandchild measured (in the monitor's milliseconds), so a slow runner
        # (cmd.exe alone has cost 0.55 s there) moves no fixed limit.
        self.assertGreaterEqual(result.get("tree_cpu_seconds", 0.0), tree_child)
        self.assertIn("cpu_seconds", control)
        self.assertLess(control["cpu_seconds"], control_child)

    def test_system_memory_sample_is_plausible(self):
        sample = pt.sample_system()
        self.assertIsNotNone(sample)
        self.assertGreater(sample["system_total_physical_bytes"], 0)
        self.assertLessEqual(sample["system_available_physical_bytes"],
                             sample["system_total_physical_bytes"])


class MissingSampleTests(unittest.TestCase):
    """A scheduled poll that returns NO reading is a telemetry GAP, not a no-op: it must be counted
    (result['missing_samples']) AND signalled to the callback as None, so a memory-gated consumer
    cannot mistake an incompletely-observed run for a complete one."""

    def test_a_missing_direct_sample_is_counted_and_signalled(self):
        seen = []
        # Force every direct-process sample to be absent; the child still runs + exits normally.
        with mock.patch.object(pt, "sample_process_memory", return_value=None):
            result = pt.run_monitored([sys.executable, "-c", "pass"],
                                      poll_seconds=0.02, sample_callback=seen.append)
        self.assertEqual(result["return_code"], 0)
        self.assertGreaterEqual(result["missing_samples"], 1)   # the gap was counted
        # Signalled as a memory-less sentinel (NOT None, which would mean "worker gone"), so an
        # aggregate can mark the interval unmeasured without dropping the worker.
        gaps = [s for s in seen if isinstance(s, dict) and "working_set" not in s]
        self.assertTrue(gaps, "a gap must be signalled as a memory-less dict")
        self.assertNotIn(None, [s for s in seen if s is not None] or [object()])
        self.assertIsNone(result["peak_private_bytes"])   # nothing was ever measured

    def test_a_gap_marks_the_aggregate_unmeasured_without_dropping_the_worker(self):
        """The gap sentinel must increment AggregateTelemetry.unmeasured_samples and leave the
        worker's last good sample in the simultaneous sum -- not pop it (which None does) and
        undercount the peak."""
        agg = pt.AggregateTelemetry()
        good = {"working_set": 100, "peak_working_set": 100, "private": 120, "peak_pagefile": 120}
        agg.update(0, good)
        agg.update(1, {"working_set": 50, "peak_working_set": 50, "private": 60, "peak_pagefile": 60})
        peak_before = agg.summary()["peak_private_bytes"]
        agg.update(0, {"unmeasured": True})     # worker 0 gaps
        s = agg.summary()
        self.assertEqual(s["unmeasured_sample_count"], 1)
        # Worker 0's last good reading is still summed -- the peak did not drop.
        self.assertEqual(s["peak_private_bytes"], peak_before)


if __name__ == "__main__":
    unittest.main()
