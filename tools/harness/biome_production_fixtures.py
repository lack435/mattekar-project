"""Shared fixture builders for biome production tests."""

import hashlib
import json
from pathlib import Path
import struct
from unittest import mock
import zlib
from tools.biome import contracts_v1 as contracts
from tools.biome import p1b_offline_closeout_v1 as p1b_closeout
from tools.biome import production_v1 as production
from tools.biome import production_output_v1 as production_output
from tools.biome import scenery_footprints_v1 as scenery_footprints
from tools.water import contracts_v1 as water_contracts


ROOT = Path(__file__).resolve().parents[2]
CLEARANCE_REVIEW = ROOT / "tests/biome/p1b/semantic_clearance_review_v1.json"
P1B_CASE = ROOT / "tests/biome/p1b/offline_closeout_case_v1.json"


class BiomeProductionFixtures:
    def write_scenery(self, directory, masks=None, fine_masks=None, failed=None):
        """ACBF fixture over the proof centers: unspecified fine masks exclude everything."""
        masks = masks or {}
        fine_masks = fine_masks or {}
        failed = failed or {}
        blocks = {}
        for word in production.PROOF_CENTERS:
            if word in failed:
                continue
            blocks[word] = (
                masks.get(word, 0),
                {
                    side: fine_masks.get(side, {}).get(word, (1 << (side * side)) - 1)
                    for side in production.SCENERY_FINE_GRID_SIDES
                },
            )
        path = Path(directory) / "scenery.acbf"
        scenery_footprints.write(
            path, blocks, failed=failed,
            input_sha256=hashlib.sha256(b"scenery-input").digest(),
            source_block_count=len(self.proof_words()), placement_count=1, model_count=1,
        )
        return path

    def write_terrain_control(self, directory, planes_by_word=None):
        planes_by_word = planes_by_word or {}
        side = production.TEMPERATE_COVERAGE_GRID_SIDE
        pixels = side * side
        words = self.proof_words()
        index_bytes = bytearray(len(words) * production.TERRAIN_CONTROL_ENTRY.size)
        payloads = []
        payload_offset = 14 + len(index_bytes)
        for index, word in enumerate(words):
            entry_offset = index * production.TERRAIN_CONTROL_ENTRY.size
            planes = planes_by_word.get(word)
            if planes is None:
                production.TERRAIN_CONTROL_ENTRY.pack_into(
                    index_bytes, entry_offset, word, 0, 0,
                    bytes((1, 1, 0, 0)), 0, 0,
                )
                continue
            index_plane, weight_plane = planes
            self.assertEqual(len(index_plane), pixels * 2)
            self.assertEqual(len(weight_plane), pixels * 2)
            payload = zlib.compress(index_plane + weight_plane, level=9)
            production.TERRAIN_CONTROL_ENTRY.pack_into(
                index_bytes, entry_offset, word, 1, 0, b"\0\0\0\0",
                len(payload), payload_offset,
            )
            payloads.append(payload)
            payload_offset += len(payload)
        path = Path(directory) / "terrain_control.bin"
        path.write_bytes(
            struct.pack("<4sIHI", b"ACTC", 3, side, len(words))
            + index_bytes + b"".join(payloads)
        )
        return path

    def write_water(
        self, directory, *, word=None, invalid=False, declared_word=None,
        wet_coordinate=None, wet_coverage=255, body_index=0, source_identity=None,
    ):
        path = Path(directory) / "water.acwm"
        identities = water_contracts.Identities(
            source_identity or bytes.fromhex(water_contracts.EXPECTED_SOURCE_IDENTITY),
            hashlib.sha256(b"test-registry").digest(),
            hashlib.sha256(b"test-classifier").digest(),
            hashlib.sha256(b"test-mesher").digest(),
            hashlib.sha256(b"test-recipe").digest(),
        )
        metadata = b""
        samples = b""
        metadata_count = 0
        sample_count = 0
        if word is not None:
            block_x, block_y = word >> 8, word & 0xFF
            body_id = hashlib.sha256(b"test-body").digest()
            region_id = water_contracts._region_id(
                identities, body_id, block_x, block_y,
            )
            tile_id = water_contracts._tile_id(identities, region_id, 0, 0)
            rows = []
            for y in range(128):
                for x in range(128):
                    is_invalid = invalid and x == 0 and y == 0
                    is_wet = wet_coordinate == (x, y)
                    coverage = wet_coverage if is_wet else 0
                    distance = 0 if is_wet else -2400
                    sample_key = int.from_bytes(hashlib.sha256(struct.pack(
                        "<32sHH", region_id, x, y,
                    )).digest()[:8], "little")
                    rows.append((sample_key, water_contracts.MASK_SAMPLE_RECORD.pack(
                        sample_key, x, y, int(not is_invalid), coverage,
                        int(is_wet), 0, distance,
                        body_index, 0, 0,
                        (water_contracts.CoverageDisposition.UNKNOWN if is_invalid else
                         water_contracts.CoverageDisposition.MANAGED_EXTERIOR),
                        0, 0, 0,
                    )))
            rows.sort(key=lambda row: row[0])
            samples = b"".join(row for _, row in rows)
            minimum_x = block_x * production.GRID_SIDE * production.CELL_CENTIMETERS
            minimum_y = block_y * production.GRID_SIDE * production.CELL_CENTIMETERS
            metadata = water_contracts.MASK_META_RECORD.pack(
                region_id, body_id, tile_id,
                word if declared_word is None else declared_word,
                128, 1, 0, minimum_x, minimum_y,
                minimum_x + production.GRID_SIDE * production.CELL_CENTIMETERS,
                minimum_y + production.GRID_SIDE * production.CELL_CENTIMETERS,
                len(rows), 128, 255, 2400, hashlib.sha256(samples).digest(),
            )
            metadata_count = 1
            sample_count = len(rows)
        path.write_bytes(water_contracts.build_artifact("ACWM", identities, [
            water_contracts.Section(
                1, metadata, metadata_count, water_contracts.MASK_META_RECORD.size,
            ),
            water_contracts.Section(
                2, samples, sample_count, water_contracts.MASK_SAMPLE_RECORD.size,
            ),
        ]))
        return path

    def p1b_case(self):
        return {
            "center_source_evidence": {
                "building_source_present": True,
                "road_source_present": True,
                "static_source_present": True,
                "witness_rows": [
                    self.p1b_witness(0x0101, road=0x000000010100001C),
                    self.p1b_witness(
                        0x20BF, static=0x06060E07070E0600,
                        building=0x06060E07070E0600,
                    ),
                    self.p1b_witness(
                        0x22BF, static=0x0000000102000000,
                        building=0x0000000100000000,
                    ),
                ],
            },
            "projection_policy": {
                "building_dilation_cells": 1,
                "maximum_placement_xy_reach_meters": 168,
                "road_dilation_cells": 1,
                "static_dilation_cells": production.STATIC_DILATION_CELLS,
            },
            "retail_source": {
                "building_placement_row_count": 15,
                "input_sha256": p1b_closeout.EXPECTED_INPUT_SHA256,
                "placement_projection_row_count": 35,
                "producer_revision": p1b_closeout.SOURCE_EVIDENCE_REVISION,
                "source_block_count": 24,
                "static_object_row_count": 20,
            },
            "revision": p1b_closeout.CASE_REVISION,
            "schema": p1b_closeout.CASE_SCHEMA,
            "semantic_boundary": {
                "exact_source_claims": list(p1b_closeout.EXACT_SOURCE_CLAIMS),
                "review_required_before_exact_acbr": list(p1b_closeout.REVIEW_REQUIRED),
                "structural_portal_is_not_gameplay_portal": True,
                "unknown_policy": (
                    "unreviewed static identities remain Unknown; "
                    "no name or behavior is inferred"
                ),
            },
        }

    def p1b_witness(self, word, *, road=0, static=0, building=0):
        source = production.SourceDocument(
            b"s" * 32, b"e" * 32, b"m" * 32, 1,
            {
                word: production.SourceBlock(
                    word, 0, (4,) * 81, (0,) * 81, road, 0, static, building,
                    b"d" * 32,
                ),
            }, (),
        )
        road_cells = production._global_mask_cells(source, "road_mask", 1)
        static_cells = production._global_mask_cells(source, "static_mask", 0)
        building_cells = production._global_mask_cells(source, "building_mask", 1)
        base_x = (word >> 8) * 8
        base_y = (word & 0xFF) * 8

        def local_mask(cells):
            result = 0
            for y in range(8):
                for x in range(8):
                    if (base_x + x, base_y + y) in cells:
                        result |= 1 << (y * 8 + x)
            return result

        road_clearance = local_mask(road_cells)
        building_clearance = local_mask(building_cells)
        exclusion = road_clearance | static | building_clearance
        masks = {
            "building_clearance": building_clearance,
            "building_footprint": building,
            "exclusion": exclusion,
            "road_clearance": road_clearance,
            "road_source": road,
            "static_footprint": static,
        }
        row = {"complete": True, "landblock": f"0x{word:04X}"}
        for name, mask in masks.items():
            row[f"{name}_cell_count"] = mask.bit_count()
            row[f"{name}_mask_hex"] = f"0x{mask:016X}"
        return row

    def write_p1b_case(self, directory, document=None):
        path = Path(directory) / "offline-closeout-case.json"
        path.write_text(
            json.dumps(document or self.p1b_case(), sort_keys=True), encoding="ascii",
        )
        return path

    def build_p1b_report(self, path):
        return p1b_closeout.build_report(path)

    def proof_words(self):
        words = set()
        for center in production.PROOF_CENTERS:
            words.add(center)
            words.update(
                value for value in contracts._neighbor_landblocks(center)
                if value != contracts.WORLD_BOUNDARY_LANDBLOCK
            )
        return sorted(words)

    def source_bytes(
        self, *, omit=None, raw_water_word=None, static_word=None,
        road_word=None, road_bit=1, building_word=None, building_bit=1,
        terrain_types=None, height_values=None, missing_word=None,
    ):
        terrain_types = terrain_types or {}
        height_values = height_values or {}
        block_rows = []
        for word in self.proof_words():
            if word == omit:
                continue
            missing = word == missing_word
            basis = bytearray(production.BLOCK_PREFIX.pack(
                word, production.BLOCK_SOURCE_MISSING if missing else 0))
            terrain_type = 0 if missing else terrain_types.get(word, 1)
            heights = (0,) * 81 if missing else height_values.get(word, [100] * 81)
            for height in heights:
                basis += production.VERTEX.pack(terrain_type << 2, height, 0)
            road = road_bit if word == road_word else 0
            raw_water = 1 if word == raw_water_word else 0
            static = 1 if word == static_word else 0
            building = building_bit if word == building_word else 0
            basis += struct.pack("<QQQQ", road, raw_water, static, building)
            block_rows.append(bytes(basis) + hashlib.sha256(basis).digest() + struct.pack("<Q", 0))
        geometry = (0, 0, 100, 0, 0, 0, 0, 0, 200, 100, contracts.BoundShape.CIRCLE)
        bound = production.BOUND.pack(
            0x02000001, 0, *geometry, hashlib.sha256(b"fixture-mesh").digest(), 0,
        )
        payload = b"".join(block_rows) + bound
        mesh_hash = hashlib.sha256(bound).digest()
        header = production.HEADER.pack(
            production.MAGIC, 1, 0, production.HEADER.size,
            production.HEADER.size + len(payload), len(block_rows),
            production.BLOCK_RECORD_BYTES, 1, production.BOUND_RECORD_BYTES,
            production.EXPECTED_SOURCE, production.EXPECTED_SOURCE_REPORT,
            production.EXPECTED_RETAIL_SCENERY, production.EXPECTED_STATIC_PLACEMENTS,
            hashlib.sha256(payload).digest(), hashlib.sha256(b"extractor").digest(),
            mesh_hash, 1, 0, 0, 0, 0,
        )
        return header + payload

    def write_source(self, directory, **kwargs):
        Path(directory).mkdir(parents=True, exist_ok=True)
        path = Path(directory) / "source.acbs"
        path.write_bytes(self.source_bytes(**kwargs))
        return path

    def source_patch(self, path):
        return mock.patch.multiple(
            production,
            EXPECTED_SOURCE_STREAM=hashlib.sha256(Path(path).read_bytes()).digest(),
            EXPECTED_EXTRACTOR=hashlib.sha256(b"extractor").digest(),
        )

    def bake_centers(self, source_path, water_path, scenery_path, control_path, centers):
        """Exercise real generation and codecs for only the blocks under test.

        Whole write_output orchestration is covered by the fast synthetic test.
        Coverage/provider tests must not generate every unrelated art study just
        because another region was added to the production rollout.
        """
        with self.source_patch(source_path):
            source = production.read_source(source_path)
        scenery = production.read_scenery_footprints(scenery_path)
        control = production.read_terrain_control(control_path)
        source = production.replace(source, data_sha256=production._sha(
            b"MattekarBiomeProductionInputsV2\0" + source.data_sha256
            + scenery.report_sha256 + control.identity))
        terrain_map, profiles, profile_identity = production.load_profiles(production.PROFILE_PATH)
        classifier = contracts._config_hash("MattekarBiomeProductionClassifierV1",
            production_output._build_classifier_config(profile_identity, scenery, scenery_path))
        recipe = contracts._config_hash("MattekarBiomeProductionRecipeV1",
            production_output._build_recipe_config(control))
        producer = contracts._config_hash("MattekarBiomeProductionProducerV1",
            production_output._build_producer_config(source))
        acbr = production.build_acbr(production.PROVIDER_CLEARANCE_PATH,
            source.data_sha256, classifier, recipe, producer)
        acbo = production.build_acbo(source)
        water_cells, water_hash = production.read_water_cells(water_path)
        acbx, cells, status = production.build_exclusion_for_centers(
            source, terrain_map, water_cells, acbr, acbo, water_hash,
            classifier, recipe, producer, proof_centers=centers,
            scenery_masks=scenery.masks)
        acbd, _, _, _ = production.build_dressing_for_centers(
            source, profiles, acbr, acbo, acbx, water_hash, classifier, recipe,
            producer, cells, status, proof_centers=centers,
            fine_scenery_masks_by_side=scenery.fine_masks, terrain_control=control)
        blobs = {"ACBR": acbr, "ACBO": acbo, "ACBX": acbx, "ACBD": acbd}
        counts = contracts.validate_semantics(blobs, accepted_water_identity=water_hash)
        self.assertEqual(counts["acbx_block_count"], len(centers))
        return blobs, profiles

    def build_reviewed_clearance(self):
        return production.build_acbr(
            CLEARANCE_REVIEW, hashlib.sha256(b"source-input").digest(),
            hashlib.sha256(b"classifier").digest(),
            hashlib.sha256(b"recipe").digest(),
            hashlib.sha256(b"producer").digest(),
        )
