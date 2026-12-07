"""tools/build_engine.py: the engine checkout's own git config turns on core.fscache, which the
cross-review server's nested-repository probe needs (it ignores Git for Windows' system config)."""

import io
import subprocess
import tempfile
import unittest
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


if __name__ == "__main__":
    unittest.main()
