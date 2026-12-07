import json
import pathlib
import tempfile
import unittest

from tools.rendition import inventory


class RenditionTechnicalInventoryTests(unittest.TestCase):
    def test_inventory_is_deterministic_and_expands_compact_skeletal_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            (root / "manifests").mkdir()
            (root / "manifests" / "setup_meshes.json").write_text(
                json.dumps({"0x02000001": "/Game/A.A"}), encoding="ascii"
            )
            (root / "manifests" / "setup_skeletal.json").write_text(
                json.dumps({
                    "path_mode": "setup_skeletal_suffix",
                    "assets": {
                        "0x02000001": {
                            "mesh": "",
                            "anims": {"0x10000003": "10000003"},
                            "raw_anims": {"0x03000001": "03000001"},
                            "transitions": {"0x1_0x2": "t"},
                            "default": "default",
                        }
                    },
                }), encoding="ascii"
            )
            first = inventory.build_inventory(root)
            second = inventory.build_inventory(root)
            self.assertEqual(first, second)
            self.assertEqual(first["summary"]["file_count"], 2)
            self.assertEqual(first["summary"]["logical_payload_rows"], 6)
            skeletal = next(
                row for row in first["files"] if row["path"].endswith("setup_skeletal.json")
            )
            self.assertEqual(skeletal["logical_payload_rows"], 5)
            self.assertEqual(skeletal["runtime_owners"], ["UAcAssetLibrary"])

    def test_duplicate_json_members_fail_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "bad.json"
            path.write_text('{"x": 1, "x": 2}', encoding="ascii")
            with self.assertRaisesRegex(inventory.InventoryError, "duplicate"):
                inventory.build_inventory(path.parent)

    def test_report_bytes_are_ascii_sorted_and_newline_terminated(self):
        report = {
            "schema": inventory.REPORT_SCHEMA,
            "files": [],
            "summary": {},
            "source_corpus_id": "00" * 32,
        }
        encoded = inventory.canonical_report_bytes(report)
        encoded.decode("ascii")
        self.assertTrue(encoded.endswith(b"\n"))
        self.assertLess(encoded.find(b'"files"'), encoded.find(b'"schema"'))


if __name__ == "__main__":
    unittest.main()
