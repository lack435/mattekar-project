"""Third-party notices in the player bundle (#1806, tools/third_party_notices.py): what ships must
be claimed, and every shipped component's licence travels with it."""

import json
import tempfile
import unittest
from pathlib import Path

from tools import third_party_notices as notices


def manifest(**extra) -> dict:
    return {
        "schema": notices.SCHEMA,
        "components": [
            {"id": "mattekar", "own": True, "name": "Mattekar", "shipped": ["game/acbridge.dll"]},
            {"id": "hooker", "name": "Hooker", "by": "Someone", "use": "Hooks things", "licence": "BSD",
             "shipped": ["game/acbridge.dll"], "required": True, "notices": ["repo:third/hooker.txt"],
             "statement": ["Engine{registered} 1998 {dash} {year}"]},
            {"id": "vendor", "name": "Vendor SDK", "by": "Vendor", "use": "Frames", "licence": "Vendor",
             "shipped": ["game/plugins/vendor/*.dll"], "notices": ["repo:third/vendor.txt"]},
            {"id": "runtime", "name": "Runtime", "by": "Runtime Co", "use": "Runs setup", "licence": "MIT",
             "shipped": ["wizard/*.exe"], "packages": ["Some.Package"],
             "notices": ["bundle:wizard/licenses/runtime"]},
        ],
        "engine_modules": [
            {"module": "zlib", "library": "zlib 1.3", "licence": "zlib", "files": ["zlib_License.txt"],
             "none_reason": None, "shipped": ["game/engine/zlib.dll"]},
            {"module": "WindowsSdk", "library": "Windows SDK", "licence": "-", "files": [],
             "none_reason": "platform-sdk"},
        ],
        **extra,
    }


class ThirdPartyNoticesTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        root = Path(self._tmp.name)
        self.repo, self.engine, self.bundle = root / "repo", root / "engine", root / "bundle"
        self.write(self.repo / "third" / "hooker.txt", "hooker licence")
        self.write(self.repo / "third" / "vendor.txt", "vendor licence")
        self.write(self.engine / notices.ENGINE_LICENCE_DIR / "zlib_License.txt", "zlib licence")
        for name in ("game/acbridge.dll", "game/engine/zlib.dll", "wizard/MattekarSetup.exe",
                     "wizard/licenses/runtime/LICENSE.TXT"):
            self.write(self.bundle / name, "x")

    def tearDown(self):
        self._tmp.cleanup()

    @staticmethod
    def write(path: Path, text: str) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="ascii")

    def run_write(self, data=None, packages=("Some.Package",), modules=("zlib", "WindowsSdk")):
        return notices.write(self.bundle, repo=self.repo, engine=self.engine, packages=list(packages),
                             engine_modules=list(modules), manifest=data or manifest(), year=2031)

    def test_shipped_components_carry_their_licences(self):
        shipped = self.run_write()
        self.assertEqual(shipped, ["hooker", "runtime"])   # own code and absent vendor not listed
        self.assertEqual((self.bundle / "licenses/hooker/hooker.txt").read_text(encoding="ascii"),
                         "hooker licence")
        self.assertTrue((self.bundle / "licenses/unreal-engine/zlib_License.txt").is_file())
        self.assertFalse((self.bundle / "licenses/vendor").exists())
        index = (self.bundle / notices.INDEX_NAME).read_text(encoding="utf-8")
        marks = notices.STATEMENT_MARKS
        self.assertIn(f"Engine{marks['registered']} 1998 {marks['dash']} 2031", index)
        self.assertIn("setup\\licenses\\runtime", index)   # wizard\ is setup\ once installed
        self.assertIn("zlib 1.3", index)
        self.assertNotIn("Vendor SDK", index)
        self.assertNotIn("Windows SDK", index)

    def test_an_optional_component_that_ships_needs_its_notice(self):
        self.write(self.bundle / "game/plugins/vendor/x/vendor.dll", "x")
        self.assertIn("vendor", self.run_write())
        (self.repo / "third" / "vendor.txt").unlink()
        with self.assertRaisesRegex(notices.NoticeError, "vendor ships, but its notice repo:third/vendor.txt"):
            self.run_write()

    def test_anything_unaccounted_for_is_refused(self):
        self.write(self.bundle / "game/mystery.dll", "x")
        with self.assertRaises(notices.NoticeError) as raised:
            self.run_write(packages=("Some.Package", "New.Package"), modules=("zlib", "WindowsSdk", "libnew"))
        message = str(raised.exception)
        self.assertIn("game/mystery.dll ships, but no component", message)
        self.assertIn("NuGet package New.Package", message)
        self.assertIn("engine module libnew", message)
        # Refused before anything is written.
        self.assertFalse((self.bundle / notices.INDEX_NAME).exists())
        self.assertFalse((self.bundle / notices.LICENCE_DIR).exists())

    def test_a_required_component_must_be_found(self):
        (self.bundle / "game/acbridge.dll").unlink()
        with self.assertRaisesRegex(notices.NoticeError, "hooker is required"):
            self.run_write()

    def test_only_packages_with_runtime_files_ship(self):
        assets = Path(self._tmp.name) / "project.assets.json"
        assets.write_text(json.dumps({"targets": {"net10.0-windows7.0/win-x64": {
            "Runtime.Lib/1.0.0": {"type": "package", "runtime": {"lib/net8.0/Runtime.Lib.dll": {}}},
            "Native.Lib/2.0.0": {"type": "package", "native": {"runtimes/win-x64/native/n.dll": {}}},
            "Build.Tool/3.0.0": {"type": "package", "build": {"build/Build.Tool.props": {}}},
            "Placeholder/4.0.0": {"type": "package", "runtime": {"lib/net8.0/_._": {}}},
            "ACE.Common/1.0.0": {"type": "project"},
        }}}), encoding="ascii")
        self.assertEqual(notices.datpipe_packages(assets), ["Native.Lib", "Runtime.Lib"])

    def test_the_game_credits_read_the_same_manifest(self):
        # The Credits page and the bundle's notices must never disagree about what ships.
        self.assertEqual(json.loads(notices.GAME_CREDITS.read_text(encoding="ascii")),
                         notices.load_manifest(),
                         f"copy {notices.MANIFEST} to {notices.GAME_CREDITS}")

    def test_the_manifest_loads_and_its_committed_notices_exist(self):
        data = notices.load_manifest()
        for component in data["components"]:
            for source in component.get("notices", []):
                kind, _, relative = source.partition(":")
                # The NVIDIA plugins are developer-supplied (gitignored); the bundle build checks them.
                if kind == "repo" and "third_party/NVIDIA/" not in relative:
                    self.assertTrue((notices.REPO / relative).is_file(), source)


if __name__ == "__main__":
    unittest.main()
