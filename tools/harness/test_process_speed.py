"""The full-speed opt-out (tools/rendition/process_speed.py).

These tests may run inside a release_detached step, whose own FullSpeedTree sweep opts every
process in its tree out of throttling every two seconds -- this test's children included (#8146).
So no test asserts a child's throttling state *before* it acts: priority, which the sweep never
changes, carries the before-state, and the throttling assertions are on the after-state only.
"""
import os
import subprocess
import sys
import unittest
from unittest import mock

from tools.rendition import process_speed

BELOW_NORMAL_PRIORITY_CLASS = 0x4000
ABOVE_NORMAL_PRIORITY_CLASS = 0x8000


@unittest.skipUnless(sys.platform == "win32", "Windows priority classes and power throttling")
class FullSpeedTests(unittest.TestCase):
    def _child(self, priority_class):
        child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"],
                                 creationflags=priority_class)
        self.addCleanup(child.wait)
        self.addCleanup(child.kill)
        return child

    def test_a_below_normal_process_is_raised_and_unthrottled(self):
        child = self._child(BELOW_NORMAL_PRIORITY_CLASS)
        self.assertTrue(process_speed.describe_speed(child.pid).startswith("priority below normal, "))
        self.assertTrue(process_speed.run_at_full_speed(child.pid))
        self.assertTrue(process_speed.describe_speed(child.pid).startswith("priority normal, speed throttling off, "))

    def test_quiet_work_stays_below_other_programs(self):
        child = self._child(0)
        with mock.patch.dict(os.environ, {process_speed.LOW_PRIORITY_VARIABLE: "1"}):
            self.assertTrue(process_speed.run_at_full_speed(child.pid))
        self.assertTrue(process_speed.describe_speed(child.pid).startswith(
            "priority below normal, speed throttling off"))
        with process_speed._Process(child.pid) as process:
            disk = process.ctypes.c_ulong(0xFF)
            self.assertEqual(process.ctypes.WinDLL("ntdll").NtQueryInformationProcess(
                process.ctypes.c_void_p(process.handle), 33, process.ctypes.byref(disk), 4, None), 0)
        self.assertEqual(disk.value, 1, "low disk priority")

    def test_a_higher_priority_is_kept(self):
        child = self._child(ABOVE_NORMAL_PRIORITY_CLASS)
        self.assertTrue(process_speed.run_at_full_speed(child.pid))
        self.assertTrue(process_speed.describe_speed(child.pid).startswith("priority above normal, speed throttling off"))

    def test_a_tree_sweep_reaches_grandchildren_and_survives_their_parent(self):
        """#7960: the opt-out is not inherited, so a release step's own children need it set."""
        script = ("import subprocess, sys, time; "
                  "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], "
                  "creationflags=0x4000); "
                  "print(child.pid, flush=True); time.sleep(60)")
        parent = subprocess.Popen([sys.executable, "-c", script], stdout=subprocess.PIPE, text=True)
        self.addCleanup(parent.wait)
        self.addCleanup(parent.kill)
        grandchild = int(parent.stdout.readline())
        self.addCleanup(lambda: subprocess.run(["taskkill", "/PID", str(grandchild), "/F"],
                                               capture_output=True))
        self.assertTrue(process_speed.describe_speed(grandchild).startswith("priority below normal, "))
        heard = []
        tree = process_speed.FullSpeedTree(log=heard.append)
        self.assertGreaterEqual(tree.sweep(), 2)
        self.assertIn(parent.pid, tree.tracked)
        self.assertIn(grandchild, tree.tracked)
        # The opt-out only: the grandchild keeps its own below-normal class.
        self.assertTrue(process_speed.describe_speed(grandchild).startswith(
            "priority below normal, speed throttling off"))
        self.assertEqual(len(heard), 1)  # one image name (python), however many processes
        self.assertEqual(tree.sweep(), 0)
        # A grandchild whose parent exited is still tracked.
        parent.kill()
        parent.wait()
        self.assertIn(grandchild, tree.tracked)
        tree.sweep()
        self.assertIn(grandchild, tree.tracked)
        # A tracked pid whose creation time changed was reused by another process: dropped.
        tree.tracked[grandchild] -= 1
        tree.sweep()
        self.assertNotIn(grandchild, tree.tracked)


if __name__ == "__main__":
    unittest.main()
