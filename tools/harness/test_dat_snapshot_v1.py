"""The content export reads DATs a running client holds open (tools/rendition/dat_snapshot_v1.py)."""
from __future__ import annotations

import contextlib
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.rendition import dat_snapshot_v1 as dat_snapshot  # noqa: E402

NAMES = ("client_portal.dat", "client_cell_1.dat")


@contextlib.contextmanager
def held_like_acclient(path: Path):
    """Open path the way acclient.exe opens a DAT: read and write, sharing reads only."""
    import _winapi

    handle = _winapi.CreateFile(str(path), 0x80000000 | 0x40000000, 0x1, _winapi.NULL, 3, 0,
                                _winapi.NULL)
    try:
        yield
    finally:
        _winapi.CloseHandle(handle)


@unittest.skipUnless(sys.platform == "win32", "Windows share modes")
class DatSnapshotTests(unittest.TestCase):
    def setUp(self):
        self._temporary = tempfile.TemporaryDirectory()
        self.root = Path(self._temporary.name)
        self.dat = self.root / "dat"
        self.dat.mkdir()
        for index, name in enumerate(NAMES):
            (self.dat / name).write_bytes(bytes([index]) * 4096 + name.encode())
        self.work = self.root / "work"
        self.work.mkdir()

    def tearDown(self):
        self._temporary.cleanup()

    def test_free_dats_are_read_in_place(self):
        self.assertEqual([], dat_snapshot.held_for_writing(self.dat, NAMES))
        with dat_snapshot.readable_dats(self.dat, NAMES, self.work) as readable:
            self.assertEqual(self.dat, readable)
        self.assertFalse((self.work / dat_snapshot.SNAPSHOT_DIRECTORY).exists())

    def test_a_held_dat_is_read_from_a_private_copy(self):
        held = self.dat / "client_cell_1.dat"
        with held_like_acclient(held):
            self.assertEqual(["client_cell_1.dat"],
                             dat_snapshot.held_for_writing(self.dat, [*NAMES, "client_highres.dat"]))
            with dat_snapshot.readable_dats(self.dat, [*NAMES, "client_highres.dat"],
                                            self.work) as readable:
                self.assertNotEqual(self.dat, readable)
                for name in NAMES:
                    self.assertEqual((self.dat / name).read_bytes(), (readable / name).read_bytes())
                # The copy opens the way the export's reader opens it, while the client still runs.
                self.assertEqual([], dat_snapshot.held_for_writing(readable, NAMES))
                self.assertFalse((readable / "client_highres.dat").exists())
            self.assertFalse(readable.exists(), "the copy is removed afterwards")

    def test_a_dat_that_keeps_changing_fails_after_the_retries(self):
        stamps = iter(range(1000))
        with held_like_acclient(self.dat / "client_portal.dat"), \
                mock.patch.object(dat_snapshot, "_stamp", side_effect=lambda path: next(stamps)):
            with self.assertRaisesRegex(OSError, "kept changing"):
                with dat_snapshot.readable_dats(self.dat, NAMES, self.work):
                    pass
        self.assertFalse((self.work / dat_snapshot.SNAPSHOT_DIRECTORY).exists())

    def test_not_enough_room_for_the_copy_says_so(self):
        full = mock.Mock(free=0)
        with held_like_acclient(self.dat / "client_portal.dat"), \
                mock.patch.object(dat_snapshot.shutil, "disk_usage", return_value=full):
            with self.assertRaisesRegex(OSError, "Close Asheron's Call or free some space"):
                with dat_snapshot.readable_dats(self.dat, NAMES, self.work):
                    pass


if __name__ == "__main__":
    unittest.main()
