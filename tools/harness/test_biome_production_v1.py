import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock
from tools.harness import slow_tests
from tools.biome import contracts_v1 as contracts
from tools.biome import p1b_offline_closeout_v1 as p1b_closeout
from tools.biome import production_v1 as production
from tools.biome import scenery_footprints_v1 as scenery_footprints
from tools.biome import stage_production_group_v1 as stage
from tools.harness.biome_production_fixtures import (
    BiomeProductionFixtures, ROOT, P1B_CASE,
)


class BiomeProductionV1Tests(BiomeProductionFixtures, unittest.TestCase):
    def test_player_stage_publishes_with_a_missing_proof_landblock(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp, missing_word=0xB8F1)
            water = self.write_water(tmp, source_identity=hashlib.sha256(b"alternate-dat").digest())
            scenery = self.write_scenery(tmp)
            control = self.write_terrain_control(tmp)
            with mock.patch.multiple(
                production, EXPECTED_EXTRACTOR=hashlib.sha256(b"extractor").digest(),
                DEFAULT_DRESSING_WORKERS=1,
            ):
                output = Path(tmp) / "staged"
                stage.build(source, water, scenery, output, terrain_control=control)
            report = json.loads((output / "production_report_v1.json").read_text())
            status = report["production"]["block_status"]
            self.assertEqual(status["0xB8F1"], "EXCLUSION_INCOMPLETE")
            self.assertEqual(status["0xB8F0"], "EXCLUSION_INCOMPLETE")
            self.assertEqual(status["0x211D"], "COMPLETE")

    def test_source_parser_requires_complete_reviewed_rings(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            with self.source_patch(source):
                parsed = production.read_source(source)
            # Adjacent preview centers share their dependency rings.
            self.assertEqual(set(parsed.blocks), set(self.proof_words()))
            self.assertEqual(len(parsed.bounds), 1)
            missing = self.write_source(tmp, omit=self.proof_words()[0])
            with self.source_patch(missing):
                with self.assertRaisesRegex(production.ProductionError, "lacks its Moore ring"):
                    production.read_source(missing)

    def test_source_payload_and_block_tamper_fail_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_source(tmp)
            changed = bytearray(path.read_bytes())
            changed[production.HEADER.size + 20] ^= 1
            path.write_bytes(changed)
            with self.source_patch(path):
                with self.assertRaisesRegex(production.ProductionError, "payload length or hash"):
                    production.read_source(path)

    @slow_tests.slow
    def test_full_synthetic_production_is_deterministic_and_semantic(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp, static_word=0x211D)
            water = self.write_water(tmp)
            first = Path(tmp) / "first"
            second = Path(tmp) / "second"
            with self.source_patch(source):
                report_a = production.write_output(source, water, first)
                # Worker processes dress the landblocks; no output may change (#1668).
                report_b = production.write_output(source, water, second, workers=2)
            for name in sorted(path.name for path in first.iterdir()):
                self.assertEqual((first / name).read_bytes(), (second / name).read_bytes(), name)
            self.assertNotIn("species_bindings", report_a)
            self.assertFalse((first / "biome_species_bindings.json").exists())
            self.assertEqual(
                report_a["production"]["artifact_sha256"],
                report_b["production"]["artifact_sha256"],
            )
            _, _, profile_identity = production.load_profiles(
                ROOT / production.PROFILE_PATH,
            )
            expected_classifier = contracts._config_hash(
                "MattekarBiomeProductionClassifierV1",
                {
                    "building_dilation_cells": production.BUILDING_DILATION_CELLS,
                    "cell_terrain_policy": "four-corner-conservative-union",
                    "connectivity": "four-neighbor-equal-profile-class",
                    "profile_identity_sha256": profile_identity.hex(),
                    "proof_centers": [
                        f"0x{word:04X}" for word in production.PROOF_CENTERS
                    ],
                    "revision": 2,
                    "road_dilation_cells": production.ROAD_DILATION_CELLS,
                    "shoreline_dilation_cells": production.SHORELINE_DILATION_CELLS,
                    "static_dilation_cells": production.STATIC_DILATION_CELLS,
                    "unknown_policy": "Unclassified-no-added-placement",
                },
            )
            self.assertEqual(
                report_a["production"]["classifier_config_sha256"],
                expected_classifier.hex(),
            )
            blobs = {
                name: (first / row["path"]).read_bytes()
                for name, row in report_a["artifacts"].items()
            }
            counts = contracts.validate_semantics(
                blobs, accepted_water_identity=hashlib.sha256(water.read_bytes()).digest(),
            )
            self.assertNotEqual(
                hashlib.sha256(water.read_bytes()).hexdigest(),
                contracts.ACWM_PRODUCTION_IDENTITY,
            )
            self.assertGreater(counts["acbd_placement_count"], 0)
            self.assertEqual(counts["acbx_block_count"], len(production.PROOF_CENTERS))
            self.assertEqual(report_a["production"]["block_status"]["0x211D"], "COMPLETE")

    def test_static_footprint_rejects_its_cell_before_placement(self):
        with tempfile.TemporaryDirectory() as tmp:
            plain = self.write_source(Path(tmp) / "plain")
            static = self.write_source(Path(tmp) / "static", static_word=0x211D)
            water = self.write_water(tmp)
            with self.source_patch(plain):
                baseline = production.write_output(plain, water, Path(tmp) / "plain-out")
            with self.source_patch(static):
                static_out = Path(tmp) / "static-out"
                excluded = production.write_output(static, water, static_out)
            plain_counts = json.loads(
                (Path(tmp) / "plain-out/authored_coverage_v1.json").read_text(encoding="ascii")
            )["counts"]
            excluded_counts = json.loads(
                (static_out / "authored_coverage_v1.json").read_text(encoding="ascii")
            )["counts"]
            rejected = excluded_counts["exclusion_rejected"]
            self.assertGreater(rejected, 0)
            self.assertEqual(
                plain_counts["accepted_micro"] - excluded_counts["accepted_micro"], 1,
            )

    def test_source_road_identity_survives_classification(self):
        # Roads remain identifiable to planting recipes. A fixed count of removed
        # plants would incorrectly make today's road treatment an art invariant.
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_source(tmp, road_word=0x211D)
            with self.source_patch(path):
                source = production.read_source(path)
        roads, statics, semantics = production.coarse_classification_cells(source)
        cells, incomplete = production.classify_block(
            source.blocks[0x211D], {1: "profile/temperate"}, {}, roads, statics, semantics)
        self.assertFalse(incomplete)
        self.assertEqual(source.blocks[0x211D].road_mask, 1)
        self.assertTrue(cells[0].exclusion_bits & (1 << contracts.MaskClass.ROAD))
        self.assertFalse(cells[-1].exclusion_bits & (1 << contracts.MaskClass.ROAD))
        # Preserve the boundary wiring too, without specifying vegetation density.
        west, incomplete = production.classify_block(
            source.blocks[0x201D], {1: "profile/temperate"}, {}, roads, statics, semantics)
        self.assertFalse(incomplete)
        self.assertTrue(west[7].exclusion_bits & (1 << contracts.MaskClass.ROAD))
        self.assertFalse(west[0].exclusion_bits & (1 << contracts.MaskClass.ROAD))

    def test_building_clearance_dilates_across_landblock_boundary(self):
        with tempfile.TemporaryDirectory() as tmp:
            plain = self.write_source(Path(tmp) / "plain")
            building = self.write_source(
                Path(tmp) / "building", building_word=0x201D, building_bit=1 << 7,
            )
            water = self.write_water(tmp)
            with self.source_patch(plain):
                baseline = production.write_output(plain, water, Path(tmp) / "plain-out")
            with self.source_patch(building):
                excluded = production.write_output(
                    building, water, Path(tmp) / "building-out",
                )
            plain_counts = json.loads(
                (Path(tmp) / "plain-out/authored_coverage_v1.json").read_text(encoding="ascii")
            )["counts"]
            building_counts = json.loads(
                (Path(tmp) / "building-out/authored_coverage_v1.json").read_text(encoding="ascii")
            )["counts"]
            acbx = contracts.parse_artifact(
                (
                    Path(tmp) / "building-out/biome_exclusions.acbx"
                ).read_bytes(),
                "ACBX",
            )
            masks = contracts._records(acbx, 3, contracts.EXCLUSION_MASK)
            cells = contracts._records(acbx, 4, contracts.EXCLUSION_CELL)
            semantic_masks = [
                row for row in masks if row[1] == contracts.MaskClass.SEMANTIC
            ]
            plain_acbx = contracts.parse_artifact(
                (
                    Path(tmp) / "plain-out/biome_exclusions.acbx"
                ).read_bytes(),
                "ACBX",
            )
            plain_masks = contracts._records(
                plain_acbx, 3, contracts.EXCLUSION_MASK,
            )
            self.assertEqual(
                plain_counts["accepted_micro"] - building_counts["accepted_micro"], 9,
            )
            self.assertFalse(any(
                row[1] == contracts.MaskClass.SEMANTIC for row in plain_masks
            ))
            self.assertEqual(
                {
                    (cells[row[4]][0], cells[row[4]][1], cells[row[4]][2])
                    for row in semantic_masks
                },
                {(0x201D, 6, 0), (0x201D, 7, 0), (0x201D, 6, 1), (0x201D, 7, 1),
                 (0x211D, 0, 0), (0x211D, 0, 1),
                 (0x201C, 6, 7), (0x201C, 7, 7), (0x211C, 0, 7)},
            )
            self.assertTrue(all(
                row[2] == contracts.Disposition.EXACT
                and row[3] == production.EXPECTED_SOURCE
                and row[5] == 1
                and cells[row[4]][4] & (1 << contracts.MaskClass.SEMANTIC)
                for row in semantic_masks
            ))

    def test_dry_shoreline_dilates_one_cell_across_landblock_boundary(self):
        center = 0x2120
        wet_neighbor = 0x2020
        wet_bit = 1 << (3 * production.GRID_SIDE + 7)
        words = {center}
        words.update(
            word for word in contracts._neighbor_landblocks(center)
            if word != contracts.WORLD_BOUNDARY_LANDBLOCK
        )
        blocks = {
            word: production.SourceBlock(
                word, 0, (4,) * 81, (0,) * 81, 0,
                wet_bit if word == wet_neighbor else 0,
                0, 0, hashlib.sha256(struct.pack("<I", word)).digest(),
            )
            for word in sorted(words)
        }
        source = production.SourceDocument(
            b"s" * 32, b"e" * 32, b"m" * 32, 1, blocks, (),
        )
        with tempfile.TemporaryDirectory() as tmp:
            water_path = self.write_water(
                tmp, word=wet_neighbor, wet_coordinate=(127, 56),
            )
            water_cells, water_hash = production.read_water_cells(water_path)
            acbx, cell_states, block_status = production.build_exclusion_for_centers(
                source,
                {1: "profile/temperate"},
                water_cells,
                b"acbr",
                b"acbo",
                water_hash,
                b"c" * 32,
                b"r" * 32,
                b"p" * 32,
                proof_centers=(center,),
            )

        self.assertEqual(block_status[center], contracts.BlockStatus.COMPLETE)
        self.assertTrue(cell_states[(center, 0, 3)].dry_shoreline)
        self.assertFalse(cell_states[(center, 1, 3)].dry_shoreline)
        self.assertEqual(
            cell_states[(center, 0, 3)].exclusion_bits,
            1 << contracts.MaskClass.BANK,
        )
        parsed = contracts.parse_artifact(acbx, "ACBX")
        cells = contracts._records(parsed, 4, contracts.EXCLUSION_CELL)
        bank_masks = [
            row for row in contracts._records(parsed, 3, contracts.EXCLUSION_MASK)
            if row[1] == contracts.MaskClass.BANK
        ]
        self.assertEqual(
            {
                (cells[row[4]][1], cells[row[4]][2])
                for row in bank_masks
            },
            {(0, 2), (0, 3), (0, 4)},
        )
        self.assertTrue(all(
            row[2] == contracts.Disposition.EXACT
            and row[3] == water_hash
            and row[5] == 1
            for row in bank_masks
        ))
        _, profiles, _ = production.load_profiles(ROOT / production.PROFILE_PATH)
        _, _, _, coverage = production.build_dressing_for_centers(
            source,
            profiles,
            b"acbr",
            b"acbo",
            acbx,
            water_hash,
            b"c" * 32,
            b"r" * 32,
            b"p" * 32,
            cell_states,
            block_status,
            proof_centers=(center,),
        )
        self.assertGreaterEqual(coverage["exclusion_rejected"], 3)

    def test_scenery_footprints_join_production_input_and_reject_placements(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp)
            scenery = self.write_scenery(tmp, {0x211D: 1})
            baseline_out = Path(tmp) / "baseline"
            scenery_out = Path(tmp) / "scenery"
            with self.source_patch(source):
                baseline = production.write_output(source, water, baseline_out)
                report = production.write_output(
                    source, water, scenery_out, scenery_footprints=scenery,
                )
            acbx_bytes = (scenery_out / "biome_exclusions.acbx").read_bytes()
            acbd_bytes = (scenery_out / "biome_dressing.acbd").read_bytes()
            baseline_acbd_bytes = (baseline_out / "biome_dressing.acbd").read_bytes()
        self.assertEqual(report["production"]["scenery_footprint_cell_count"], 1)
        baseline_acbd = contracts.parse_artifact(
            baseline_acbd_bytes, "ACBD",
        )
        baseline_rows = contracts._records(
            baseline_acbd, 2, contracts.PLACEMENT_RECORD,
        )
        report_rows = contracts._records(
            contracts.parse_artifact(acbd_bytes, "ACBD"),
            2, contracts.PLACEMENT_RECORD,
        )
        self.assertTrue(any(
            row[2] == 0x211D and row[4] == 0 and row[5] == 0
            for row in baseline_rows
        ))
        self.assertFalse(any(
            row[2] == 0x211D and row[4] == 0 and row[5] == 0
            for row in report_rows
        ))
        self.assertNotEqual(
            report["production"]["source_stream_sha256"],
            report["production"]["production_input_sha256"],
        )
        acbx = contracts.parse_artifact(acbx_bytes, "ACBX")
        acbd = contracts.parse_artifact(acbd_bytes, "ACBD")
        self.assertEqual(
            acbx.identities.input.hex(), report["production"]["production_input_sha256"],
        )
        self.assertEqual(acbd.identities.input, acbx.identities.input)
        cells = contracts._records(acbx, 4, contracts.EXCLUSION_CELL)
        self.assertTrue(any(
            row[0] == 0x211D and row[1] == 0 and row[2] == 0
            and row[4] & (1 << contracts.MaskClass.STATIC)
            for row in cells
        ))

    def test_temperate_coverage_bake_requires_footprints_and_strict_actc(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp)
            terrain_control = self.write_terrain_control(tmp)
            with self.source_patch(source), self.assertRaisesRegex(
                production.ProductionError, "requires scene/scenery footprint",
            ):
                production.write_output(
                    source, water, Path(tmp) / "missing-footprints",
                    terrain_control_path=terrain_control,
                )
            terrain_control.write_bytes(terrain_control.read_bytes() + b"x")
            with self.assertRaisesRegex(
                production.ProductionError, "trailing bytes",
            ):
                production.read_terrain_control(terrain_control)

    def test_temperate_coverage_noise_uses_absolute_coordinates(self):
        block_cm = production.GRID_SIDE * production.CELL_CENTIMETERS
        local_y = 5000
        absolute_x = (0xAE * block_cm) + block_cm
        self.assertEqual(
            production._temperate_coverage_noise(absolute_x, 0xAD * block_cm + local_y),
            production._temperate_coverage_noise(0xAF * block_cm, 0xAD * block_cm + local_y),
        )

    def test_scenery_footprint_artifact_must_cover_every_proof_center(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "partial.acbf"
            words = production.PROOF_CENTERS[1:]
            scenery_footprints.write(
                path, {word: (0, {}) for word in words},
                input_sha256=hashlib.sha256(b"scenery-input").digest(),
            )
            with self.assertRaisesRegex(
                production.ProductionError, "does not cover requested targets",
            ):
                production.read_scenery_footprints(path)
            # A superset is fine: only the proof centers are extracted.
            superset = Path(tmp) / "superset.acbf"
            scenery_footprints.write(
                superset,
                {word: (0, {}) for word in (*production.PROOF_CENTERS, 0x0101, 0x0202)},
                input_sha256=hashlib.sha256(b"scenery-input").digest(),
            )
            scenery = production.read_scenery_footprints(superset)
            self.assertEqual(set(scenery.masks), set(production.PROOF_CENTERS))
            self.assertEqual(scenery.target_count, len(production.PROOF_CENTERS) + 2)

    def test_scenery_footprint_artifact_rejects_a_corrupt_payload(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_scenery(tmp, {production.PROOF_CENTERS[0]: 1})
            data = bytearray(path.read_bytes())
            data[-1] ^= 0x01
            path.write_bytes(bytes(data))
            with self.assertRaisesRegex(
                production.ProductionError, "payload identity",
            ):
                production.read_scenery_footprints(path)

    def test_failed_footprint_target_fails_only_its_block_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp)
            scenery = self.write_scenery(
                tmp, {0x0F5A: 1},
                failed={0x211D: 5},
            )
            out = Path(tmp) / "out"
            with self.source_patch(source):
                report = production.write_output(
                    source, water, out, scenery_footprints=scenery,
                )
        self.assertEqual(
            report["production"]["scenery_footprint_failed_blocks"], ["0x211D"],
        )
        self.assertEqual(
            report["production"]["block_status"]["0x211D"], "EXCLUSION_INCOMPLETE",
        )
        self.assertEqual(report["production"]["block_status"]["0x0F5A"], "COMPLETE")
        self.assertEqual(report["production"]["scenery_footprint_cell_count"], 1)

    def test_raw_water_without_bound_acwm_fails_the_block_empty(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp, raw_water_word=0x21C0)
            water = self.write_water(tmp)
            with self.source_patch(source):
                report = production.write_output(source, water, Path(tmp) / "out")
            self.assertEqual(
                report["production"]["block_status"]["0x21C0"],
                "EXCLUSION_INCOMPLETE",
            )

    def test_wrong_water_artifact_rejects_before_generation(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp)
            water.write_bytes(water.read_bytes() + b"x")
            with self.source_patch(source):
                with self.assertRaisesRegex(production.ProductionError, "ADR 0031 ACWM is invalid"):
                    production.write_output(source, water, Path(tmp) / "out")

    def test_water_metadata_identity_tamper_rejects_after_rehash(self):
        with tempfile.TemporaryDirectory() as tmp:
            water = self.write_water(tmp, word=0x211D, declared_word=0xFFFF)
            with self.assertRaisesRegex(
                production.ProductionError, "metadata identity or bounds",
            ):
                production.read_water_cells(water)

    def test_water_metadata_rejects_reserved_world_edge(self):
        with tempfile.TemporaryDirectory() as tmp:
            water = self.write_water(tmp, word=0xFFFF)
            with self.assertRaisesRegex(
                production.ProductionError, "metadata identity or bounds",
            ):
                production.read_water_cells(water)

    def test_water_sample_rejects_body_index_outside_component_cap(self):
        with tempfile.TemporaryDirectory() as tmp:
            water = self.write_water(tmp, word=0x211D, body_index=999)
            with self.assertRaisesRegex(
                production.ProductionError, "canonical bounded order",
            ):
                production.read_water_cells(water)

    def test_fractional_coverage_can_be_in_the_signed_distance_bank(self):
        with tempfile.TemporaryDirectory() as tmp:
            water = self.write_water(
                tmp, word=0x211D, wet_coordinate=(64, 64), wet_coverage=64,
            )
            cells, _ = production.read_water_cells(water)
        self.assertEqual(cells[(0x211D, 4, 4)], (64, True))

    def test_invalid_water_sample_fails_affected_block_empty(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp, word=0x211D, invalid=True)
            with self.source_patch(source):
                report = production.write_output(source, water, Path(tmp) / "out")
            self.assertEqual(
                report["production"]["block_status"]["0x211D"],
                "EXCLUSION_INCOMPLETE",
            )

    def test_invalid_neighbor_water_sample_fails_center_empty(self):
        center = 0x2120
        invalid_neighbor = 0x2020
        words = {center}
        words.update(
            word for word in contracts._neighbor_landblocks(center)
            if word != contracts.WORLD_BOUNDARY_LANDBLOCK
        )
        source = production.SourceDocument(
            b"s" * 32, b"e" * 32, b"m" * 32, 1,
            {
                word: production.SourceBlock(
                    word, 0, (4,) * 81, (0,) * 81, 0, 0, 0, 0,
                    hashlib.sha256(struct.pack("<I", word)).digest(),
                )
                for word in sorted(words)
            },
            (),
        )
        with tempfile.TemporaryDirectory() as tmp:
            water = self.write_water(tmp, word=invalid_neighbor, invalid=True)
            water_cells, water_hash = production.read_water_cells(water)
            _, _, block_status = production.build_exclusion_for_centers(
                source, {1: "profile/temperate"}, water_cells,
                b"acbr", b"acbo", water_hash, b"c" * 32, b"r" * 32,
                b"p" * 32, proof_centers=(center,),
            )
        self.assertEqual(
            block_status[center], contracts.BlockStatus.EXCLUSION_INCOMPLETE,
        )

    def test_previous_report_identity_and_source_binding_are_verified(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.write_source(tmp)
            water = self.write_water(tmp)
            first = Path(tmp) / "first"
            second = Path(tmp) / "second"
            with self.source_patch(source):
                production.write_output(source, water, first)
                previous = first / "production_report_v1.json"
                report = production.write_output(
                    source, water, second, previous_report=previous,
                )
            regeneration = report["production"]["regeneration_report"]
            self.assertEqual(regeneration["added_count"], 0)
            self.assertEqual(regeneration["removed_count"], 0)
            self.assertGreater(regeneration["unchanged_count"], 0)
            document = json.loads(previous.read_text(encoding="ascii"))
            document["production"]["source_stream_sha256"] = "0" * 64
            del document["report_identity_sha256"]
            document["report_identity_sha256"] = hashlib.sha256(
                production._canonical(document)
            ).hexdigest()
            previous.write_text(json.dumps(document), encoding="ascii")
            with self.source_patch(source):
                with self.assertRaisesRegex(production.ProductionError, "another source generation"):
                    production.write_output(
                        source, water, Path(tmp) / "third", previous_report=previous,
                    )

    def test_profile_document_rejects_overlapping_terrain_types(self):
        document = json.loads((ROOT / production.PROFILE_PATH).read_text(encoding="ascii"))
        document["profiles"][1]["terrain_types"].append(
            document["profiles"][0]["terrain_types"][0]
        )
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "profiles.json"
            path.write_text(json.dumps(document), encoding="ascii")
            with self.assertRaisesRegex(production.ProductionError, "multiple profiles"):
                production.load_profiles(path)

    def test_profile_document_rejects_adr0031_unknown_fluid_or_reserved_types(self):
        document = json.loads((ROOT / production.PROFILE_PATH).read_text(encoding="ascii"))
        document["profiles"][0]["terrain_types"].append(16)
        document["unknown_terrain_types"].remove(16)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "profiles.json"
            path.write_text(json.dumps(document), encoding="ascii")
            with self.assertRaisesRegex(production.ProductionError, "ADR 0031 Unknown"):
                production.load_profiles(path)

    def test_boundary_ambiguous_cell_is_unclassified(self):
        terrain_map, _, _ = production.load_profiles(ROOT / production.PROFILE_PATH)
        terrain = [1 << 2] * 81
        terrain[0] = 10 << 2
        block = production.SourceBlock(
            0x211D, 0, tuple(terrain), tuple([100] * 81), 0, 0, 0, 0, b"x" * 32,
        )
        cells, incomplete = production.classify_block(
            block, terrain_map, {}, set(), set(), set(),
        )
        self.assertFalse(incomplete)
        self.assertEqual(cells[0].profile, "profile/unknown")

    def test_contract_rejects_mismatched_water_identity(self):
        blobs, _ = contracts.build_fixture()
        with self.assertRaisesRegex(contracts.ContractError, "accepted ACWM identity"):
            contracts.validate_semantics(blobs, accepted_water_identity=b"x" * 32)


    def test_p1b_offline_closeout_runs_retail_masks_through_production_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_p1b_case(tmp)
            first = self.build_p1b_report(path)
            second = self.build_p1b_report(path)

        self.assertEqual(first, second)
        self.assertEqual(first["schema"], p1b_closeout.SCHEMA)
        self.assertFalse(first["accepted_artifacts_rewritten"])
        self.assertEqual(first["runtime_ownership"], "not-landed")
        self.assertEqual(
            first["replay_inputs"],
            {
                "acwm_identity_binding": "nominal-contract-allow-list-only",
                "heights_cm": "synthetic-zero",
                "ring_source_masks": "synthetic-empty-no-retail-ring-masks-in-case",
                "source_masks": "retail-case-road-static-building-centers",
                "terrain": (
                    "synthetic-uniform-encoded-terrain-word-4-type-1-profile-temperate"
                ),
                "water": "absent-no-acwm-cells-consulted",
            },
        )
        self.assertEqual(first["summary"]["center_count"], 3)
        self.assertGreater(
            first["summary"]["exclusion_rejected"]
            + first["summary"]["deliberately_sparse"],
            0,
        )
        self.assertEqual(first["summary"]["failed_blocks"], 0)
        self.assertEqual(
            first["semantic_boundary"]["evidence_mode"],
            "scope-declaration-not-per-placement-verification",
        )
        self.assertEqual(
            [row["landblock"] for row in first["centers"]],
            ["0x0101", "0x20BF", "0x22BF"],
        )
        self.assertTrue(
            all(row["suppressed_candidate_count"] > 0 for row in first["centers"]),
        )

    def test_p1b_offline_closeout_rejects_semantic_boundary_drift(self):
        document = self.p1b_case()
        document["semantic_boundary"]["review_required_before_exact_acbr"].remove(
            "landmark"
        )
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_p1b_case(tmp, document)
            with self.assertRaisesRegex(
                p1b_closeout.CloseoutError, "semantic boundary",
            ):
                self.build_p1b_report(path)

    def test_p1b_offline_closeout_rejects_retail_input_identity_drift(self):
        document = self.p1b_case()
        document["retail_source"]["input_sha256"] = hashlib.sha256(b"other").hexdigest()
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_p1b_case(tmp, document)
            with self.assertRaisesRegex(
                p1b_closeout.CloseoutError, "retail source identity",
            ):
                self.build_p1b_report(path)

    def test_p1b_offline_closeout_rejects_source_witness_drift(self):
        document = self.p1b_case()
        row = document["center_source_evidence"]["witness_rows"][0]
        row["road_clearance_mask_hex"] = "0x0000000000000000"
        row["road_clearance_cell_count"] = 0
        row["exclusion_mask_hex"] = "0x0000000000000000"
        row["exclusion_cell_count"] = 0
        with tempfile.TemporaryDirectory() as tmp:
            path = self.write_p1b_case(tmp, document)
            with self.assertRaisesRegex(
                p1b_closeout.CloseoutError, "production road_clearance does not match",
            ):
                self.build_p1b_report(path)

    def test_explicit_proof_centers_require_sorted_complete_rings(self):
        block = production.SourceBlock(
            0x0101, 0, (4,) * 81, (0,) * 81, 0, 0, 0, 0, b"d" * 32,
        )
        source = production.SourceDocument(
            b"s" * 32, b"e" * 32, b"m" * 32, 1, {0x0101: block}, (),
        )
        with self.assertRaisesRegex(production.ProductionError, "unique, and sorted"):
            production._validate_proof_centers(source, (0x0101, 0x0101))
        with self.assertRaisesRegex(production.ProductionError, "lacks its Moore ring"):
            production._validate_proof_centers(source, (0x0101,))
        with self.assertRaisesRegex(production.ProductionError, "absent from the source"):
            production._validate_proof_centers(source, (0x0202,))

    def test_committed_p1b_case_regenerates_the_offline_closeout(self):
        case = json.loads(P1B_CASE.read_text(encoding="ascii"))
        self.assertEqual(case["schema"], p1b_closeout.CASE_SCHEMA)
        # build_report refuses a case whose retail input is not the expected one.
        document = p1b_closeout.build_report(P1B_CASE)
        self.assertEqual(document["summary"]["center_count"], 3)
        self.assertEqual(document["summary"]["failed_blocks"], 0)
        self.assertGreater(
            document["summary"]["exclusion_rejected"]
            + document["summary"]["deliberately_sparse"],
            0,
        )
        self.assertEqual(
            document["semantic_boundary"]["evidence_mode"],
            "scope-declaration-not-per-placement-verification",
        )
        self.assertEqual(
            [row["deliberately_sparse"] for row in document["centers"]],
            [18, 38, 6],
        )
        self.assertTrue(
            all(row["exclusion_rejected"] == 0 for row in document["centers"]),
        )
        self.assertTrue(
            all(
                row["accepted_candidate_count"] > 0
                and row["accepted_candidate_count"]
                + row["suppressed_candidate_count"] == row["candidate_count"]
                for row in document["centers"]
            ),
        )
        self.assertEqual(
            document["replay_inputs"]["ring_source_masks"],
            "synthetic-empty-no-retail-ring-masks-in-case",
        )
        self.assertEqual(
            document["source_case"]["retail_input_sha256"],
            p1b_closeout.EXPECTED_INPUT_SHA256,
        )
        identity = document.pop("report_identity_sha256")
        self.assertEqual(
            identity, hashlib.sha256(p1b_closeout._canonical(document)).hexdigest(),
        )


if __name__ == "__main__":
    unittest.main()
