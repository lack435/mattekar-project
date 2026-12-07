"""The nightly promotes the client-host binaries only as a complete set."""

import contextlib
import io
import os
import tempfile
import unittest
import xml.etree.ElementTree as ElementTree
from pathlib import Path
from unittest import mock

from tools import _provision
from tools import make_product_bundle
from tools import setup_and_refresh as nightly

REPO = Path(__file__).resolve().parents[2]
BINARIES = tuple(binary for _project, binary in nightly.HOST_BUILDS)


def _fake_msbuild(fail_on=None, names=None):
    """A run_step stand-in that 'builds' a project by writing its binary (and symbols) into the
    OutDir. `names` maps a project to the binary it writes; by default the one HOST_BUILDS
    expects, which is the project's TargetName."""
    names = names or {os.path.splitext(project)[0]: binary for project, binary in nightly.HOST_BUILDS}

    def run_step(label, cmd, cwd=None, env=None, **_kwargs):
        name = label.split()[-1]
        if name == fail_on:
            return 1
        out_dir = next(arg.split("=", 1)[1] for arg in cmd if arg.startswith("/p:OutDir="))
        os.makedirs(out_dir, exist_ok=True)
        binary = names[name]
        Path(out_dir, binary).write_text("new", encoding="ascii")
        Path(out_dir, os.path.splitext(binary)[0] + ".pdb").write_text("new", encoding="ascii")
        return 0
    return run_step


class HostBinaryPromotionTests(unittest.TestCase):
    def _release(self, root: Path) -> Path:
        release = root / "bridge" / "Release"
        release.mkdir(parents=True)
        for binary in BINARIES:
            (release / binary).write_text("old", encoding="ascii")
        return release

    def _build(self, root: Path, fail_on=None, names=None) -> bool:
        with mock.patch.object(nightly, "REPO", str(root)), \
                mock.patch.object(nightly, "run_step", _fake_msbuild(fail_on, names)), \
                contextlib.redirect_stdout(io.StringIO()):
            return nightly.build_host_binaries("msbuild")

    def _contents(self, release: Path) -> set:
        return {(release / name).read_text(encoding="ascii") for name in BINARIES}

    def test_a_failed_build_keeps_the_previous_set_together(self):
        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            self.assertFalse(self._build(Path(temporary), fail_on="achost"))
            self.assertEqual(self._contents(release), {"old"})

    def test_a_copy_that_fails_partway_restores_the_previous_set(self):
        """A binary in use (the host here) must not leave the earlier copies promoted."""
        real_copy = nightly.shutil.copy2

        def copy2(source, target, *args, **kwargs):
            if "host-staging" in str(source) and str(target).endswith("MattekarHost.exe"):
                raise PermissionError("in use")
            return real_copy(source, target, *args, **kwargs)

        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            with mock.patch.object(nightly.shutil, "copy2", copy2):
                self.assertFalse(self._build(Path(temporary)))
            self.assertEqual(self._contents(release), {"old"})
            self.assertEqual(sorted(path.name for path in release.iterdir() if path.is_file()),
                             sorted(BINARIES))

    def test_a_failed_backup_leaves_the_original_untouched(self):
        """A backup copy that fails partway is not restored over the binary it was copying."""
        real_copy = nightly.shutil.copy2

        def copy2(source, target, *args, **kwargs):
            if str(target).endswith("acinject.exe.previous"):
                Path(target).write_text("partial", encoding="ascii")
                raise OSError("disk full")
            return real_copy(source, target, *args, **kwargs)

        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            with mock.patch.object(nightly.shutil, "copy2", copy2):
                self.assertFalse(self._build(Path(temporary)))
            self.assertEqual((release / "acinject.exe").read_text(encoding="ascii"), "old")
            self.assertFalse((release / "acinject.exe.previous").exists())

    def test_a_complete_build_promotes_the_whole_set_with_its_symbols(self):
        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            self.assertTrue(self._build(Path(temporary)))
            self.assertEqual(self._contents(release), {"new"})
            self.assertEqual((release / "MattekarHost.pdb").read_text(encoding="ascii"), "new")

    def test_a_build_that_writes_another_name_is_a_failure_not_a_skip(self):
        """#1751: achost.vcxproj's output was renamed to MattekarHost.exe. A build whose binary
        is not the one named here must not pass while the previous host stays in place."""
        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            by_project_name = {"acbridge": "acbridge.dll", "acinject": "acinject.exe",
                               "achost": "achost.exe"}
            self.assertFalse(self._build(Path(temporary), names=by_project_name))
            self.assertEqual(self._contents(release), {"old"})
            self.assertFalse((release / "achost.exe").exists())

    def test_a_stale_staged_binary_does_not_pass_for_this_build(self):
        """The staging folder outlives a run: an earlier run's MattekarHost.exe left there must
        not be promoted when this build writes something else."""
        with tempfile.TemporaryDirectory() as temporary:
            release = self._release(Path(temporary))
            staging = release / "host-staging"
            staging.mkdir()
            (staging / "MattekarHost.exe").write_text("stale", encoding="ascii")
            by_project_name = {"acbridge": "acbridge.dll", "acinject": "acinject.exe",
                               "achost": "achost.exe"}
            self.assertFalse(self._build(Path(temporary), names=by_project_name))
            self.assertEqual(self._contents(release), {"old"})


def _target_name(project: str) -> str:
    """What msbuild names a bridge project's binary: its <TargetName>, else the project's name."""
    root = ElementTree.parse(REPO / "bridge" / project).getroot()
    names = {element.text for element in root.iter() if element.tag.endswith("}TargetName")}
    if len(names) > 1:
        raise AssertionError(f"{project} sets more than one TargetName: {sorted(names)}")
    return names.pop() if names else os.path.splitext(project)[0]


class HostBinaryNameMirrorTests(unittest.TestCase):
    """The binary names the builds copy are hand-kept beside each project's TargetName."""

    def test_each_binary_is_named_by_its_projects_target_name(self):
        for project, binary in (*_provision.HOST_BINARIES, make_product_bundle.FRONT_DOOR_PROJECT):
            with self.subTest(project=project):
                self.assertEqual(os.path.splitext(binary)[0], _target_name(project))


if __name__ == "__main__":
    unittest.main()
