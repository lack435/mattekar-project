"""Windows' file compression for the large files of a prepared game data folder (#10448)."""

import os
import random
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import activation_v1 as activation
from tools.rendition import compact_files_v1 as compact


@unittest.skipUnless(os.name == "nt", "Windows' file compression")
class CompactFilesTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.path = self.root / compact.COMPACT_FILES[0]
        self.payload = random.Random(1).randbytes(1000) * 1000
        self.path.write_bytes(self.payload)
        os.utime(self.path, ns=(10**18, 10**18 + 700))
        if not compact._is_ntfs(self.root):
            self.skipTest("the temporary folder is not on NTFS")

    def assert_same_file(self):
        status = self.path.stat()
        self.assertEqual(self.path.read_bytes(), self.payload)
        self.assertEqual((status.st_size, status.st_mtime_ns), (len(self.payload), 10**18 + 700))
        self.assertEqual([path.name for path in self.root.iterdir() if path.name.endswith(".compact")], [])

    def test_compresses_an_installed_file_once_and_leaves_the_installed_name(self):
        installed = self.root / "installed.bin"
        os.link(self.path, installed)
        activation._seal(installed)
        self.assertEqual(compact.compact_files(self.root), 1)
        self.assert_same_file()
        self.assertLess(compact.bytes_on_disk(self.path), len(self.payload) / 2)
        self.assertEqual(installed.read_bytes(), self.payload)
        self.assertEqual(compact.compact_files(self.root), 0)

    def test_compresses_through_the_long_form_of_a_path(self):
        self.assertEqual(compact.compact_files(Path("\\\\?\\" + str(self.root))), 1)
        self.assert_same_file()

    def test_the_next_activation_keeps_it_compressed(self):
        compact.compact_files(self.root)
        self.assertTrue(activation._link_sealed(self.path, self.root / "set.bin"))
        self.assertLess(compact.bytes_on_disk(self.root / "set.bin"), len(self.payload) / 2)

    def test_a_file_that_cannot_be_compressed_stays(self):
        for failure in (OSError("no tool"), subprocess.CalledProcessError(1, "compact"), None):
            with self.subTest(failure=failure), mock.patch.object(compact.subprocess, "run", side_effect=failure):
                self.assertEqual(compact.compact_files(self.root), 0)
                self.assert_same_file()

    def test_a_copy_left_by_a_stopped_run_does_not_stop_the_next(self):
        left = self.path.with_name(self.path.name + compact.TEMPORARY_SUFFIX)
        left.write_bytes(b"half")
        activation._seal(left)
        self.assertEqual(compact.compact_files(self.root), 1)
        self.assert_same_file()

    def test_another_file_system_is_left_alone(self):
        with mock.patch.object(compact, "_is_ntfs", return_value=False):
            self.assertEqual(compact.compact_files(self.root), 0)
        self.assert_same_file()


if __name__ == "__main__":
    unittest.main()
