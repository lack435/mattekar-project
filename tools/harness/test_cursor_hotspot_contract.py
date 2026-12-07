#!/usr/bin/env python3
"""Offline ADR 0024 hotspot/catalog contract tests."""

from __future__ import annotations

import copy
import json
import unittest
from pathlib import Path

try:
    from . import cursor_hotspot_contract as hotspot
except ImportError:  # direct discovery
    import cursor_hotspot_contract as hotspot  # type: ignore[no-redef]


ROOT = Path(__file__).resolve().parents[2]


class CursorHotspotContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.catalog = json.loads(
            (ROOT / "tools/product_data/cursor-catalog-v1.json").read_text(
                encoding="ascii"))
        cls.oracle = json.loads(
            (ROOT / "tools/product_data/cursor-win32-fingerprints-v1.json").read_text(
                encoding="ascii"))

    def test_complete_oracle_matches_independent_catalog_hotspot_formula(self):
        fingerprints = hotspot.validate_win32_oracle(self.oracle, self.catalog)
        self.assertEqual(len(fingerprints), hotspot.EXPECTED_VARIANT_COUNT)
        self.assertEqual(set(fingerprints), set(hotspot.expected_hotspot_matrix(self.catalog)))

    def test_native_and_150_percent_windows_dpi_matrix_is_exhaustive(self):
        matrix = hotspot.native_and_150_dpi_matrix()
        self.assertEqual(len(matrix), 34)
        self.assertEqual(
            {key[0] for key in matrix},
            {mapping["key"] for mapping in self.catalog["mappings"]},
        )
        self.assertEqual({key[1] for key in matrix}, {96, 144})
        self.assertEqual({key[2] for key in matrix}, {100})
        self.assertEqual(tuple(matrix[("drag", 96, 100)]["hotspot"]), (16, 16))
        self.assertEqual(tuple(matrix[("drag", 144, 100)]["hotspot"]), (24, 24))
        self.assertEqual(tuple(matrix[("text", 96, 100)]["hotspot"]), (7, 11))
        self.assertEqual(tuple(matrix[("text", 144, 100)]["hotspot"]), (11, 17))

    def test_target_mode_cursors_click_at_their_centre(self):
        # Issue #2622: the target-mode crosshairs carried a (0, 0) hotspot, so a
        # healing kit's click landed at the icon's top-left corner.
        matrix = hotspot.native_and_150_dpi_matrix()
        for mapping, native, scaled in (("target_none", (14, 14), (21, 21)),
                                        ("target_compatible", (16, 16), (24, 24)),
                                        ("target_unavailable", (16, 16), (24, 24))):
            with self.subTest(mapping=mapping):
                self.assertEqual(tuple(matrix[(mapping, 96, 100)]["hotspot"]), native)
                self.assertEqual(tuple(matrix[(mapping, 144, 100)]["hotspot"]), scaled)
        self.assertEqual(tuple(matrix[("default_arrow", 96, 100)]["hotspot"]), (0, 0))

    def test_misplaced_hotspot_fails_closed(self):
        for key, role, point, size in (
                (("target_compatible", 96, 100), "TargetCompatible", (0, 0), (32, 32)),
                (("target_none", 192, 200), "TargetNone", (14, 14), (112, 112)),
                (("default_arrow", 96, 100), "Arrow", (7, 14), (15, 28))):
            with self.subTest(key=key):
                with self.assertRaisesRegex(RuntimeError, "hotspot"):
                    hotspot.require_hotspot_placement(key, role, point, *size)
        catalog = copy.deepcopy(self.catalog)
        oracle = copy.deepcopy(self.oracle)
        next(item for item in catalog["mappings"]
             if item["key"] == "target_none")["hotspot"] = [0, 0]
        for entry in oracle["variants"]:
            if entry["mapping"] == "target_none":
                entry["hotspot"] = [0, 0]
        with self.assertRaisesRegex(RuntimeError, "centre"):
            hotspot.validate_win32_oracle(oracle, catalog)

    def test_wrong_scaled_hotspot_fails_closed(self):
        oracle = copy.deepcopy(self.oracle)
        entry = next(item for item in oracle["variants"]
                     if item["mapping"] == "drag" and
                     item["platform_dpi"] == 144 and
                     item["accessibility_scale_percent"] == 100)
        entry["hotspot"] = [23, 24]
        with self.assertRaisesRegex(RuntimeError, "hotspot"):
            hotspot.validate_win32_oracle(oracle, self.catalog)

    def test_corpus_mismatch_is_an_unsupported_reference(self):
        hotspot.require_matching_corpus(self.oracle, self.oracle["source_identity"].upper())
        for identity in ("none", "unavailable", "0" * 64):
            with self.subTest(identity=identity):
                with self.assertRaisesRegex(RuntimeError, "regenerate"):
                    hotspot.require_matching_corpus(self.oracle, identity)

    def test_missing_runtime_provenance_is_rejected(self):
        for field in ("source_identity", "bindings_digest"):
            oracle = copy.deepcopy(self.oracle)
            del oracle[field]
            with self.assertRaisesRegex(RuntimeError, field):
                hotspot.validate_win32_oracle(oracle, self.catalog)

    def test_geometry_numbers_are_strict_json_integers(self):
        for field, value in (("platform_dpi", "96"), ("width", 20.0),
                             ("hotspot", [False, 0])):
            with self.subTest(field=field):
                oracle = copy.deepcopy(self.oracle)
                oracle["variants"][0][field] = value
                with self.assertRaisesRegex(RuntimeError, "malformed geometry"):
                    hotspot.validate_win32_oracle(oracle, self.catalog)

    def test_missing_mapping_bucket_fails_closed(self):
        oracle = copy.deepcopy(self.oracle)
        oracle["variants"].pop()
        oracle["variant_count"] -= 1
        with self.assertRaisesRegex(RuntimeError, "schema or count"):
            hotspot.validate_win32_oracle(oracle, self.catalog)

    def test_zero_fingerprint_and_invalid_source_hash_fail_closed(self):
        for field, value, message in (
                ("win32_fingerprint", "0x0", "invalid fingerprint"),
                ("win32_fingerprint", "-0x1", "invalid fingerprint"),
                ("win32_fingerprint", "0x10000000000000000", "invalid fingerprint"),
                ("source_actx_sha256", "not-a-hash", "source hash"),
                ("source_actx_sha256", int("1" * 64), "source hash")):
            with self.subTest(field=field):
                oracle = copy.deepcopy(self.oracle)
                oracle["variants"][0][field] = value
                with self.assertRaisesRegex(RuntimeError, message):
                    hotspot.validate_win32_oracle(oracle, self.catalog)


if __name__ == "__main__":
    unittest.main()
