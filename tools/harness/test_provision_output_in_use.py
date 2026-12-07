"""_provision.output_in_use: only a loaded image blocks a rebuild."""

import ctypes
import os
import shutil
import stat
import sys
import tempfile
import unittest

from tools import _provision as p


@unittest.skipUnless(os.name == "nt", "Windows image-section semantics")
class OutputInUseTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="output-in-use-")
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)

    def test_a_loaded_dll_is_in_use_and_an_idle_copy_is_not(self):
        # Any DLL the running interpreter can load will do: copy it so the test owns the file.
        source = os.path.join(os.path.dirname(sys.executable), "python3.dll")
        if not os.path.isfile(source):
            self.skipTest("no python3.dll beside the interpreter")
        dll = os.path.join(self.dir, "probe.dll")
        shutil.copyfile(source, dll)
        self.assertFalse(p.output_in_use(dll))
        handle = ctypes.WinDLL(dll)
        try:
            self.assertTrue(p.output_in_use(dll, attempts=1))
        finally:
            ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(handle._handle))

    def test_read_only_and_missing_files_are_left_to_the_build(self):
        path = os.path.join(self.dir, "readonly.dll")
        with open(path, "wb") as f:
            f.write(b"x")
        os.chmod(path, stat.S_IREAD)
        self.addCleanup(os.chmod, path, stat.S_IWRITE)
        self.assertFalse(p.output_in_use(path))
        self.assertFalse(p.output_in_use(os.path.join(self.dir, "missing.dll")))


if __name__ == "__main__":
    unittest.main()
