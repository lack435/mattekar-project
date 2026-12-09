import hashlib
import json
import pathlib
import struct
import tempfile
import unittest
from dataclasses import replace
from unittest import mock

from tools.water import contracts_v1
from tools.water import reconstruction_v1 as reconstruction


ROOT = pathlib.Path(__file__).resolve().parents[2]
REGISTRY = ROOT / "tests" / "water" / "p0" / "contracts_v1" / "water_surface_registry.acwr"


def source_identity():
    document = json.loads((ROOT / reconstruction.SOURCE_INVENTORY_PATH).read_text(
        encoding="ascii",
    ))
    return bytes.fromhex(document["source_identity_sha256"])


def census_rows():
    document = json.loads((ROOT / reconstruction.SOURCE_INVENTORY_PATH).read_text(
        encoding="ascii",
    ))
    return document["exterior"]["components"]


def _friendly_class(body_class):
    reverse = {enum: name for name, enum in reconstruction.CLASS_NAMES.items()}
    reverse[contracts_v1.BodyClass.UNKNOWN] = "Unknown"
    return reverse[body_class]


def classify_census_row(row):
    # The census stores elevation in millimeters; classify_component consumes the same frozen
    # centimeter quantization the reconstruction applies to Component (round-half-away mm/10).
    to_cm = reconstruction._round_half_away
    body_class, reason = reconstruction.classify_component(
        row["sample_count"], row["minimum_x"], row["maximum_x"],
        row["minimum_y"], row["maximum_y"],
        to_cm(row["minimum_elevation_millimeters"] / 10.0),
        to_cm(row["maximum_elevation_millimeters"] / 10.0),
        to_cm(row["maximum_adjacent_elevation_delta_millimeters"] / 10.0),
    )
    return body_class, reason


def whole_world_classification_summary():
    overrides = json.loads((ROOT / reconstruction.OVERRIDES_PATH).read_text(
        encoding="ascii",
    ))
    override_by_key = {
        (row["seed_x"], row["seed_y"], row["sample_count"]): row["class"]
        for row in overrides["overrides"]
    }
    counts = {}
    for row in census_rows():
        key = (row["seed_x"], row["seed_y"], row["sample_count"])
        if key in override_by_key:
            name = override_by_key[key]
        else:
            body_class, _ = classify_census_row(row)
            name = _friendly_class(body_class)
        counts[name] = counts.get(name, 0) + 1
    return counts


def source_block(word, height=100, coverage=255):
    vertices = tuple(
        reconstruction.SourceVertex(0x40, height)
        for _ in range(reconstruction.VERTEX_SIDE ** 2)
    )
    payload = struct.pack("<I", word) + bytes([coverage]) * (
        reconstruction.CONTROL_SIDE ** 2
    )
    return reconstruction.SourceBlock(
        word,
        vertices,
        bytes([coverage]) * (reconstruction.CONTROL_SIDE ** 2),
        hashlib.sha256(payload).digest(),
    )


def source_document(blocks):
    return reconstruction.SourceDocument(
        tuple(blocks), b"l" * 32, b"r" * 32, b"p" * 32, b"e" * 32,
        hashlib.sha256(b"synthetic-source").digest(),
    )


def classification(component, body_class=contracts_v1.BodyClass.LAKE):
    # A reviewed-override classification (nonzero authority/reason/review) -- the shape that emits an
    # ACWR reviewed-override row. P5A dropped proof_role; evidence_source records "override".
    return reconstruction.Classification(
        component,
        body_class,
        contracts_v1.EvidenceClass.REVIEWED_OVERRIDE,
        "override",
        "synthetic large flat lake",
        "unit-test",
        hashlib.sha256(b"authority").digest(),
        hashlib.sha256(b"reason").digest(),
        hashlib.sha256(b"review").digest(),
    )


def component(ordinal, samples):
    samples = tuple(sorted(samples))
    digest = hashlib.sha256(b"".join(
        struct.pack("<iii", x, y, 100) for x, y in samples
    )).digest()
    return reconstruction.Component(
        ordinal, samples, min(samples), digest,
        min(x for x, _ in samples), max(x for x, _ in samples),
        min(y for _, y in samples), max(y for _, y in samples),
        100, 100, 0,
    )


def write_acws(path, block, extractor_hash=b"e" * 32):
    vertices = b"".join(
        reconstruction.ACWS_VERTEX.pack(value.terrain, value.height_cm, 0)
        for value in block.vertices
    )
    record = (
        reconstruction.ACWS_BLOCK_PREFIX.pack(block.word, 0) + vertices +
        block.coverage
    )
    payload_hash = hashlib.sha256(record).digest()
    header = reconstruction.ACWS_HEADER.pack(
        reconstruction.ACWS_MAGIC, 1, 0, reconstruction.ACWS_HEADER_BYTES,
        reconstruction.ACWS_HEADER_BYTES + len(record),
        reconstruction.CONTROL_SIDE, 1, reconstruction.BLOCK_RECORD_BYTES, 0,
        b"l" * 32, b"r" * 32, payload_hash, extractor_hash, 0,
    )
    path.write_bytes(header + record)


class WaterReconstructionV1Tests(unittest.TestCase):
    def test_acws_reader_rejects_tamper_and_accepts_canonical_source(self):
        block = source_block(0x0101)
        with tempfile.TemporaryDirectory() as temporary:
            path = pathlib.Path(temporary) / "source.acws"
            write_acws(path, block)
            document = reconstruction.read_source(path)
            self.assertEqual(len(document.blocks), 1)
            self.assertEqual(document.blocks[0].word, 0x0101)
            changed = bytearray(path.read_bytes())
            changed[-5] ^= 1
            path.write_bytes(changed)
            with self.assertRaisesRegex(
                reconstruction.ReconstructionError, "payload hash mismatch",
            ):
                reconstruction.read_source(path)

    def test_components_cross_landblock_boundaries_and_remain_stable(self):
        blocks = (source_block(0x0101), source_block(0x0201))
        samples = reconstruction.collect_vertices(blocks)
        components = reconstruction.build_components(samples)
        self.assertEqual(len(components), 1)
        self.assertEqual(len(components[0].samples), 17 * 9)
        reversed_components = reconstruction.build_components(
            reconstruction.collect_vertices(tuple(reversed(blocks)))
        )
        self.assertEqual(components, reversed_components)

    def test_sub_iso_component_emits_no_empty_region(self):
        block = source_block(0x0101, coverage=1)
        selected_component = reconstruction.build_components(
            reconstruction.collect_vertices((block,))
        )[0]
        blobs, report = reconstruction.build_production(
            source_document((block,)), (classification(selected_component),),
            source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        self.assertEqual(report["region_count"], 0)
        self.assertEqual(report["tile_count"], 0)
        contracts_v1.validate_contract_semantics(blobs)

    def test_component_ordinal_255_is_distinct_from_unassigned(self):
        block = source_block(0x0000)
        fillers = [component(index, ((1000 + index, 0),)) for index in range(255)]
        actual_samples = tuple((x, y) for x in range(9) for y in range(9))
        assignments = reconstruction._component_assignments(
            (block,), tuple(fillers + [component(255, actual_samples)]),
        )
        self.assertEqual(set(assignments[block.word]), {255})

    def test_more_than_frozen_component_cap_is_rejected(self):
        block = source_block(0x0000)
        components = tuple(
            component(index, ((1000 + index, 0),)) for index in range(257)
        )
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "256-component cap",
        ):
            reconstruction._component_assignments((block,), components)

    def test_two_managed_bodies_in_one_landblock_resolve_to_single_owner(self):
        # ADR 0031 P5A winner-takes-landblock (f1): two eligible bodies sharing one landblock emit
        # exactly ONE region (the deterministic winner -- most owned samples, body_id tiebreak),
        # leave the loser's samples uncovered (TerrainClassic), keep at most one region per source
        # landblock (the native invariant), and pass the contract validator. The loser is reported
        # as an EXISTING_OWNER_UNSUPPORTED fallback with nonzero ceded coverage.
        vertices = [reconstruction.SourceVertex(0, 100) for _ in range(81)]
        vertices[0] = reconstruction.SourceVertex(0x40, 100)
        vertices[-1] = reconstruction.SourceVertex(0x40, 100)
        coverage = bytearray(reconstruction.CONTROL_SIDE ** 2)
        coverage[0] = 255
        coverage[-1] = 255
        block = reconstruction.SourceBlock(
            0x0101, tuple(vertices), bytes(coverage), hashlib.sha256(b"two").digest(),
        )
        components = reconstruction.build_components(
            reconstruction.collect_vertices((block,))
        )
        self.assertEqual(len(components), 2)
        selections = (
            classification(components[0]),
            classification(components[1]),
        )
        blobs, report = reconstruction.build_production(
            source_document((block,)), selections, source_identity(),
            REGISTRY.read_bytes(), hashlib.sha256(b"overrides").digest(),
        )
        self.assertEqual(report["region_count"], 1)
        contracts_v1.validate_contract_semantics(blobs)
        # At most one ownership region per source landblock (native ACWM invariant).
        regions = contracts_v1._records(
            contracts_v1.parse_artifact(blobs["ACWB"], "ACWB"), 2,
            contracts_v1.REGION_RECORD,
        )
        source_words = [region[4] for region in regions]
        self.assertEqual(len(source_words), len(set(source_words)))
        # Deterministic winner across an independent rebuild.
        repeat, _ = reconstruction.build_production(
            source_document((block,)), selections, source_identity(),
            REGISTRY.read_bytes(), hashlib.sha256(b"overrides").digest(),
        )
        self.assertEqual(blobs, repeat)
        # Exactly one body owns the region; the loser is a zero-region fallback with ceded coverage.
        bodies = contracts_v1._records(
            contracts_v1.parse_artifact(blobs["ACWB"], "ACWB"), 1,
            contracts_v1.BODY_RECORD,
        )
        region_counts = sorted(body[18] for body in bodies)
        self.assertEqual(region_counts, [0, 1])
        fallback = report["coverage_fallback"]
        self.assertEqual(fallback["existing_owner_unsupported_body_count"], 1)
        self.assertEqual(fallback["ceded_landblock_count"], 1)
        self.assertEqual(fallback["ceded_sample_count"], 1)

    def test_static_exact_source_artifacts_are_deterministic_and_contract_valid(self):
        blocks = (source_block(0x0101), source_block(0x0201))
        document = source_document(blocks)
        component = reconstruction.build_components(
            reconstruction.collect_vertices(blocks)
        )[0]
        selected = classification(component)
        registry = REGISTRY.read_bytes()
        first, first_report = reconstruction.build_production(
            document, (selected,), source_identity(), registry,
            hashlib.sha256(b"overrides").digest(),
        )
        second, second_report = reconstruction.build_production(
            source_document(tuple(reversed(blocks))),
            (selected,), source_identity(), registry,
            hashlib.sha256(b"overrides").digest(),
        )
        self.assertEqual(first, second)
        self.assertEqual(first_report["region_count"], 2)
        self.assertEqual(first_report["tile_count"], 2)
        self.assertEqual(first_report["flow_vector_count"], 0)
        self.assertEqual(
            first_report["artifact_sha256"], second_report["artifact_sha256"],
        )
        changed, _ = reconstruction.build_production(
            document, (selected,), source_identity(), registry,
            hashlib.sha256(b"different-overrides").digest(),
        )
        self.assertNotEqual(first["ACWR"], changed["ACWR"])
        self.assertNotEqual(first["ACWB"], changed["ACWB"])
        registry = contracts_v1.parse_artifact(first["ACWR"], "ACWR")
        overrides = contracts_v1._records(
            registry, 3, contracts_v1.REGISTRY_OVERRIDE,
        )
        self.assertEqual(len(overrides), 2)
        self.assertEqual(
            overrides[1][4], contracts_v1.EvidenceClass.REVIEWED_OVERRIDE,
        )

    def test_p4c_unclassified_body_defers_with_nonzero_source_presence(self):
        # ADR 0031 P4C: an unclassified body is UNKNOWN -> deferred to its existing owner. It must
        # produce zero managed regions yet still report nonzero SOURCE presence, and the accepted
        # (classified) body must take the dedicated route. Uses the UNKNOWN path (not a synthetic
        # deferred classification, which the ACWR validator rejects).
        blocks = (source_block(0x0101), source_block(0x0808))
        components = reconstruction.build_components(
            reconstruction.collect_vertices(blocks)
        )
        self.assertEqual(len(components), 2)
        blobs, report = reconstruction.build_production(
            source_document(blocks), (classification(components[0]),),
            source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        disposition = report["class_disposition"]
        # The static policy declares all eight classes with an accept/defer + reason.
        self.assertEqual(set(disposition), {bc.name for bc in contracts_v1.BodyClass})
        for name, entry in disposition.items():
            self.assertIn(entry["disposition"], ("accept", "defer"))
            self.assertTrue(entry["reason"])
        accepted = disposition[contracts_v1.BodyClass.LAKE.name]
        self.assertEqual(accepted["disposition"], "accept")
        self.assertGreater(accepted["region_count"], 0)
        self.assertGreater(accepted["source_sample_count"], 0)
        deferred = disposition[contracts_v1.BodyClass.UNKNOWN.name]
        self.assertEqual(deferred["disposition"], "defer")
        self.assertEqual(deferred["region_count"], 0)
        self.assertEqual(deferred["managed_weighted_area_cm2"], 0)
        self.assertGreater(deferred["source_sample_count"], 0)
        # The deferred body record keeps its existing owner and stages no regions.
        bodies = contracts_v1._records(
            contracts_v1.parse_artifact(blobs["ACWB"], "ACWB"), 1,
            contracts_v1.BODY_RECORD,
        )
        unknown_bodies = [b for b in bodies if b[3] == contracts_v1.BodyClass.UNKNOWN]
        self.assertEqual(len(unknown_bodies), 1)
        self.assertEqual(
            unknown_bodies[0][5], contracts_v1.RouteCapability.EXISTING_OWNER_ONLY,
        )
        self.assertEqual(
            unknown_bodies[0][6], contracts_v1.CurrentOwner.EXISTING_OWNER_UNSUPPORTED,
        )
        self.assertEqual(unknown_bodies[0][18], 0)

    def test_triangle_records_follow_numeric_vertex_tuple_order(self):
        # Two blocks are two tiles: enough to exercise both the per-tile triangle sort and
        # the meta[10] base-offset partitioning between tiles. A wider fixture only re-pays
        # the fixed 128x128 per-block raster without touching another assertion.
        blocks = tuple(source_block((1 + x) << 8 | 1) for x in range(2))
        selected_component = reconstruction.build_components(
            reconstruction.collect_vertices(blocks)
        )[0]
        blobs, _ = reconstruction.build_production(
            source_document(blocks), (classification(selected_component),),
            source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        parsed = contracts_v1.parse_artifact(blobs["ACWT"], "ACWT")
        metas = contracts_v1._records(parsed, 1, contracts_v1.TILE_META_RECORD)
        triangles = contracts_v1._records(parsed, 3, contracts_v1.TRIANGLE_RECORD)
        for meta in metas:
            rows = [
                tuple(sorted(row[:3]))
                for row in triangles[meta[10]:meta[10] + meta[11]]
            ]
            self.assertEqual(rows, sorted(rows))

    def test_route_boundary_uses_sixteen_texel_center_band(self):
        block = source_block(0x0101)
        selected_component = reconstruction.build_components(
            reconstruction.collect_vertices((block,))
        )[0]
        blobs, _ = reconstruction.build_production(
            source_document((block,)), (classification(selected_component),),
            source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        parsed = contracts_v1.parse_artifact(blobs["ACWM"], "ACWM")
        rows = contracts_v1._records(parsed, 2, contracts_v1.MASK_SAMPLE_RECORD)
        by_coordinate = {(row[1], row[2]): row for row in rows}
        self.assertEqual(by_coordinate[(15, 64)][6], 1)
        self.assertEqual(by_coordinate[(16, 64)][6], 0)

    def test_source_binding_pins_extractor_and_complete_stream(self):
        _, landblock_hash, region_hash, _ = reconstruction._inventory_binding(ROOT)
        source = reconstruction.SourceDocument(
            (), landblock_hash, region_hash, b"p" * 32,
            reconstruction.EXPECTED_EXTRACTOR_SHA256,
            reconstruction.EXPECTED_SOURCE_STREAM_SHA256,
        )
        reconstruction.validate_source_binding(source, ROOT)
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "extractor revision",
        ):
            reconstruction.validate_source_binding(
                replace(source, extractor_hash=b"x" * 32), ROOT,
            )
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "accepted P1 source stream",
        ):
            reconstruction.validate_source_binding(
                replace(source, file_sha256=b"x" * 32), ROOT,
            )

    def test_nonretail_export_builds_water_without_canonical_overrides(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = pathlib.Path(temporary)
            source = output / "custom.acws"
            write_acws(source, source_block(0x0101), reconstruction.EXPECTED_EXTRACTOR_SHA256)
            report = reconstruction.write_output(source, output, ROOT)
            blobs = {kind: (output / entry["path"]).read_bytes()
                     for kind, entry in report["artifacts"].items()}
            contracts_v1.validate_contract_semantics(blobs)
            self.assertEqual(report["production"]["body_count"], 1)
            self.assertEqual(report["production"]["classified_body_count"], 1)
            self.assertIsNone(report["classifier_overrides_sha256"])
            self.assertEqual(report["production"]["classifier_override_document_sha256"], "0" * 64)

    def test_component_census_accepts_one_centimeter_delta_rounding_skew(self):
        value = reconstruction.Component(
            0, ((0, 0), (1, 0)), (0, 0), hashlib.sha256(b"delta").digest(),
            0, 1, 0, 0, 11, 20, 9,
        )
        row = {
            "sample_count": 2,
            "seed_x": 0,
            "seed_y": 0,
            "minimum_x": 0,
            "maximum_x": 1,
            "minimum_y": 0,
            "maximum_y": 0,
            "minimum_elevation_millimeters": 105,
            "maximum_elevation_millimeters": 200,
            "maximum_adjacent_elevation_delta_millimeters": 95,
        }
        reconstruction.validate_component_census(
            (value,), {"exterior": {"components": [row]}},
        )
        row["maximum_adjacent_elevation_delta_millimeters"] = 70
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "centimeter quantization",
        ):
            reconstruction.validate_component_census(
                (value,), {"exterior": {"components": [row]}},
            )

    def test_split_direction_is_repeatable_and_varies_over_world_cells(self):
        values = {
            reconstruction._split_northwest_southeast(1, 1, x, y)
            for x in range(8) for y in range(8)
        }
        self.assertEqual(values, {False, True})

    def test_regeneration_report_exposes_split_and_merge(self):
        def components(points):
            samples = {
                point: reconstruction.SourceVertex(0x40, 0) for point in points
            }
            return reconstruction.build_components(samples)

        joined = components(((0, 0), (1, 0), (2, 0)))
        split = components(((0, 0), (2, 0)))
        split_report = reconstruction.regeneration_diff(joined, split)
        self.assertEqual(split_report["split_count"], 1)
        self.assertEqual(split_report["merge_count"], 0)
        merge_report = reconstruction.regeneration_diff(split, joined)
        self.assertEqual(merge_report["merge_count"], 1)
        self.assertEqual(merge_report["split_count"], 0)

    def test_previous_generation_is_wired_into_bounded_history(self):
        record = {
            "body_id": "11" * 32,
            "component_sha256": "22" * 32,
            "ordinal": 0,
            "samples": [[0, 0]],
        }
        first = {
            "artifact_sha256": {"ACWB": "33" * 32},
            "classifier_override_document_sha256": "55" * 32,
            "component_records": [record],
            "source_identity_sha256": "66" * 32,
        }
        reconstruction.apply_previous_generation(first, None)
        second = {
            "artifact_sha256": {"ACWB": "33" * 32},
            "classifier_override_document_sha256": "55" * 32,
            "component_records": [record],
            "source_identity_sha256": "66" * 32,
        }
        previous = {"production": first}
        previous["report_identity_sha256"] = hashlib.sha256(
            reconstruction._canonical(previous)
        ).hexdigest()
        reconstruction.apply_previous_generation(second, previous)
        self.assertEqual(second["regeneration_report"]["unchanged_count"], 1)
        self.assertEqual(len(second["identity_history"]), 2)
        tampered = json.loads(json.dumps(previous))
        tampered["production"]["component_records"][0]["samples"] = [[1, 1]]
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "identity does not reproduce",
        ):
            reconstruction.apply_previous_generation(dict(second), tampered)
        ignored_tamper = dict(second)
        reconstruction.apply_previous_generation(
            ignored_tamper, tampered, allow_incompatible_previous=True,
        )
        self.assertEqual(
            ignored_tamper["regeneration_report"]["previous"],
            "ignored-invalid-previous-report",
        )
        self.assertEqual(len(ignored_tamper["identity_history"]), 1)
        ignored_structure = dict(second)
        reconstruction.apply_previous_generation(
            ignored_structure, {}, allow_incompatible_previous=True,
        )
        self.assertEqual(
            ignored_structure["regeneration_report"]["previous"],
            "ignored-invalid-previous-report",
        )
        self.assertEqual(len(ignored_structure["identity_history"]), 1)

        changed_source = {
            **second,
            "source_identity_sha256": "77" * 32,
        }
        reconstruction.apply_previous_generation(
            changed_source, previous, allow_incompatible_previous=True,
        )
        self.assertEqual(
            changed_source["regeneration_report"]["previous"],
            "ignored-incompatible-source-or-classifier",
        )
        self.assertEqual(len(changed_source["identity_history"]), 1)

    def test_unknown_component_retains_existing_owner_and_has_no_region(self):
        blocks = (source_block(0x0101), source_block(0x0301))
        document = source_document(blocks)
        components = reconstruction.build_components(
            reconstruction.collect_vertices(blocks)
        )
        selected = classification(components[0])
        blobs, report = reconstruction.build_production(
            document, (selected,), source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        self.assertEqual(report["body_count"], 2)
        self.assertEqual(report["region_count"], 1)
        self.assertEqual(report["unsupported_body_count"], 1)
        contracts_v1.validate_contract_semantics(blobs)

    def test_corrupt_missing_and_shared_height_failures_are_rejected(self):
        blocks = (source_block(0x0101), source_block(0x0201))
        component = reconstruction.build_components(
            reconstruction.collect_vertices(blocks)
        )[0]
        selected = classification(component)
        blobs, _ = reconstruction.build_production(
            source_document(blocks), (selected,), source_identity(),
            REGISTRY.read_bytes(), hashlib.sha256(b"overrides").digest(),
        )
        corrupt = bytearray(blobs["ACWT"])
        corrupt[-1] ^= 1
        with self.assertRaisesRegex(contracts_v1.ContractError, "section hash"):
            contracts_v1.validate_contract_semantics({
                **blobs, "ACWT": bytes(corrupt),
            })
        with self.assertRaisesRegex(contracts_v1.ContractError, "incomplete"):
            contracts_v1.validate_contract_semantics({
                "ACWR": blobs["ACWR"], "ACWB": blobs["ACWB"],
                "ACWM": blobs["ACWM"],
            })

        changed_vertices = list(blocks[1].vertices)
        changed_vertices[0] = reconstruction.SourceVertex(0x40, 999)
        conflicting = reconstruction.SourceBlock(
            blocks[1].word, tuple(changed_vertices), blocks[1].coverage,
            blocks[1].source_sha256,
        )
        with self.assertRaisesRegex(
            reconstruction.ReconstructionError, "disagrees across landblocks",
        ):
            reconstruction.collect_vertices((blocks[0], conflicting))

    def test_classify_component_pins_every_census_component(self):
        # ADR 0031 P5A: the frozen geometric classifier is pinned against the real 21-body P0 census.
        # Ordinals follow census build order (sorted by -sample_count, seed). These are the AUTO
        # classes; the reviewed override re-labels component 0 (Lake -> Ocean), asserted separately.
        expected = [
            "Lake", "Lake", "Lake", "RiverStream", "WetlandShallow", "PondPool",
            "WetlandShallow", "PondPool", "PondPool", "RiverStream", "PondPool",
            "RiverStream", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown",
            "Unknown", "Unknown", "Unknown", "Unknown",
        ]
        rows = census_rows()
        self.assertEqual(len(rows), 21)
        observed = [_friendly_class(classify_census_row(row)[0]) for row in rows]
        self.assertEqual(observed, expected)
        # Every classified body carries a nonempty recorded reason.
        for row in rows:
            _, reason = classify_census_row(row)
            self.assertTrue(reason)
        # The reviewed override resolves the ambiguous coastal body 0 to Ocean.
        summary = whole_world_classification_summary()
        self.assertEqual(summary["OceanCoastal"], 1)
        self.assertEqual(summary["Lake"], 2)

    def test_classify_component_boundary_values_pin_each_threshold(self):
        Class = contracts_v1.BodyClass
        classify = reconstruction.classify_component
        # Sub-threshold floor: 2 samples defer, 3 samples classify.
        self.assertEqual(classify(2, 0, 1, 0, 1, 0, 0, 0)[0], Class.UNKNOWN)
        self.assertEqual(classify(3, 0, 1, 0, 1, 0, 0, 0)[0], Class.POND_POOL)
        # River gradient boundary (elongated 1x4): 500 cm is a river, 499 cm is not.
        self.assertEqual(classify(10, 0, 0, 0, 3, 0, 500, 0)[0], Class.RIVER_STREAM)
        self.assertNotEqual(classify(10, 0, 0, 0, 3, 0, 499, 0)[0], Class.RIVER_STREAM)
        # River elongation boundary (gradient present): ratio 2:1 is a river, 4x3 is not.
        self.assertEqual(classify(10, 0, 0, 0, 1, 0, 600, 0)[0], Class.RIVER_STREAM)
        self.assertNotEqual(classify(10, 0, 2, 0, 3, 0, 600, 0)[0], Class.RIVER_STREAM)
        # Wetland fill boundary (elongated 2x5, flat): fill == 3/10 is wetland, above it is not.
        self.assertEqual(classify(3, 0, 1, 0, 4, 0, 0, 0)[0], Class.WETLAND_SHALLOW)
        self.assertEqual(classify(4, 0, 1, 0, 4, 0, 0, 0)[0], Class.POND_POOL)
        # Pond near-level boundary (compact 3x3): gradient 100 is a pond, 101 is a lake.
        self.assertEqual(classify(8, 0, 2, 0, 2, 0, 100, 0)[0], Class.POND_POOL)
        self.assertEqual(classify(8, 0, 2, 0, 2, 0, 101, 0)[0], Class.LAKE)

    def test_threshold_config_is_bound_into_production_identity(self):
        # ADR 0031 P5A (f8): the frozen P5 threshold-config hash flows into the production classifier
        # identity, so changing any threshold re-keys the artifacts/body ids (not just the fixture).
        block = source_block(0x0101)
        document = source_document((block,))
        component = reconstruction.build_components(
            reconstruction.collect_vertices((block,))
        )[0]
        selected = classification(component)
        base, _ = reconstruction.build_production(
            document, (selected,), source_identity(), REGISTRY.read_bytes(),
            hashlib.sha256(b"overrides").digest(),
        )
        with mock.patch.object(
            contracts_v1, "P5_CLASSIFIER_CONFIG_SHA256",
            hashlib.sha256(b"different-thresholds").digest(),
        ):
            changed, _ = reconstruction.build_production(
                document, (selected,), source_identity(), REGISTRY.read_bytes(),
                hashlib.sha256(b"overrides").digest(),
            )
        self.assertNotEqual(base["ACWR"], changed["ACWR"])
        self.assertNotEqual(base["ACWB"], changed["ACWB"])

    def test_threshold_only_change_records_fresh_generation(self):
        # ADR 0031 P5A (f11): a threshold-only change (same source, same override doc) is treated as
        # incompatible with a prior generation, so --allow-incompatible-previous records a fresh
        # generation instead of diffing against a stale same-classifier report.
        record = {
            "body_id": "11" * 32,
            "component_sha256": "22" * 32,
            "ordinal": 0,
            "samples": [[0, 0]],
        }
        first = {
            "artifact_sha256": {"ACWB": "33" * 32},
            "classifier_config_sha256": "aa" * 32,
            "classifier_override_document_sha256": "55" * 32,
            "component_records": [record],
            "source_identity_sha256": "66" * 32,
        }
        reconstruction.apply_previous_generation(first, None)
        previous = {"production": first}
        previous["report_identity_sha256"] = hashlib.sha256(
            reconstruction._canonical(previous)
        ).hexdigest()
        current = {
            "artifact_sha256": {"ACWB": "33" * 32},
            "classifier_config_sha256": "bb" * 32,
            "classifier_override_document_sha256": "55" * 32,
            "component_records": [record],
            "source_identity_sha256": "66" * 32,
        }
        reconstruction.apply_previous_generation(
            current, previous, allow_incompatible_previous=True,
        )
        self.assertEqual(
            current["regeneration_report"]["previous"],
            "ignored-incompatible-source-or-classifier",
        )
        self.assertEqual(len(current["identity_history"]), 1)

    def test_near_boundary_components_three_and_five_share_source_water(self):
        # ADR 0031 P5A (f9): components 3 and 5 are distinct bodies with overlapping bounding boxes,
        # so their source water is adjacent -- the shoreline/shore-distance decision must key off
        # source water, not a same-body region, at that seam. Guard that the census still overlaps.
        rows = census_rows()
        three, five = rows[3], rows[5]
        self.assertLessEqual(three["minimum_x"], five["maximum_x"])
        self.assertLessEqual(five["minimum_x"], three["maximum_x"])
        self.assertLessEqual(three["minimum_y"], five["maximum_y"])
        self.assertLessEqual(five["minimum_y"], three["maximum_y"])

    def test_shoreline_counts_source_dry_neighbors_only(self):
        # ADR 0031 P5A (f6): a covered texel abutting an adjacent SOURCE-water block (ceded or
        # another body) is a route boundary, not shoreline; only a source-dry neighbor is shoreline.
        side = reconstruction.CONTROL_SIDE
        block = source_block(0x0101, coverage=255)
        region = {"block": block, "coverages": bytes([255] * (side ** 2))}
        isolated = reconstruction._shoreline_length_cm(region, {block.word: block})
        neighbor = source_block(0x0201, coverage=255)
        with_neighbor = reconstruction._shoreline_length_cm(
            region, {block.word: block, neighbor.word: neighbor},
        )
        # Adding a source-water block on the right edge removes exactly that edge's shoreline.
        self.assertEqual(
            isolated - with_neighbor,
            side * reconstruction.TEXEL_CENTIMETERS,
        )

    def test_distance_field_measures_shore_to_source_dry_not_other_body(self):
        # ADR 0031 P5A (f6): the shore ("dry") distance is measured to the nearest SOURCE-dry texel.
        # An adjacent block that is another body's source water is a route boundary, not shore, so a
        # right-edge texel's shore distance grows when that source-wet neighbor is added -- the
        # winner's shore fade does not snap to a water-water ownership seam.
        side = reconstruction.CONTROL_SIDE
        block = source_block(0x0101, coverage=255)
        owner, other = 7, 8
        isolated = reconstruction._distance_field(
            block, owner, {block.word: block}, {block.word: [owner] * (side * side)},
        )
        # Every owned+covered texel is inside the body (positive signed distance to a dry edge).
        self.assertTrue(all(value > 0 for value in isolated))
        right_edge_index = (side // 2) * side + (side - 1)
        neighbor = source_block(0x0201, coverage=255)
        with_neighbor = reconstruction._distance_field(
            block, owner, {block.word: block, neighbor.word: neighbor},
            {
                block.word: [owner] * (side * side),
                neighbor.word: [other] * (side * side),
            },
        )
        # The neighbor is another body's SOURCE water, so the right edge is no longer shore: the
        # winner's shore distance there increases (measured past the seam toward real source-dry).
        self.assertGreater(
            with_neighbor[right_edge_index], isolated[right_edge_index],
        )


if __name__ == "__main__":
    unittest.main()
