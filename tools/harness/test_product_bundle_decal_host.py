"""The player bundle carries the Decal plugin host where the packaged game looks for it (#5875)."""

import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools import make_product_bundle


class DecalHostCopyTests(unittest.TestCase):
    def _build_output(self, repo: Path, names) -> None:
        for name in names:
            path = repo / make_product_bundle.DECAL_HOST_OUTPUT / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(name, encoding="ascii")

    def test_the_runtime_files_land_in_the_game_folder(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary, "repo")
            game = Path(temporary, "bundle", "game")
            # The build leaves its objects and test plugin beside the runtime files.
            self._build_output(repo, (*make_product_bundle.DECAL_HOST_FILES, "core-sources.rsp",
                                      "MessageObserver.dll"))
            make_product_bundle._copy_decal_host(str(repo), str(game))
            host = game / make_product_bundle.DECAL_HOST_DIR
            shipped = sorted(str(path.relative_to(host)) for path in host.rglob("*") if path.is_file())
            self.assertEqual(shipped, sorted(make_product_bundle.DECAL_HOST_FILES))
            self.assertEqual((host / "compat" / "Decal.dll").read_text(encoding="ascii"),
                             os.path.join("compat", "Decal.dll"))
            self.assertTrue((host / "MattekarPluginsWine.exe").is_file())
            self.assertTrue((host / "MattekarPluginsWine.exe.config").is_file())

    def test_a_build_missing_a_runtime_file_stops_the_bundle(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary, "repo")
            self._build_output(repo, make_product_bundle.DECAL_HOST_FILES[:-1])
            with mock.patch.object(make_product_bundle.p, "die", side_effect=SystemExit) as die:
                with self.assertRaises(SystemExit):
                    make_product_bundle._copy_decal_host(str(repo), str(Path(temporary, "game")))
            self.assertIn("Decal.dll", die.call_args.args[0])


@unittest.skipUnless(os.name == "nt", "Windows sharing modes")
class HeldOutputTests(unittest.TestCase):
    """#7306: another checkout's native session held MessageObserver.dll, and the build failed
    with CS0016. A held image is renamed aside so the build can write a fresh one."""

    @staticmethod
    def _hold(path: Path):
        """Open the file as a loaded image is: readable and renamable, never writable."""
        import ctypes
        from ctypes import wintypes
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.CreateFileW.restype = wintypes.HANDLE
        kernel32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                                         wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        generic_read, share_read, share_delete, open_existing = 0x80000000, 0x1, 0x4, 3
        handle = kernel32.CreateFileW(str(path), generic_read, share_read | share_delete, None,
                                      open_existing, 0, None)
        if handle in (None, wintypes.HANDLE(-1).value):
            raise OSError(ctypes.get_last_error(), "CreateFileW failed")
        return lambda: kernel32.CloseHandle(wintypes.HANDLE(handle))

    def test_a_held_image_is_set_aside_and_freed_copies_are_removed(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary)
            (output / "compat").mkdir()
            held = output / "MessageObserver.dll"
            free = output / "compat" / "Inject.dll"
            stale = output / f"Old.dll{make_product_bundle.HELD_MARK}1"
            for path in (held, free, stale, output / "notes.rsp"):
                path.write_bytes(b"MZ")
            release = self._hold(held)
            try:
                make_product_bundle._set_aside_held_outputs(str(output))
                self.assertFalse(held.exists())
                aside = [path.name for path in output.iterdir()
                         if path.name.startswith(f"MessageObserver.dll{make_product_bundle.HELD_MARK}")]
                self.assertEqual(len(aside), 1)
            finally:
                release()
            self.assertTrue(free.exists())  # not held: the build overwrites it in place
            self.assertFalse(stale.exists())
            make_product_bundle._set_aside_held_outputs(str(output))
            self.assertFalse((output / aside[0]).exists())  # freed, so the next build removes it


if __name__ == "__main__":
    unittest.main()
