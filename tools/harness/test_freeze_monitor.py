"""Freeze detection, counter parsing, and bounded capture worker supervision."""

import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest
from unittest import mock

from tools import freeze_monitor
from tools.freeze_monitor import FreezeTracker, GrabResult


class FreezeTrackerTest(unittest.TestCase):
    def test_onset_and_recovery(self):
        tracker = FreezeTracker()
        self.assertIsNone(tracker.observe(GrabResult("ok", 60), 0.0))
        self.assertEqual(tracker.observe(GrabResult("HUNG", 6000), 10.0), "onset")
        self.assertIsNone(tracker.observe(GrabResult("HUNG", 6000), 18.0))
        self.assertIsNone(tracker.observe(GrabResult("pending", 0), 20.0))
        # The first grab back after a freeze can fail at once (seen on "dan"): that ends it too.
        self.assertEqual(tracker.observe(GrabResult("failed", 5), 503.0), "recovered after 493 s")
        self.assertIsNone(tracker.observe(GrabResult("ok", 60), 505.0))

    def test_recovery_starts_once_per_freeze(self):
        tracker = FreezeTracker()
        self.assertFalse(tracker.should_recover(100.0, 60.0))  # not frozen
        tracker.observe(GrabResult("HUNG", 6000), 0.0)
        self.assertFalse(tracker.should_recover(59.0, 60.0))
        self.assertFalse(tracker.should_recover(59.0, 0.0))  # 0: never
        self.assertTrue(tracker.should_recover(60.0, 60.0))
        self.assertFalse(tracker.should_recover(90.0, 60.0))
        # The next freeze gets its own.
        tracker.observe(GrabResult("ok", 60), 100.0)
        tracker.observe(GrabResult("HUNG", 6000), 200.0)
        self.assertTrue(tracker.should_recover(260.0, 60.0))

    def test_pinned_fires_once_per_run_of_busy_samples(self):
        tracker = FreezeTracker()
        fired = [tracker.observe_cpu(cores) for cores in (0.5, 0.9, 1.0, 1.0, 1.0, None, 0.9, 0.85, 0.8)]
        # The third busy sample in a row, not again while it stays busy; a sample with no counter
        # breaks the run.
        self.assertEqual(fired, [False, False, False, True, False, False, False, False, True])

    def test_captures_are_spaced_out(self):
        tracker = FreezeTracker()
        self.assertTrue(tracker.should_capture(10.0))
        self.assertFalse(tracker.should_capture(10.0 + freeze_monitor.CAPTURE_COOLDOWN_S - 1))
        self.assertTrue(tracker.should_capture(10.0 + freeze_monitor.CAPTURE_COOLDOWN_S))

    def test_a_failed_grab_alone_is_not_a_freeze(self):
        tracker = FreezeTracker()
        self.assertIsNone(tracker.observe(GrabResult("failed", 5), 0.0))
        self.assertIsNone(tracker.onset)


class CounterParsingTest(unittest.TestCase):
    def test_gpu_engines_sum_per_process(self):
        totals = freeze_monitor.gpu_by_pid({
            "pid_8380_luid_0x00000000_0x0000D1E2_phys_0_eng_0_engtype_3D": 12.5,
            "pid_8380_luid_0x00000000_0x0000D1E2_phys_0_eng_5_engtype_Copy": 0.5,
            "pid_24376_luid_0x00000000_0x0000D1E2_phys_0_eng_0_engtype_3D": 30.0,
            "_Total": 99.0,
            "pid_x_luid": 1.0,
        })
        self.assertEqual(totals, {8380: 13.0, 24376: 30.0})

    def test_process_cpu_joins_on_the_pid_suffix(self):
        cpu = freeze_monitor.cpu_by_pid({"dwm:1268": 288.0, "dwm:8380": 2.0, "_Total": 900.0},
                                        {"dwm:1268": 0.0, "dwm:8380": 1.0})
        self.assertEqual(cpu, {1268: (2.88, 0.0), 8380: (0.02, 0.01)})


class GrabTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.worker = freeze_monitor.GrabWorker(Path(folder.name) / "progress.txt", diagnostics=True)

    def test_worker_returns_a_capture_result(self):
        with mock.patch.object(freeze_monitor, "GRAB_CODE", "raise SystemExit(0)"):
            result = self.worker.grab(5.0)
        self.assertEqual(result.state, "ok")
        self.assertIsNone(self.worker.pending_pid())

    def test_timeout_terminates_the_owned_worker(self):
        with mock.patch.object(freeze_monitor, "GRAB_CODE", "import time; time.sleep(15)"):
            start = time.monotonic()
            result = self.worker.grab(0.2)
        self.assertEqual(result.state, "HUNG")
        self.assertLess(time.monotonic() - start, 3)
        self.assertIsNone(self.worker.pending_pid(), result.detail)

    def test_result_survives_a_delayed_process_exit(self):
        code = ("import sys, time\n"
                "with open(sys.argv[1], 'w', encoding='ascii') as output:\n"
                "    print('result ok', file=output)\n"
                "time.sleep(15)\n")
        with mock.patch.object(freeze_monitor, "GRAB_CODE", code):
            result = self.worker.grab(1.0)
        self.assertEqual(result.state, "ok")
        self.assertIn("exit deadline reached", result.detail)
        self.assertIsNone(self.worker.pending_pid(), result.detail)

    def test_retained_worker_prevents_another_grab_until_it_exits(self):
        retained = mock.Mock(pid=11)
        retained.poll.return_value = None
        retained.wait.side_effect = subprocess.TimeoutExpired("capture", 0.1)
        fresh = mock.Mock(pid=12)
        fresh.wait.return_value = 0
        with mock.patch.object(freeze_monitor.subprocess, "Popen", side_effect=[retained, fresh]) as spawn:
            self.assertEqual(self.worker.grab(0.1).state, "HUNG")
            pending = self.worker.grab(0.1)
            self.assertEqual(pending.state, "pending")
            self.assertIn("worker 11", pending.detail)
            spawn.assert_called_once()
            retained.poll.return_value = 1
            self.assertEqual(self.worker.grab(0.1).state, "ok")

    @unittest.skipUnless(os.name == "nt" and os.environ.get("MATTEKAR_LIVE_BITBLT") == "1",
                         "set MATTEKAR_LIVE_BITBLT=1 to check the local Windows desktop")
    def test_a_grab_answers_on_a_live_desktop(self):
        result = self.worker.grab(30.0)
        # "failed" is a desktop with no picture to give (a CI service session); either answers.
        self.assertIsNone(self.worker.pending_pid(), result.detail)
        self.assertIn(result.state, ("ok", "failed"), result.detail)


if __name__ == "__main__":
    unittest.main()
