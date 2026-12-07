"""Shared stdlib-unittest helpers for the terrain conformance tests.

The suite runs under plain `unittest` (no pytest / no pip) so it works on the dep-free self-hosted
Linux runner -- the same convention as tools/harness. Run:

    python -m unittest discover -s tests/terrain -p 'test_*.py'

This module is a sibling (not a test_*.py), so discovery imports but never runs it. It is importable
as a top-level module because `discover -s tests/terrain` puts tests/terrain on sys.path.
"""
import os
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)


class TmpCase(unittest.TestCase):
    """A TestCase with a fresh temp dir per test (self.tmp), auto-removed."""

    def setUp(self):
        self._td = tempfile.TemporaryDirectory()
        self.tmp = self._td.name

    def tearDown(self):
        self._td.cleanup()


def asset_paths():
    """Retail-derived inputs (DATs + staged blobs), or None if absent (portable runner). Honours
    AC_DAT_DIR / AC_TERRAIN_OUT, else the conventional repo layout."""
    dat = os.environ.get("AC_DAT_DIR", os.path.join(REPO, "dat"))
    out = os.environ.get("AC_TERRAIN_OUT", os.path.join(REPO, "datpipe", "out"))
    if (os.path.exists(os.path.join(dat, "client_cell_1.dat"))
            and os.path.exists(os.path.join(out, "terrain_world.bin"))
            and os.path.exists(os.path.join(out, "terrain_control.bin"))):
        return {"dat": dat, "out": out,
                "manifest": os.path.join(REPO, "tests", "terrain", "known_areas.json")}
    return None
