import copy
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from tools.biome import contracts_v1 as contracts
from tools.biome import production_v1 as production
from tools.harness.biome_production_fixtures import (
    BiomeProductionFixtures, ROOT, CLEARANCE_REVIEW,
)


class BiomeProductionClearanceV1Tests(BiomeProductionFixtures, unittest.TestCase):
    def test_p1a_clearance_shape_remains_legacy_compatible_without_a_hash_pin(self):
        artifact = production.build_acbr(
            ROOT / production.CLEARANCE_PATH,
            hashlib.sha256(b"source-input").digest(),
            hashlib.sha256(b"classifier").digest(),
            hashlib.sha256(b"recipe").digest(),
            hashlib.sha256(b"producer").digest(),
        )
        parsed = contracts.parse_artifact(artifact, "ACBR")
        entries = contracts._records(parsed, 2, contracts.CLEARANCE_ENTRY)
        primitives = contracts._records(parsed, 3, contracts.CLEARANCE_PRIMITIVE)
        points = contracts._records(parsed, 4, contracts.PRIMITIVE_POINT)
        self.assertEqual(len(entries), 1)
        self.assertEqual(
            (entries[0][2], entries[0][3], entries[0][7], entries[0][8]),
            (contracts.Disposition.UNKNOWN, 0, 0, 1),
        )
        self.assertEqual(len(primitives), 1)
        self.assertEqual(
            (primitives[0][1], primitives[0][9]),
            (contracts.PrimitiveShape.CIRCLE, 0),
        )
        self.assertEqual(points, [])
        self.assertEqual(
            contracts.validate_clearance_registry(artifact),
            {"entry_count": 1, "primitive_count": 1, "point_count": 0},
        )

    def test_reviewed_clearance_fixture_encodes_exact_shapes_and_spans(self):
        artifact = self.build_reviewed_clearance()
        parsed = contracts.parse_artifact(artifact, "ACBR")
        key_section = next(section for section in parsed.sections if section.kind == 1)
        keys = [
            value.decode("ascii")
            for value in contracts._parse_key_table(key_section.payload, key_section.count)
        ]
        entries = contracts._records(parsed, 2, contracts.CLEARANCE_ENTRY)
        primitives = contracts._records(parsed, 3, contracts.CLEARANCE_PRIMITIVE)
        points = contracts._records(parsed, 4, contracts.PRIMITIVE_POINT)
        by_key = {keys[entry[0]]: entry for entry in entries}
        clearance_summary = contracts.validate_clearance_registry(artifact)

        self.assertEqual(
            by_key["semantic/unknown"][2], contracts.Disposition.UNKNOWN,
        )
        self.assertTrue(all(
            entry[2] == contracts.Disposition.EXACT
            for key, entry in by_key.items() if key != "semantic/unknown"
        ))
        self.assertEqual(
            {primitive[1] for primitive in primitives},
            {
                contracts.PrimitiveShape.CIRCLE,
                contracts.PrimitiveShape.CAPSULE,
                contracts.PrimitiveShape.CONVEX_POLYGON,
            },
        )
        portal = by_key["fixture/setup/0x02000002/portal-arrival-transition"]
        self.assertEqual(portal[8], 2)
        self.assertEqual(sum(primitive[9] for primitive in primitives), len(points))
        self.assertGreater(len(points), 0)
        self.assertEqual(clearance_summary["entry_count"], len(entries))
        self.assertEqual(clearance_summary["primitive_count"], len(primitives))
        self.assertEqual(clearance_summary["point_count"], len(points))

    def test_reviewed_clearance_fixture_is_entry_order_independent(self):
        document = json.loads(CLEARANCE_REVIEW.read_text(encoding="ascii"))
        document["entries"].reverse()
        with tempfile.TemporaryDirectory() as tmp:
            shuffled = Path(tmp) / "clearance.json"
            shuffled.write_text(json.dumps(document), encoding="ascii")
            args = (
                hashlib.sha256(b"source-input").digest(),
                hashlib.sha256(b"classifier").digest(),
                hashlib.sha256(b"recipe").digest(),
                hashlib.sha256(b"producer").digest(),
            )
            self.assertEqual(
                production.build_acbr(CLEARANCE_REVIEW, *args),
                production.build_acbr(shuffled, *args),
            )

    def test_reviewed_clearance_rejects_clockwise_polygon(self):
        document = json.loads(CLEARANCE_REVIEW.read_text(encoding="ascii"))
        polygon = next(
            row for row in document["entries"] if row["key"].endswith("/landmark")
        )["primitives"][0]
        polygon["points"].reverse()
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clearance.json"
            path.write_text(json.dumps(document), encoding="ascii")
            with self.assertRaisesRegex(
                production.ProductionError, "strictly counter-clockwise",
            ):
                production.build_acbr(
                    path, hashlib.sha256(b"source-input").digest(),
                    hashlib.sha256(b"classifier").digest(),
                    hashlib.sha256(b"recipe").digest(),
                    hashlib.sha256(b"producer").digest(),
                )

    def test_reviewed_clearance_rejects_self_intersecting_star(self):
        document = json.loads(CLEARANCE_REVIEW.read_text(encoding="ascii"))
        polygon = next(
            row for row in document["entries"] if row["key"].endswith("/landmark")
        )["primitives"][0]
        polygon["points"] = [
            {"x_cm": 0, "y_cm": 1000},
            {"x_cm": -588, "y_cm": -809},
            {"x_cm": 951, "y_cm": 309},
            {"x_cm": -951, "y_cm": 309},
            {"x_cm": 588, "y_cm": -809},
        ]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clearance.json"
            path.write_text(json.dumps(document), encoding="ascii")
            with self.assertRaisesRegex(
                production.ProductionError, "strictly counter-clockwise",
            ):
                production.build_acbr(
                    path, hashlib.sha256(b"source-input").digest(),
                    hashlib.sha256(b"classifier").digest(),
                    hashlib.sha256(b"recipe").digest(),
                    hashlib.sha256(b"producer").digest(),
                )

    def test_clearance_reader_rejects_broken_spans_owners_and_orphan_points(self):
        parsed = contracts.parse_artifact(self.build_reviewed_clearance(), "ACBR")

        def rebuild(replacements):
            sections = []
            for section in parsed.sections:
                payload, count = replacements.get(
                    section.kind, (section.payload, section.count),
                )
                sections.append(contracts.Section(
                    section.kind, payload, count, section.record_bytes, section.flags,
                ))
            return contracts.build_artifact("ACBR", parsed.identities, sections)

        entries = contracts._records(parsed, 2, contracts.CLEARANCE_ENTRY)
        broken_entries = copy.deepcopy(entries)
        broken_entries[1][7] += 1

        primitives = contracts._records(parsed, 3, contracts.CLEARANCE_PRIMITIVE)
        broken_primitives = copy.deepcopy(primitives)
        broken_primitives[0][0] += 1
        broken_point_count = copy.deepcopy(primitives)
        circle_primitive = next(
            index for index, primitive in enumerate(primitives)
            if primitive[1] == contracts.PrimitiveShape.CIRCLE
        )
        broken_point_count[circle_primitive][9] = 1

        point_section = next(section for section in parsed.sections if section.kind == 4)
        orphaned_points = point_section.payload + contracts.PRIMITIVE_POINT.pack(
            len(primitives), 0, 0, 0,
        )
        point_rows = contracts._records(parsed, 4, contracts.PRIMITIVE_POINT)
        star_primitive = next(
            index for index, primitive in enumerate(primitives)
            if primitive[1] == contracts.PrimitiveShape.CONVEX_POLYGON
            and primitive[9] == 5
        )
        star_coordinates = (
            (0, 1000), (-588, -809), (951, 309), (-951, 309), (588, -809),
        )
        star_points = copy.deepcopy(point_rows)
        for point in star_points:
            if point[0] == star_primitive:
                point[2], point[3] = star_coordinates[point[1]]
        cases = (
            (
                "span",
                {
                    2: (
                        contracts._pack(broken_entries, contracts.CLEARANCE_ENTRY),
                        len(broken_entries),
                    ),
                },
                "spans are not contiguous",
            ),
            (
                "owner",
                {
                    3: (
                        contracts._pack(
                            broken_primitives, contracts.CLEARANCE_PRIMITIVE,
                        ),
                        len(broken_primitives),
                    ),
                },
                "primitive owner mismatch",
            ),
            (
                "non-polygon-points",
                {
                    3: (
                        contracts._pack(
                            broken_point_count, contracts.CLEARANCE_PRIMITIVE,
                        ),
                        len(broken_point_count),
                    ),
                },
                "non-polygon primitive declares convex points",
            ),
            (
                "orphan",
                {4: (orphaned_points, point_section.count + 1)},
                "unreferenced convex points",
            ),
            (
                "self-intersecting",
                {
                    4: (
                        contracts._pack(star_points, contracts.PRIMITIVE_POINT),
                        len(star_points),
                    ),
                },
                "convex polygon is invalid",
            ),
        )
        for label, replacements, message in cases:
            with self.subTest(label=label):
                with self.assertRaisesRegex(contracts.ContractError, message):
                    contracts.validate_clearance_registry(rebuild(replacements))

    def test_clearance_rejects_noncanonical_keys_and_exact_singular_form(self):
        original = json.loads(CLEARANCE_REVIEW.read_text(encoding="ascii"))
        exact_rows = [
            row for row in original["entries"] if row["disposition"] == "exact"
        ]
        uppercase = copy.deepcopy(original)
        uppercase["entries"][1]["key"] = uppercase["entries"][1]["key"].upper()
        duplicate = copy.deepcopy(original)
        duplicate["entries"][2]["key"] = duplicate["entries"][1]["key"]
        singular = copy.deepcopy(original)
        singular_row = next(
            row for row in singular["entries"] if row["disposition"] == "exact"
        )
        singular_row["primitive"] = singular_row.pop("primitives")[0]
        cases = (
            ("uppercase", uppercase, "bounded lowercase ASCII"),
            ("duplicate", duplicate, "keys must be unique"),
            ("singular-exact", singular, "Exact entries use primitives"),
        )
        self.assertGreater(len(exact_rows), 1)
        with tempfile.TemporaryDirectory() as tmp:
            for label, document, message in cases:
                with self.subTest(label=label):
                    path = Path(tmp) / f"{label}.json"
                    path.write_text(json.dumps(document), encoding="ascii")
                    with self.assertRaisesRegex(production.ProductionError, message):
                        production.build_acbr(
                            path, hashlib.sha256(b"source-input").digest(),
                            hashlib.sha256(b"classifier").digest(),
                            hashlib.sha256(b"recipe").digest(),
                            hashlib.sha256(b"producer").digest(),
                        )

    def test_clearance_signed_json_is_opt_in_and_canonical(self):
        from tools.rendition import strict_json

        with self.assertRaisesRegex(strict_json.StrictJsonError, "unsigned integer"):
            strict_json.loads(b'{"value":-1}')
        self.assertEqual(strict_json.loads_signed(b'{"value":-1}'), {"value": -1})
        for value in (b'{"value":-0}', b'{"value":-01}'):
            with self.subTest(value=value):
                with self.assertRaisesRegex(strict_json.StrictJsonError, "canonical integer"):
                    strict_json.loads_signed(value)


if __name__ == "__main__":
    unittest.main()
