"""Portable check that the committed C++ golden vectors still match the live Python reference model.

Guards the OTHER direction of the AcTerrainMath.h parity: test_ac_terrain_math.cpp checks the C++
header against cpp/ac_split_golden.txt, and this checks that golden against terrain_model.ac_split_dir
-- so a drift in EITHER the C++ header or the Python model breaks the chain. If the split algorithm
changes intentionally, regenerate with `python tests/terrain/cpp/gen_split_golden.py` and review.

Also opportunistically compiles + runs the standalone C++ test when a POSIX C++ compiler is on PATH
(the MSVC path is covered by cpp/build_cpp_test.ps1 / the cpp-parity CI job instead).
"""
import os
import shutil
import subprocess
import tempfile
import unittest

from _helpers import REPO

from tools.terrain_conformance import terrain_model as tm

CPP = os.path.join(REPO, "tests", "terrain", "cpp")
GOLDEN = os.path.join(CPP, "ac_split_golden.txt")
INCLUDE = os.path.join(REPO, "ue", "Plugins", "AcBridge", "Source", "AcBridge", "Private")


def _find_posix_cxx():
    for cc in ("c++", "g++", "clang++"):
        if shutil.which(cc):
            return cc
    return None


class CppParityTests(unittest.TestCase):
    def test_committed_golden_matches_model(self):
        self.assertTrue(os.path.exists(GOLDEN), "golden file missing (run gen_split_golden.py)")
        n = 0
        with open(GOLDEN) as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                lbx, lby, cx, cy, expect = (int(x) for x in line.split())
                got = 1 if tm.ac_split_dir(lbx, lby, cx, cy) else 0
                self.assertEqual(got, expect, f"golden stale at ({lbx},{lby},{cx},{cy})")
                n += 1
        self.assertGreaterEqual(n, 1000, f"golden unexpectedly small ({n} rows)")

    def test_cpp_standalone_builds_and_passes(self):
        cc = _find_posix_cxx()
        if cc is None:
            self.skipTest("no POSIX C++ compiler on PATH (cl is exercised by cpp/build_cpp_test.ps1)")
        with tempfile.TemporaryDirectory() as td:
            exe = os.path.join(td, "t")
            build = subprocess.run(
                [cc, "-std=c++17", f"-I{INCLUDE}", os.path.join(CPP, "test_ac_terrain_math.cpp"),
                 "-o", exe], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"C++ build failed:\n{build.stderr}")
            run = subprocess.run([exe, GOLDEN], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, f"C++ test failed:\n{run.stdout}\n{run.stderr}")


if __name__ == "__main__":
    unittest.main()
