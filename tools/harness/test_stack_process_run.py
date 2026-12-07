"""The stack's shared step runner, stack_process._run (#3900).

Windows-only: stack_process binds kernel32/user32 at import."""
import os
import sys
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "stack"))


@unittest.skipUnless(os.name == "nt", "stack_process binds Win32 at import")
class StepRunnerTests(unittest.TestCase):
    def setUp(self):
        import stack_process
        self.stack_process = stack_process

    def test_a_step_reports_its_exit_code_and_both_streams(self):
        code, output = self.stack_process._run(
            [sys.executable, "-c", "import sys; print('out'); print('err', file=sys.stderr); sys.exit(3)"], 30)
        self.assertEqual(3, code)
        self.assertIn("out", output)
        self.assertIn("err", output)

    def test_a_timed_out_step_returns_even_while_its_child_holds_the_output_pipe(self):
        # The step starts a child that inherits its output pipe and outlives it, as an
        # orphaned pool worker did: the caller must still get its answer near its timeout.
        step = [sys.executable, "-c",
                "import subprocess, sys, time; "
                "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(10)']); time.sleep(30)"]
        started = time.monotonic()
        with mock.patch.object(self.stack_process, "_TIMEOUT_DRAIN_SECONDS", 1.0):
            code, output = self.stack_process._run(step, 3)
        self.assertLess(time.monotonic() - started, 8)
        self.assertIsNone(code)
        self.assertIn("<timed out after 3s>", output)
        self.assertIn("output cut short", output)


if __name__ == "__main__":
    unittest.main()
