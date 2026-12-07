from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path


REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
import spell_icon_manifest as sim  # noqa: E402


class SpellIconManifestTests(unittest.TestCase):
    def write_manifest(self, root: Path, data: dict) -> Path:
        path = root / "spell_icons.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def valid_manifest(self) -> dict:
        return {
            "schema": sim.SCHEMA,
            "spell_count": 2,
            "supported_spell_count": 2,
            "unsupported_spell_count": 0,
            "unique_icon_count": 2,
            "failed_icon_count": 0,
            "failed_icons": [],
            "icons": {
                "0x060029C7": "textures/060029C7.png",
                "0x060029C2": "textures/060029C2.jpg",
            },
            "spells": {
                "0x00000031": "0x060029C7",
                "0x00000023": "0x060029C2",
            },
        }

    def test_valid_manifest_resolves_sorted_absolute_paths(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            textures = root / "textures"
            textures.mkdir()
            (textures / "060029C7.png").write_bytes(b"png")
            (textures / "060029C2.jpg").write_bytes(b"jpg")
            path = self.write_manifest(root, self.valid_manifest())

            resolved = sim.load_spell_icon_manifest(path)

            self.assertEqual([did for did, _ in resolved], ["0x060029C2", "0x060029C7"])
            self.assertTrue(all(Path(image).is_absolute() for _, image in resolved))

    def test_manifest_rejects_missing_or_mismatched_assets(self) -> None:
        mutations = [
            lambda data: data.update(
                failed_icon_count=1, failed_icons=["0x060029C7"]),
            lambda data: data["icons"].update(
                {"0x060029C7": "textures/06000001.png"}),
            lambda data: data["icons"].update(
                {"0x060029C7": "../060029C7.png"}),
            lambda data: data.update(unsupported_spell_count=1),
            lambda data: data.update(supported_spell_count=1),
            lambda data: data["spells"].update(
                {"0x00000031": "0x06000001"}),
            lambda data: data["icons"].update(
                {"0x060029C7": "textures/060029c7.png"}),
        ]
        for mutate in mutations:
            with self.subTest(mutation=mutate), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                (root / "textures").mkdir()
                (root / "textures" / "06000001.png").write_bytes(b"png")
                (root / "textures" / "060029C7.png").write_bytes(b"png")
                (root / "textures" / "060029C2.jpg").write_bytes(b"jpg")
                (root / "060029C7.png").write_bytes(b"png")
                data = self.valid_manifest()
                mutate(data)
                path = self.write_manifest(root, data)
                with self.assertRaises(ValueError):
                    sim.load_spell_icon_manifest(path)

    def test_manifest_requires_complete_spell_dictionary(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            textures = root / "textures"
            textures.mkdir()
            (textures / "060029C7.png").write_bytes(b"png")
            (textures / "060029C2.jpg").write_bytes(b"jpg")
            data = self.valid_manifest()
            del data["spells"]["0x00000023"]
            path = self.write_manifest(root, data)
            with self.assertRaises(ValueError):
                sim.load_spell_icon_manifest(path)


if __name__ == "__main__":
    unittest.main()
