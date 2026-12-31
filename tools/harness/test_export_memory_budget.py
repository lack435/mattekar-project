"""How the cookless export schedules by free memory (#8044)."""

import contextlib
import io
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

from tools import commit_charge
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import export_memory_v1 as export_memory
from tools.rendition import process_speed

GIB = 1 << 30


class ExportMemoryBudgetTests(unittest.TestCase):
    def run_steps(self, peaks_mib, available, *, max_workers=4, run=None, failures=None, together=1):
        """Run fake steps with the given peaks; returns (success, the largest sum of peaks at once, log).

        No step ends before `together` of them ran at once, however late a busy PC starts them (#10442)."""
        lock = threading.Lock()
        active = largest = running = 0
        met = threading.Event()
        peaks = {f"step-{index}": peak for index, peak in enumerate(peaks_mib)}

        def fake(label, command, timings):
            nonlocal active, largest, running
            with lock:
                active += peaks[label]
                running += 1
                largest = max(largest, active)
                if running >= together:
                    met.set()
            if not met.wait(30):
                met.set()  # they do not run together: the test says so, and the others need not wait as long
            threading.Event().wait(0.05)
            Path(command[0]).write_bytes(b"x")
            with lock:
                active -= peaks[label]
                running -= 1
            timings.append((label, 0.05, 0))
            return True

        log = io.StringIO()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            steps = [pack.ExportStep(label, (str(root / label),), (root / label,), memory_mib=peak)
                     for label, peak in peaks.items()]
            with contextlib.redirect_stdout(log), \
                    mock.patch.object(pack, "_run", side_effect=run or fake), \
                    mock.patch.object(commit_charge, "available_worker_memory", side_effect=available), \
                    mock.patch.object(process_speed, "descendants_private_bytes", return_value=0):
                success = pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat", "datpipe", [], max_workers=max_workers,
                    failure_lines=failures)
        return success, largest, log.getvalue()

    def test_steps_side_by_side_stay_within_the_free_memory(self):
        # 3 GiB free less the 1 GiB reserve: two of the 1000 MiB steps fit, or one and the small ones.
        success, largest, _ = self.run_steps([1000, 1000, 1000, 200, 200], lambda: 3 * GIB, together=2)
        self.assertTrue(success)
        self.assertLessEqual(largest, 2048)
        self.assertGreater(largest, 1000)

    def test_a_step_is_admitted_only_while_its_peak_fits_beside_the_others(self):
        budget = export_memory.MemoryBudget()
        large, small = (pack.ExportStep(str(peak), (), (), memory_mib=peak) for peak in (1000, 200))
        with mock.patch.object(commit_charge, "available_worker_memory", return_value=3 * GIB), \
                mock.patch.object(process_speed, "descendants_private_bytes", return_value=0):
            for step, fits in ((large, True), (large, True), (large, False), (small, False)):
                with self.subTest(claimed=budget.claimed, step=step.label):
                    self.assertEqual(budget.fits(step), fits)
                if fits:
                    budget.claim(step)
            budget.release(large)
            self.assertTrue(budget.fits(small))
        with mock.patch.object(commit_charge, "available_worker_memory", return_value=GIB):
            self.assertTrue(export_memory.MemoryBudget().fits(large), "one step runs whatever is free")

    def test_a_step_larger_than_the_free_memory_still_runs_on_its_own(self):
        success, largest, _ = self.run_steps([1200, 1200, 100], lambda: GIB)
        self.assertTrue(success)
        self.assertEqual(largest, 1200)

    def test_unknown_memory_leaves_the_worker_limit_in_charge(self):
        success, largest, _ = self.run_steps([5000, 5000], lambda: 0, max_workers=2, together=2)
        self.assertTrue(success)
        self.assertEqual(largest, 10000)

    def test_memory_taken_by_another_program_meanwhile_holds_the_next_step_back(self):
        # A 4 GiB step runs and a game took memory after it started: 5 GiB are free.
        budget = export_memory.MemoryBudget()
        budget.claim(pack.ExportStep("running", (), (), memory_mib=4096))
        following = pack.ExportStep("next", (), (), memory_mib=2048)
        with mock.patch.object(commit_charge, "available_worker_memory", return_value=5 * GIB):
            for held, fits in ((GIB // 2, False), (4 * GIB, True)):  # still growing; at its peak
                with self.subTest(held=held), mock.patch.object(
                        process_speed, "descendants_private_bytes", return_value=held):
                    self.assertEqual(budget.fits(following), fits)

    @unittest.skipUnless(sys.platform == "win32", "reads Windows' process counters")
    def test_descendants_private_bytes_counts_a_child(self):
        with subprocess.Popen([sys.executable, "-c", "held = b'x' * (64 << 20); print(1, flush=True); input()"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as child:
            child.stdout.readline()
            held = process_speed.descendants_private_bytes()
            child.communicate(b"\n")
        self.assertGreaterEqual(held, 64 << 20)

    def test_a_step_out_of_memory_runs_again_on_its_own(self):
        lock = threading.Lock()
        running, seen = set(), []

        def run(label, command, timings):
            with lock:
                running.add(label)
                seen.append((label, len(running)))
                first = sum(name == label for name, _ in seen) == 1
            threading.Event().wait(0.05)
            exhausted = label == "step-0" and first
            if not exhausted:
                Path(command[0]).write_bytes(b"x")
            with lock:
                running.discard(label)
            timings.append((label, 0.05, 12 if exhausted else 0))
            return not exhausted

        success, _, log = self.run_steps([100, 100, 100, 100], lambda: 64 * GIB, max_workers=2, run=run)
        self.assertTrue(success)
        self.assertEqual([count for name, count in seen if name == "step-0"][1], 1)
        self.assertIn("ran out of memory", log)
        self.assertNotIn("dat_error", log)

    def test_out_of_memory_twice_tells_the_player_in_plain_words(self):
        attempts = []

        def run(label, command, timings):
            attempts.append(label)
            timings.append((label, 0.0, 12))
            return False

        failures = []
        success, _, log = self.run_steps([100], lambda: 64 * GIB, run=run, failures=failures)
        self.assertFalse(success)
        self.assertEqual(attempts, ["step-0", "step-0"])
        self.assertIn("[ACPACK] out_of_memory", log.splitlines())
        self.assertIn(f"[ACPACK] dat_error {export_memory.PLAYER_MESSAGE}", log.splitlines())
        self.assertEqual(failures, ["[cookless] export step failed: step-0: ran out of memory"])


if __name__ == "__main__":
    sys.exit(unittest.main())
