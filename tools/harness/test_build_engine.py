"""tools/build_engine.py: the engine checkout's own git config turns on core.fscache, which the
cross-review server's nested-repository probe needs (it ignores Git for Windows' system config)."""

import io
import os
import subprocess
import tempfile
import unittest
import uuid
from pathlib import Path
from unittest import mock

from tools import build_engine


class ConfigureEngineGitTest(unittest.TestCase):
    def test_an_engine_clone_gets_fscache_in_its_own_config(self):
        with tempfile.TemporaryDirectory() as engine, mock.patch.object(build_engine.p, "ENGINE", engine), \
                mock.patch("sys.stdout", new=io.StringIO()):
            subprocess.run(["git", "init", "-q", engine], check=True, stdin=subprocess.DEVNULL)
            build_engine.configure_engine_git()
            build_engine.configure_engine_git()  # a setup re-run is a no-op
            value = subprocess.run(["git", "-C", engine, "config", "--local", "--get", "core.fscache"],
                                   capture_output=True, text=True, stdin=subprocess.DEVNULL)
        self.assertEqual(value.stdout.strip(), "true")

    def test_no_engine_clone_is_left_alone(self):
        with tempfile.TemporaryDirectory() as folder:
            engine = Path(folder) / "engine"
            with mock.patch.object(build_engine.p, "ENGINE", str(engine)), \
                    mock.patch.object(build_engine.p, "run") as run:
                build_engine.configure_engine_git()
        run.assert_not_called()


@unittest.skipUnless(os.name == "nt", "the registry is Windows only")
class RegisterEngineTest(unittest.TestCase):
    def test_the_engine_is_listed_once_and_no_program_asks_about_it(self):
        import winreg

        key = rf"Software\MattekarTest-{uuid.uuid4()}"

        def entries():
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key) as opened:
                return [winreg.EnumValue(opened, index)[:2] for index in range(winreg.QueryInfoKey(opened)[1])]

        self.addCleanup(winreg.DeleteKey, winreg.HKEY_CURRENT_USER, key)
        with mock.patch.object(build_engine, "ENGINE_BUILDS_KEY", key), \
                mock.patch.object(build_engine.p, "ENGINE", r"C:\Some\engine"), \
                mock.patch.object(build_engine.p, "run") as run, \
                mock.patch("sys.stdout", new=io.StringIO()):
            build_engine.register_engine()
            registered = entries()
            with mock.patch.object(build_engine.p, "ENGINE", r"c:\some\ENGINE"):
                build_engine.register_engine()  # the same folder, spelled another way
        self.assertEqual([path for _, path in registered], ["C:/Some/engine"])
        self.assertRegex(registered[0][0], r"^\{[0-9A-F-]{36}\}$")
        self.assertEqual(entries(), registered)
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
