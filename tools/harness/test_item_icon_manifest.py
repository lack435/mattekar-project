import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
import item_icon_manifest as iim  # noqa: E402


class ItemIconManifestTests(unittest.TestCase):
    def make_manifest(self, root):
        textures = root / "textures"
        textures.mkdir()
        (textures / "06000001.png").write_bytes(b"png")
        data = {
            "schema": "mattekar.datpipe.item-icons.v1",
            "declared_icon_count": 2,
            "exported_icon_count": 1,
            "failed_icon_count": 1,
            "failed_icons": ["0x06000002"],
            "icons": {"0x06000001": "textures/06000001.png"},
        }
        path = root / "item_icons.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        return path, data

    def test_manifest_resolves_assets_and_preserves_failures(self):
        with tempfile.TemporaryDirectory() as directory:
            path, _ = self.make_manifest(Path(directory))
            entries, failures = iim.load_item_icon_manifest(path)
            self.assertEqual(entries[0][0], "0x06000001")
            self.assertEqual(failures, ("0x06000002",))

    def test_manifest_rejects_count_and_path_corruption(self):
        with tempfile.TemporaryDirectory() as directory:
            path, data = self.make_manifest(Path(directory))
            for mutate in (
                lambda value: value.update(declared_icon_count=3),
                lambda value: value["icons"].update({"0x06000001": "../escape.png"}),
                lambda value: value.update(failed_icons=["bad"]),
            ):
                candidate = json.loads(json.dumps(data))
                mutate(candidate)
                path.write_text(json.dumps(candidate), encoding="utf-8")
                with self.assertRaises(ValueError):
                    iim.load_item_icon_manifest(path)

    def test_fixture_dids_are_required_when_certifying_import(self):
        with tempfile.TemporaryDirectory() as directory:
            path, _ = self.make_manifest(Path(directory))
            iim.load_item_icon_manifest(path, ["0x06000001"])
            with self.assertRaises(ValueError):
                iim.load_item_icon_manifest(path, ["0x06000002"])


if __name__ == "__main__":
    unittest.main()
