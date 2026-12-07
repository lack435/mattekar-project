"""coverage_status: review marks on a coverage set's contexts, and how they close and reopen them."""
from __future__ import annotations

import csv
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.world_art import coverage_status as marks


def report_row(cell="005B0132", architecture="dressed", lighting="lit", uncovered="", key="k1") -> dict:
    return dict(cell=cell, shape="01030000", drawn="0:08000166", context_cells="12", architecture=architecture,
                lighting=lighting, uncovered=uncovered, probe_key=key)


class CoverageStatusTest(unittest.TestCase):
    def test_batch_approval_validates_every_cell_before_saving(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            first, second = report_row(), report_row(cell="001E0103", key="k2")
            with (root / "cells.csv").open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=first)
                writer.writeheader()
                writer.writerows([first, second])
            (root / "run.json").write_text('{"set":"test-set"}', encoding="utf-8")
            selection = root / "selection.txt"
            saved = root / "marks.json"
            args = ["coverage_status", "mark", str(root), "@" + str(selection), "approved", "--by", "panel"]
            with patch("sys.argv", args), patch.object(marks.profile, "REPO", root), patch.object(marks, "path", return_value=saved):
                selection.write_text(first["cell"] + "\ninvalid\n", encoding="utf-8")
                with self.assertRaises(SystemExit):
                    marks.main()
                self.assertFalse(saved.exists())
                selection.write_text(first["cell"] + "\n" + second["cell"] + "\n", encoding="utf-8")
                marks.main()
                self.assertEqual({k: (v["review"], v["by"]) for k, v in marks.load("test-set").items()},
                                 {"k1": ("approved", "panel"), "k2": ("approved", "panel")})

    def test_agent_marks_wait_for_review_and_a_review_takes_them_over(self):
        contexts = {}
        row = report_row()
        marks.apply(contexts, row, "agent-lit", now="t1")
        marks.apply(contexts, row, "agent-fit", now="t2")
        self.assertEqual(marks.review(contexts["k1"], row), "agent fit, lit")
        self.assertTrue(marks.is_awaiting(marks.review(contexts["k1"], row)))
        marks.apply(contexts, row, "approved", by="panel", now="t3")
        self.assertEqual(marks.review(contexts["k1"], row), "approved")
        self.assertNotIn("agent", contexts["k1"])
        # New agent work on an approved context asks for a fresh review.
        marks.apply(contexts, row, "agent-fit", now="t4")
        self.assertEqual(marks.review(contexts["k1"], row), "agent fit")
        self.assertIsNone(marks.apply(contexts, row, "clear"))
        self.assertEqual(marks.review(contexts.get("k1"), row), "")

    def test_a_closed_context_reopens_when_a_re_check_measures_something_else(self):
        contexts = {}
        kept = report_row(architecture="partial", uncovered="ceiling native")
        marks.apply(contexts, kept, "intentional", reason="the retail vault stays", now="t1")
        self.assertTrue(marks.is_closed(marks.review(contexts["k1"], kept)))
        # Unsettled, not built or not probed this time: still what the user closed.
        self.assertEqual(marks.review(contexts["k1"], dict(kept, lighting="lit (unsettled)")), "intentional")
        self.assertEqual(marks.review(contexts["k1"], dict(kept, architecture="not built")), "intentional")
        # The ceiling went missing (a replacement model changed): reopened.
        changed = dict(kept, uncovered="ceiling missing")
        self.assertEqual(marks.review(contexts["k1"], changed), marks.CHANGED)
        self.assertFalse(marks.is_closed(marks.CHANGED))

    def test_marks_survive_a_round_trip_through_the_set_file(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self.assertEqual(marks.load("cell-019E0114-and-3", root), {})
            contexts = {}
            marks.apply(contexts, report_row(key="k2"), "approved", now="t1")
            marks.apply(contexts, report_row(cell="001E0103", key="k1"), "agent-fit", now="t1")
            marks.save("cell-019E0114-and-3", contexts, root)
            loaded = marks.load("cell-019E0114-and-3", root)
        self.assertEqual(list(loaded), ["k1", "k2"])
        self.assertEqual(loaded["k2"]["review"], "approved")

    def test_an_agent_mark_on_work_the_report_still_reads_open_is_flagged(self):
        self.assertIn("re-check", marks.warning(report_row(architecture="native"), "agent-fit"))
        self.assertIn("re-check", marks.warning(report_row(lighting="dark"), "agent-lit"))
        self.assertEqual(marks.warning(report_row(), "agent-fit"), "")


if __name__ == "__main__":
    unittest.main()
