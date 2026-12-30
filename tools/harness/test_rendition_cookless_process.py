"""Process behavior at the cookless export cache boundary."""

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools import commit_charge
from tools.rendition import cookless_content_pack_v1 as pack


class CooklessProcessTests(unittest.TestCase):
    def test_failed_producer_logs_resources_and_child_exit_code(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            command = (sys.executable, "-c", "raise SystemExit(7)")
            step = pack.ExportStep("test corpus", command, (root / "corpus.accontent",))
            failures = []
            log = io.StringIO()
            memory = commit_charge.AvailableMemory(2 << 30, 1 << 30)
            with contextlib.redirect_stdout(log), mock.patch.object(
                    commit_charge, "available_memory", return_value=memory):
                self.assertFalse(pack._run_cached_export_steps(
                    [step], root / "cache.json", "dat-v1", "datpipe-v1", [], failure_lines=failures))
            self.assertIn("available RAM 2.00 GiB, commit headroom 1.00 GiB", log.getvalue())
            self.assertRegex(log.getvalue(), r"cache drive free [\d.]+ GiB, temp drive free [\d.]+ GiB")
            self.assertIn("(exit 7)", log.getvalue())
            self.assertEqual(failures, ["[cookless] export step failed: test corpus: exit code 7"])

    def test_timed_out_producer_is_reported_and_retried(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "corpus.accontent"
            started = root / "started"
            command = (sys.executable, "-c",
                       "from pathlib import Path; import sys, time; "
                       "started, output = map(Path, sys.argv[1:]); "
                       "first = not started.exists(); started.touch(); "
                       "time.sleep(60 if first else 0); output.write_bytes(b'corpus')",
                       str(started), str(output))
            step = pack.ExportStep("test corpus", command, (output,))
            cache = root / "cache.json"
            failures = []
            with mock.patch.object(pack, "EXPORT_STEP_TIMEOUT_SECONDS", 2):
                self.assertFalse(pack._run_cached_export_steps(
                    [step], cache, "dat-v1", "datpipe-v1", [], failure_lines=failures))
            self.assertTrue(started.is_file())
            self.assertFalse(output.exists())
            self.assertEqual(failures, ["[cookless] export step failed: test corpus: timed out after 2 seconds"])
            self.assertTrue(pack._run_cached_export_steps(
                [step], cache, "dat-v1", "datpipe-v1", []))
            self.assertEqual(output.read_bytes(), b"corpus")
