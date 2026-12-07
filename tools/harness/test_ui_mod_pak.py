"""tools/ui_mod_pak.py install: a cooked mod lands in a mods folder, enabled and stamped.

The cook itself is a UAT run (proven by hand against packaged builds, ADR 0050); these cover
the install step on a fake staged tree.
"""

import json
import pathlib
import shutil
import sys
import tempfile
import unittest
import zipfile
from unittest import mock


REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import ui_mod_pak  # noqa: E402


class InstallTests(unittest.TestCase):
    def setUp(self) -> None:
        self.root = pathlib.Path(tempfile.mkdtemp(prefix="ui_mod_pak_"))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.plugin = self.root / "src" / "MyMod" / "MyMod.uplugin"
        self.plugin.parent.mkdir(parents=True)
        self.plugin.write_text(json.dumps(
            {"FileVersion": 3, "EnabledByDefault": False, "CanContainContent": True}),
            encoding="utf-8")
        self.game = self.root / "game"
        (self.game / "Mattekar" / "Binaries").mkdir(parents=True)
        self.mods = ui_mod_pak.mods_folder(None, self.game)

    def install(self) -> pathlib.Path:
        return ui_mod_pak.install(self.plugin, self.mods, "5.8.3")

    def stage(self, *names: str) -> None:
        paks = ui_mod_pak.staged_mod(self.plugin) / "Content" / "Paks" / "Windows"
        paks.mkdir(parents=True, exist_ok=True)
        for name in names:
            (paks / name).write_bytes(name.encode())

    def test_installs_containers_config_and_an_enabled_stamped_descriptor(self) -> None:
        self.stage("MyModMattekar-Windows.pak", "MyModMattekar-Windows.utoc",
                   "MyModMattekar-Windows.ucas")
        config = self.plugin.parent / "Config" / "DefaultMyMod.ini"
        config.parent.mkdir()
        config.write_text("[UiMod]\n+WidgetClasses=/MyMod/W.W_C\n", encoding="utf-8")
        target = self.install()
        self.assertEqual(target, self.game / "Mattekar" / "Mods" / "MyMod")
        paks = target / "Content" / "Paks" / "Windows"
        self.assertEqual(sorted(p.name for p in paks.iterdir()),
                         ["MyModMattekar-Windows.pak", "MyModMattekar-Windows.ucas",
                          "MyModMattekar-Windows.utoc"])
        descriptor = json.loads((target / "MyMod.uplugin").read_text(encoding="utf-8"))
        self.assertTrue(descriptor["EnabledByDefault"])
        self.assertTrue(descriptor["CanContainContent"])
        self.assertEqual(descriptor["EngineVersion"], "5.8.3")
        # The declaration is loose: the game reads it before the mod's paks mount.
        self.assertEqual((target / "Config" / "DefaultMyMod.ini").read_text(encoding="utf-8"),
                         config.read_text(encoding="utf-8"))

    def test_root_installs_into_its_mods_folder(self) -> None:
        self.stage("MyModMattekar-Windows.utoc")
        root = self.root / "LocalAppData" / "Mattekar"
        root.mkdir(parents=True)
        target = ui_mod_pak.install(self.plugin, ui_mod_pak.mods_folder(root, None), "5.8.3")
        self.assertEqual(target, root / "Mods" / "MyMod")
        self.assertEqual(sorted(p.name for p in root.iterdir()), ["Mods"])

    def test_reinstall_replaces_the_previous_install(self) -> None:
        self.stage("MyModMattekar-Windows.utoc", "Stale-Windows.utoc")
        self.install()
        stale = ui_mod_pak.staged_mod(self.plugin) / "Content" / "Paks" / "Windows" / \
            "Stale-Windows.utoc"
        stale.unlink()
        target = self.install()
        self.assertFalse((target / "Content" / "Paks" / "Windows" / "Stale-Windows.utoc")
                         .exists())

    def test_failed_copy_keeps_the_previous_install(self) -> None:
        self.stage("MyModMattekar-Windows.utoc")
        target = self.install()
        real_copytree = shutil.copytree

        def copy_then_fail(source, destination, *args, **kwargs):
            real_copytree(source, destination, *args, **kwargs)
            raise OSError("disk full")

        with mock.patch.object(ui_mod_pak.shutil, "copytree", copy_then_fail):
            with self.assertRaises(OSError):
                self.install()
        self.assertTrue((target / "Content" / "Paks" / "Windows" /
                         "MyModMattekar-Windows.utoc").is_file())
        # Nothing besides the install itself is left where the game discovers plugins.
        self.assertEqual([p.name for p in (self.game / "Mattekar" / "Mods").iterdir()],
                         ["MyMod"])
        self.assertEqual(list((self.game / "Mattekar").rglob("*.incoming")), [])

    def test_restores_an_install_an_interrupted_swap_set_aside(self) -> None:
        self.stage("MyModMattekar-Windows.utoc")
        target = self.install()
        aside = self.game / "Mattekar" / "ModInstall" / "MyMod.previous"
        aside.parent.mkdir()
        target.rename(aside)
        with mock.patch.object(ui_mod_pak.shutil, "copytree",
                               mock.Mock(side_effect=OSError("disk full"))):
            with self.assertRaises(OSError):
                self.install()
        self.assertTrue((target / "MyMod.uplugin").is_file())
        self.assertFalse(aside.exists())

    def test_refuses_without_a_cook(self) -> None:
        with self.assertRaises(FileNotFoundError):
            self.install()
        self.assertFalse((self.game / "Mattekar" / "Mods").exists())

    def test_refuses_a_folder_that_is_not_a_packaged_game_or_root(self) -> None:
        with self.assertRaises(FileNotFoundError):
            ui_mod_pak.mods_folder(None, self.root / "not-a-game")
        with self.assertRaises(FileNotFoundError):
            ui_mod_pak.mods_folder(self.root / "no-such-root", None)

    def test_engine_version_reads_the_engine_build_version(self) -> None:
        # CI has no engine tree, so this gives a fake checkout its own engine/.
        build = self.root / "repo" / "engine" / "Engine" / "Build" / "Build.version"
        build.parent.mkdir(parents=True)
        build.write_text(json.dumps({"MajorVersion": 5, "MinorVersion": 8, "PatchVersion": 3,
                                     "Changelist": 0, "BranchName": "UE5"}), encoding="utf-8")
        self.assertEqual(ui_mod_pak.engine_version(self.root / "repo"), "5.8.3")


class KitTests(unittest.TestCase):
    """cook --kit unpacks the kit a release publishes (round trip with the bundle's writer)."""

    def setUp(self) -> None:
        self.root = pathlib.Path(tempfile.mkdtemp(prefix="ui_mod_kit_"))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.repo = self.root / "repo"
        build = self.repo / "engine" / "Engine" / "Build" / "Build.version"
        build.parent.mkdir(parents=True)
        build.write_text(json.dumps({"MajorVersion": 5, "MinorVersion": 8, "PatchVersion": 3}),
                         encoding="utf-8")
        self.release_data = self.root / "release" / "Windows"
        (self.release_data / "Metadata").mkdir(parents=True)
        (self.release_data / "AssetRegistry.bin").write_bytes(b"registry")
        (self.release_data / "Metadata" / "DevelopmentAssetRegistry.bin").write_bytes(b"dev")

    def kit(self, engine: str = "5.8.3") -> pathlib.Path:
        from tools import make_product_bundle
        out = self.root / f"modkit-{engine}.zip"
        make_product_bundle.write_mod_kit(str(self.release_data), engine, "abc", str(out))
        return out

    def test_a_kit_becomes_release_data_a_cook_is_based_on(self) -> None:
        release = ui_mod_pak.unpack_kit(self.kit(), self.repo)
        self.assertRegex(release, r"^Kit-[0-9a-f]{12}$")
        data = self.repo / "ue" / "Releases" / release / "Windows"
        self.assertEqual((data / "AssetRegistry.bin").read_bytes(), b"registry")
        self.assertEqual((data / "Metadata" / "DevelopmentAssetRegistry.bin").read_bytes(), b"dev")
        self.assertIn(f"-BasedOnReleaseVersion={release}",
                      ui_mod_pak.cook_arguments(self.root / "M.uplugin", release, "Development"))

    def test_a_kit_from_another_engine_is_refused(self) -> None:
        with self.assertRaisesRegex(ValueError, "engine 5.7.4"):
            ui_mod_pak.unpack_kit(self.kit("5.7.4"), self.repo)
        self.assertFalse((self.repo / "ue" / "Releases").exists())

    def test_only_the_kit_format_is_unpacked(self) -> None:
        plain = self.root / "plain.zip"
        with zipfile.ZipFile(plain, "w") as archive:
            archive.writestr("readme.txt", "not a kit")
        with self.assertRaises(KeyError):
            ui_mod_pak.unpack_kit(plain, self.repo)
        sneaky = self.root / "sneaky.zip"
        with zipfile.ZipFile(self.kit()) as source, zipfile.ZipFile(sneaky, "w") as archive:
            for name in source.namelist():
                archive.writestr(name, source.read(name))
            archive.writestr("../../outside.txt", "escape")
        release = ui_mod_pak.unpack_kit(sneaky, self.repo)
        written = sorted(p.relative_to(self.repo).as_posix() for p in self.repo.rglob("*")
                         if p.is_file() and "Releases" in p.parts)
        self.assertEqual(written, [f"ue/Releases/{release}/Windows/AssetRegistry.bin",
                                   f"ue/Releases/{release}/Windows/Metadata/DevelopmentAssetRegistry.bin"])
        self.assertFalse((self.root / "outside.txt").exists())


if __name__ == "__main__":
    unittest.main()
