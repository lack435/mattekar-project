"""coverage_runs: a dungeon coverage run's rows survive appends, and its stamp moves with what builds a cell."""
from __future__ import annotations

import csv
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.world_art import coverage_runs as runs


def native_row(cell: int, **values) -> dict:
    row = dict(cell=f"{cell:08X}", built="1", settled="1", pieces="", lit_slots="0")
    row.update(values)
    return row


class CoverageRunRowsTest(unittest.TestCase):
    def test_rows_append_chunk_by_chunk_and_read_back_by_cell(self):
        with tempfile.TemporaryDirectory() as folder:
            run = Path(folder)
            self.assertEqual(runs.append_rows(run, [native_row(1), native_row(2)], "aaa"), 2)
            # A later chunk keeps the first chunk's columns; a carried row keeps the stamp it was built under.
            runs.append_rows(run, [native_row(3, stamp="old")], "bbb", carried_from="report-1")
            rows = runs.load_rows(run)
            with (run / runs.ROWS).open(encoding="utf-8", newline="") as stream:
                header = next(csv.reader(stream))
        self.assertEqual(sorted(rows), [1, 2, 3])
        self.assertEqual(header[-2:], ["stamp", "carried_from"])
        self.assertEqual((rows[1]["stamp"], rows[1]["carried_from"]), ("aaa", ""))
        self.assertEqual((rows[3]["stamp"], rows[3]["carried_from"]), ("old", "report-1"))

    def test_a_run_started_by_an_older_version_keeps_new_columns_when_it_resumes(self):
        with tempfile.TemporaryDirectory() as folder:
            run = Path(folder)
            with (run / runs.ROWS).open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=["cell", "built", "stamp", "carried_from"])
                writer.writeheader()
                writer.writerow(dict(cell="00000001", built="1", stamp="old", carried_from=""))
            runs.append_rows(run, [native_row(2, probe_key="k")], "new")
            rows = runs.load_rows(run)
        self.assertEqual(rows[2]["probe_key"], "k")
        self.assertEqual((rows[1]["stamp"], rows[1]["probe_key"]), ("old", ""))

    def test_a_report_written_before_runs_reads_its_cells_csv(self):
        with tempfile.TemporaryDirectory() as folder:
            report = Path(folder)
            with (report / "cells.csv").open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=["cell", "built", "architecture"])
                writer.writeheader()
                writer.writerows([dict(cell="00000001", built="1", architecture="native"),
                                  dict(cell="00000002", built="", architecture="not probed")])
            # A planned cell that was never built is not a row to carry.
            self.assertEqual(sorted(runs.load_rows(report)), [1])


class CoverageRunStampTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.repo = Path(self.folder.name)
        for command in (["init", "-q"], ["config", "user.email", "t@t"], ["config", "user.name", "t"]):
            subprocess.run(["git", *command], cwd=self.repo, check=True)
        self.recipes = self.repo / "ue/Tools/dungeon_recipes.py"
        self.recipes.parent.mkdir(parents=True)
        self.recipes.write_text("RECIPES = {}\n", encoding="utf-8")
        (self.repo / "README").write_text("x\n", encoding="utf-8")
        subprocess.run(["git", "add", "-A"], cwd=self.repo, check=True)
        subprocess.run(["git", "commit", "-q", "-m", "start"], cwd=self.repo, check=True)

    def tearDown(self):
        self.folder.cleanup()

    def test_the_stamp_moves_with_kit_changes_and_ignores_the_rest(self):
        first = runs.stamp(self.repo)
        (self.repo / "README").write_text("unrelated\n", encoding="utf-8")
        self.assertEqual(runs.stamp(self.repo), first)
        self.recipes.write_text("RECIPES = {'stone': 1}\n", encoding="utf-8")
        edited = runs.stamp(self.repo)
        self.assertNotEqual(edited, first)
        # New, uncommitted kit art counts too.
        art = self.repo / "ue/Content/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_new.uasset"
        art.parent.mkdir(parents=True)
        art.write_bytes(b"mesh")
        self.assertNotEqual(runs.stamp(self.repo), edited)


if __name__ == "__main__":
    unittest.main()
