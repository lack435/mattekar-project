"""Guards for tools/pipeline_report.py -- the stitched content-pack run report.

Three behaviours the cross-model review of PR #475 flagged and these pin:

- reporting is best-effort: a write failure disables the report, it never raises,
  and it can never turn a successful build into a failed one;
- the in-progress substep survives a kill through the sidecar, which is cleared on
  completion;
- provenance is honest: `product_dirty` is None (not False) when it cannot be
  determined, and a git-less bundle falls back to the build-time stamp.
"""

import importlib.util
import json
import os
import pathlib
import sys
import tempfile
import unittest
from unittest import mock


REPO = pathlib.Path(__file__).resolve().parents[2]
TOOLS = REPO / "tools"


def load_module():
    sys.path.insert(0, str(TOOLS))
    sys.path.insert(0, str(REPO / "ue" / "Tools"))
    try:
        spec = importlib.util.spec_from_file_location(
            "pipeline_report_test", TOOLS / "pipeline_report.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)
        sys.path.pop(0)


pr = load_module()


class _FakeCompleted:
    def __init__(self, returncode, stdout=""):
        self.returncode = returncode
        self.stdout = stdout


class RunReportTests(unittest.TestCase):
    def test_a_completed_run_is_readable_and_parses(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.record_substep("cook", "cook+stage+pak", ["uat", "cook"], {
                "return_code": 0, "elapsed_seconds": 12.0,
                "process_started_unix_seconds": 1.0,
                "tree_cpu_seconds": 40.0, "samples": [{"elapsed_seconds": 1.0}]})
            report.record_phase("cook", True, 12.0)
            report.finish(True)
            with open(path, encoding="utf-8") as fh:
                data = json.load(fh)
            self.assertTrue(data["completed"])
            self.assertTrue(data["ok"])
            self.assertEqual(len(data["substeps"]), 1)
            self.assertEqual(data["substeps"][0]["tree_cpu_seconds"], 40.0)
            self.assertEqual(data["phases"][0]["label"], "cook")

    def test_a_write_failure_disables_the_report_and_never_raises(self):
        """The review's finding 3: a report I/O error must not fail the build."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            self.assertTrue(report.writable)
            with mock.patch.object(pr.manifest_io, "write_json_atomic",
                                   side_effect=OSError("disk full")):
                # None of these may raise, even though every write now fails.
                report.record_substep("cook", "c", ["x"], {"return_code": 0})
                report.record_phase("cook", True, 1.0)
                report.checkpoint_active({"phase": "cook"})
                self.assertEqual(report.finish(True), path)
            self.assertFalse(report.writable)

    def test_the_active_sidecar_captures_progress_and_is_cleared_on_completion(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.checkpoint_active({"phase": "cook", "sample_count": 3})
            self.assertTrue(os.path.isfile(report.progress_path))
            with open(report.progress_path, encoding="utf-8") as fh:
                progress = json.load(fh)
            self.assertEqual(progress["active_substep"]["sample_count"], 3)
            # Completing the substep drops the sidecar: nothing is running now.
            report.record_substep("cook", "c", ["x"], {"return_code": 0})
            self.assertFalse(os.path.isfile(report.progress_path))

    def test_substeps_are_flagged_measured_or_not(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.record_substep("cook", "measured", ["x"], {"return_code": 0})
            report.record_substep("export", "fell-back", ["y"],
                                  {"return_code": 0, "telemetry_available": False})
            with open(path, encoding="utf-8") as fh:
                subs = json.load(fh)["substeps"]
            self.assertTrue(subs[0]["telemetry_available"])   # default: measured
            self.assertFalse(subs[1]["telemetry_available"])  # explicit fallback

    def test_a_sidecar_that_cannot_be_deleted_is_tombstoned(self):
        """A share/AV lock must not leave a stale live-substep marker behind."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.checkpoint_active({"phase": "cook", "sample_count": 1})
            with mock.patch.object(pr.os, "remove", side_effect=OSError("locked")):
                report.record_substep("cook", "c", ["x"], {"return_code": 0})
            # Deletion failed, so the file remains -- but its content now says nothing
            # is active, so a reader cannot mistake it for a running substep.
            with open(report.progress_path, encoding="utf-8") as fh:
                progress = json.load(fh)
            self.assertIsNone(progress["active_substep"])
            self.assertTrue(progress["stale"])

    def test_the_sidecar_is_retained_when_the_main_report_write_fails(self):
        """The review's follow-up finding 1: clearing the sidecar before the report
        is durably rewritten would leave an interval with NEITHER record. The clear
        must happen only after a successful flush."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.checkpoint_active({"phase": "cook", "sample_count": 9})
            self.assertTrue(os.path.isfile(report.progress_path))
            # Now every write fails. record_substep must NOT delete the sidecar,
            # because the completed entry never reached the report.
            with mock.patch.object(pr.manifest_io, "write_json_atomic",
                                   side_effect=OSError("disk full")):
                report.record_substep("cook", "c", ["x"], {"return_code": 0})
            self.assertTrue(os.path.isfile(report.progress_path))

    def test_finish_clears_the_sidecar_only_after_the_active_substep_recorded(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.checkpoint_active({"phase": "cook"})
            report.record_substep("cook", "c", ["x"], {"return_code": 0})
            # Recorded, so a later finish may clear the (already-gone) sidecar.
            report.finish(True)
            self.assertFalse(os.path.isfile(report.progress_path))

    def test_finish_keeps_the_sidecar_of_an_interrupted_unrecorded_substep(self):
        """A post-launch failure raises before record_substep, so the substep lives
        only in the sidecar. finish(False) must not delete the one record of it."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            report.checkpoint_active({"phase": "cook", "sample_count": 42})
            # No record_substep -- the substep was interrupted mid-flight.
            report.finish(False)
            self.assertTrue(os.path.isfile(report.progress_path))
            with open(report.progress_path, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh)["active_substep"]["sample_count"], 42)

    def test_a_sidecar_write_failure_does_not_disable_the_main_report(self):
        """The sidecar is optional; a lock on it must not cost the completed
        substeps that the main report still can and must record."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "run.json")
            report = pr.RunReport(path, {"machine": "test"})
            real = pr.manifest_io.write_json_atomic

            def fail_sidecar_only(target, *a, **k):
                if target.endswith(".progress"):
                    raise OSError("sidecar locked")
                return real(target, *a, **k)

            with mock.patch.object(pr.manifest_io, "write_json_atomic",
                                   side_effect=fail_sidecar_only):
                report.checkpoint_active({"phase": "cook"})  # fails, best-effort
                self.assertTrue(report.writable)             # main report untouched
                report.record_substep("cook", "c", ["x"], {"return_code": 0})
            with open(path, encoding="utf-8") as fh:
                self.assertEqual(len(json.load(fh)["substeps"]), 1)


class ProvenanceTests(unittest.TestCase):
    def test_dirty_is_none_when_git_cannot_answer(self):
        """A git-less bundle must not be stamped 'clean' -- that is a confident lie."""
        with mock.patch.object(pr.subprocess, "run",
                               side_effect=OSError("no git")):
            self.assertIsNone(pr._git_dirty("/some/repo"))

    def test_dirty_distinguishes_clean_from_modified(self):
        with mock.patch.object(pr.subprocess, "run",
                               return_value=_FakeCompleted(0, "")):
            self.assertIs(pr._git_dirty("/repo"), False)
        with mock.patch.object(pr.subprocess, "run",
                               return_value=_FakeCompleted(0, " M tools/x.py\n")):
            self.assertIs(pr._git_dirty("/repo"), True)

    def test_dirty_is_none_on_nonzero_git(self):
        with mock.patch.object(pr.subprocess, "run",
                               return_value=_FakeCompleted(128, "")):
            self.assertIsNone(pr._git_dirty("/repo"))

    def test_bundle_stamp_supplies_commits_when_git_is_absent(self):
        """The bundle path: no .git, so commits come from the build-time stamp and
        provenance says so."""
        with mock.patch.object(pr.subprocess, "run",
                               side_effect=OSError("no git")), \
             mock.patch.object(pr, "_bundle_stamp",
                               return_value={"product_commit": "abc123",
                                             "engine_commit": "def456"}):
            block = pr.environment_block("/bundle", engine_dir="/bundle/engine")
        self.assertEqual(block["product_commit"], "abc123")
        self.assertEqual(block["engine_commit"], "def456")
        self.assertEqual(block["provenance_source"], "bundle_stamp")
        self.assertIsNone(block["product_dirty"])

    def test_git_provenance_wins_when_git_answers(self):
        with mock.patch.object(pr.subprocess, "run",
                               return_value=_FakeCompleted(0, "cafef00d\n")), \
             mock.patch.object(pr, "_bundle_stamp", return_value=None):
            block = pr.environment_block("/repo", engine_dir="/repo/engine")
        self.assertEqual(block["product_commit"], "cafef00d")
        self.assertEqual(block["provenance_source"], "git")


if __name__ == "__main__":
    unittest.main()
