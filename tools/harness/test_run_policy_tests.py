"""The bridge policy-test driver (bridge/tests/run_policy_tests.py) exists so that a test
runs because its file exists. These cover the planning half without a compiler: discovery
and the command shape. The compile-and-run half is proven by the CI contract job itself."""
from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "bridge" / "tests"))
import run_policy_tests as rpt  # noqa: E402


class DiscoveryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="policy-"))
        self.addCleanup(lambda: __import__("shutil").rmtree(self.tmp, ignore_errors=True))
        for name in ("b_channel_test.cpp", "a_policy_test.cpp", "helper.h", "notes.cpp"):
            (self.tmp / name).write_text("//\n")

    def test_every_test_source_is_found_and_only_those(self) -> None:
        self.assertEqual([p.name for p in rpt.discover(self.tmp)],
                         ["a_policy_test.cpp", "b_channel_test.cpp"])

    def test_a_named_subset_keeps_the_caller_order_and_rejects_unknown_names(self) -> None:
        picked = rpt.discover(self.tmp, ["b_channel_test", "a_policy_test.cpp"])
        self.assertEqual([p.name for p in picked], ["b_channel_test.cpp", "a_policy_test.cpp"])
        with self.assertRaises(SystemExit):
            rpt.discover(self.tmp, ["nope_test"])

    def test_an_empty_directory_is_a_failure_not_a_green_run(self) -> None:
        empty = self.tmp / "empty"
        empty.mkdir()
        self.assertEqual(rpt.discover(empty), [])
        saved = rpt.TEST_DIR
        rpt.TEST_DIR = empty
        try:
            self.assertEqual(rpt.main(["--out", str(self.tmp / "build")]), 1)
        finally:
            rpt.TEST_DIR = saved


class CommandTests(unittest.TestCase):
    def test_command_carries_the_gate_flags_and_names_the_exe_by_arch(self) -> None:
        src = Path("bridge", "tests", "x_policy_test.cpp")
        out = Path("bridge", "tests", "build")
        cmd, exe = rpt.compile_command(src, "x86", out, repo=Path("R"))
        self.assertEqual(exe, out / "x86" / "x_policy_test_x86.exe")
        self.assertEqual(cmd[0], "cl")
        for flag in ("/W4", "/WX", "/std:c++17"):
            self.assertIn(flag, cmd)
        includes = [cmd[i + 1] for i, tok in enumerate(cmd) if tok == "/I"]
        self.assertEqual(includes, [str(Path("R") / inc) for inc in rpt.INCLUDE_DIRS])
        self.assertIn(str(src), cmd)
        self.assertIn(f"/Fe:{exe}", cmd)
        self.assertIn(f"/Fo:{out / 'x86'}{os.sep}", cmd)


if __name__ == "__main__":
    unittest.main()
