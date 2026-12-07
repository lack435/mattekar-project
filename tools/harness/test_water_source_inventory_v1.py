import copy
import json
import pathlib
import tempfile
import unittest

from tools.water import inventory_v1


ROOT = pathlib.Path(__file__).resolve().parents[2]
REPORT_PATH = ROOT / "tests" / "water" / "p0" / "source_inventory_v1.json"


class WaterSourceInventoryV1Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = REPORT_PATH.read_bytes()
        cls.report = inventory_v1.validate_bytes(cls.data)

    @staticmethod
    def encode(report):
        return (json.dumps(
            report, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
        ) + "\n").encode("ascii")

    def test_committed_inventory_passes_the_validator(self):
        # setUpClass ran inventory_v1.validate_bytes on it; the tests below tamper with copies.
        self.assertEqual(self.report["schema"], inventory_v1.REPORT_SCHEMA)

    def test_managed_water_identity_cannot_expand_silently(self):
        changed = copy.deepcopy(self.report)
        changed["exterior"]["terrain_type_counts"][17]["classification"] = "OrdinaryWater"
        with self.assertRaisesRegex(inventory_v1.InventoryError, "evidence boundary"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_component_denominator_tamper_is_rejected(self):
        changed = copy.deepcopy(self.report)
        changed["exterior"]["components"][0]["sample_count"] += 1
        with self.assertRaisesRegex(inventory_v1.InventoryError, "component edge counts"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_component_seed_must_stay_inside_bounds(self):
        changed = copy.deepcopy(self.report)
        changed["exterior"]["components"][0]["seed_x"] = 0
        with self.assertRaisesRegex(inventory_v1.InventoryError, "seed_x"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_surface_catalog_stays_unknown_until_registry(self):
        changed = copy.deepcopy(self.report)
        fields = changed["interior"]["surface_catalog_fields"]
        changed["interior"]["surface_catalog_rows"][0][
            fields.index("classification")
        ] = "OrdinaryWater"
        with self.assertRaisesRegex(inventory_v1.InventoryError, "registry classification"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_source_record_tamper_is_rejected(self):
        changed = copy.deepcopy(self.report)
        changed["source_basis"]["record_sets"][0]["payload_bytes"] += 1
        with self.assertRaisesRegex(inventory_v1.InventoryError, "source identity"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_source_parser_must_consume_every_record(self):
        changed = copy.deepcopy(self.report)
        changed["source_basis"]["record_sets"][0]["unconsumed_bytes"] = 1
        with self.assertRaisesRegex(inventory_v1.InventoryError, "unconsumed"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_whole_report_metric_tamper_is_rejected(self):
        changed = copy.deepcopy(self.report)
        changed["interior"]["shape_surface_variant_count"] += 1
        with self.assertRaisesRegex(inventory_v1.InventoryError, "whole-report identity"):
            inventory_v1.validate_bytes(self.encode(changed))

    def test_shared_synthetic_source_identity_vector(self):
        rows = [
            {
                "domain": "cell-landblock",
                "record_count": 2,
                "payload_bytes": 20,
                "sha256": bytes.fromhex("aa" * 32),
                "unconsumed_bytes": 0,
            },
            {
                "domain": "portal-region",
                "record_count": 1,
                "payload_bytes": 10,
                "sha256": bytes.fromhex("bb" * 32),
                "unconsumed_bytes": 0,
            },
        ]
        self.assertEqual(
            inventory_v1.source_identity(rows),
            "673c9c63dba3184e3cd1059a36dbc5484de2570dc30cbc323f1e462080106fb4",
        )

    def test_generated_comparison_is_byte_exact(self):
        with tempfile.TemporaryDirectory() as temporary:
            generated = pathlib.Path(temporary) / "source_inventory_v1.json"
            generated.write_bytes(self.data)
            inventory_v1.compare_paths(REPORT_PATH, generated)
            generated.write_bytes(self.data + b"\n")
            with self.assertRaises(inventory_v1.InventoryError):
                inventory_v1.compare_paths(REPORT_PATH, generated)

    def test_evidence_gap_cannot_be_removed(self):
        changed = copy.deepcopy(self.report)
        changed["unresolved_evidence"].pop()
        with self.assertRaisesRegex(inventory_v1.InventoryError, "evidence gap"):
            inventory_v1.validate_bytes(self.encode(changed))


if __name__ == "__main__":
    unittest.main()
