import copy
import hashlib
import pathlib
import struct
import tempfile
import unittest

from tools.biome import contracts_v1


ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tests" / "biome" / "p0" / "contracts_v1"


class BiomeContractsV1Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.blobs, cls.manifest = contracts_v1.build_fixture()

    def changed_blobs(self, **changes):
        return {**self.blobs, **changes}

    def rebuild(self, name, replacements=None, identities=None):
        parsed = contracts_v1.parse_artifact(self.blobs[name], name)
        replacements = replacements or {}
        sections = []
        for section in parsed.sections:
            payload, count = replacements.get(
                section.kind, (section.payload, section.count)
            )
            sections.append(contracts_v1.Section(
                section.kind, payload, count, section.record_bytes, section.flags
            ))
        return contracts_v1.build_artifact(
            name, identities or parsed.identities, sections
        )

    def rebind_acbd_to_acbx(self, acbx):
        identity = contracts_v1.parse_artifact(
            self.blobs["ACBD"], "ACBD"
        ).identities
        return self.rebuild(
            "ACBD",
            identities=contracts_v1.Identities(
                identity.source, identity.input, identity.registry, identity.bounds,
                identity.water, hashlib.sha256(acbx).digest(), identity.classifier,
                identity.recipe, identity.producer,
            ),
        )

    @staticmethod
    def unpack(blob, name, kind, layout):
        parsed = contracts_v1.parse_artifact(blob, name)
        section = next(row for row in parsed.sections if row.kind == kind)
        return [list(layout.unpack_from(section.payload, offset))
                for offset in range(0, len(section.payload), layout.size)]

    @staticmethod
    def pack(rows, layout):
        return b"".join(layout.pack(*row) for row in rows)

    def test_committed_fixture_validates_and_binds_the_current_acwm(self):
        manifest = contracts_v1.validate_fixture(FIXTURE)
        self.assertEqual(
            manifest["bindings"]["acwm"]["artifact_sha256"],
            contracts_v1.ACWM_IDENTITY,
        )

    def test_regeneration_is_byte_exact(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            generated = contracts_v1.write_fixture(directory)
            self.assertEqual(generated, self.manifest)
            for name, blob in self.blobs.items():
                path = directory / generated["artifacts"][name]["path"]
                self.assertEqual(path.read_bytes(), blob)

    def test_reversed_semantic_input_is_byte_identical(self):
        identities = contracts_v1.parse_artifact(
            self.blobs["ACBX"], "ACBX"
        ).identities
        changed, _summary = contracts_v1._fixture_artifacts(
            identities.source,
            identities.input,
            identities.classifier,
            identities.recipe,
            identities.producer,
            reverse_input=True,
        )
        self.assertEqual(changed, self.blobs)

    def test_common_envelope_magic_hash_and_trailing_tamper_reject(self):
        bad_magic = bytearray(self.blobs["ACBX"])
        bad_magic[0] ^= 1
        with self.assertRaisesRegex(contracts_v1.ContractError, "magic"):
            contracts_v1.parse_artifact(bytes(bad_magic), "ACBX")

        bad_hash = bytearray(self.blobs["ACBX"])
        parsed = contracts_v1.parse_artifact(self.blobs["ACBX"], "ACBX")
        bad_hash[parsed.sections[-1].offset] ^= 1
        with self.assertRaisesRegex(contracts_v1.ContractError, "hash"):
            contracts_v1.parse_artifact(bytes(bad_hash), "ACBX")

        trailing = bytearray(self.blobs["ACBX"] + b"\0" * 8)
        struct.pack_into("<Q", trailing, 16, len(trailing))
        with self.assertRaisesRegex(contracts_v1.ContractError, "trailing"):
            contracts_v1.parse_artifact(bytes(trailing), "ACBX")

    def test_common_directory_duplicate_and_overlap_reject(self):
        duplicate = bytearray(self.blobs["ACBR"])
        second = contracts_v1.COMMON_HEADER_BYTES + contracts_v1.DIRECTORY_BYTES
        struct.pack_into("<H", duplicate, second, 1)
        with self.assertRaisesRegex(contracts_v1.ContractError, "duplicated"):
            contracts_v1.parse_artifact(bytes(duplicate), "ACBR")

        overlap = bytearray(self.blobs["ACBR"])
        first_offset = struct.unpack_from(
            "<Q", overlap, contracts_v1.COMMON_HEADER_BYTES + 8
        )[0]
        struct.pack_into("<Q", overlap, second + 8, first_offset)
        with self.assertRaisesRegex(contracts_v1.ContractError, "gap, overlap"):
            contracts_v1.parse_artifact(bytes(overlap), "ACBR")

    def test_acbo_header_and_bound_identity_tamper_reject(self):
        bad_header = bytearray(self.blobs["ACBO"])
        bad_header[0] ^= 1
        with self.assertRaisesRegex(contracts_v1.ContractError, "header"):
            contracts_v1.parse_acbo(bytes(bad_header))

        changed = bytearray(self.blobs["ACBO"])
        first_bound_offset = contracts_v1.ACBO_HEADER.size + 4 + 32
        changed[first_bound_offset] ^= 1
        record_count = struct.unpack_from("<I", changed, 20)[0]
        record_end = (
            contracts_v1.ACBO_HEADER.size
            + record_count * contracts_v1.ACBO_RECORD.size
        )
        values = list(contracts_v1.ACBO_HEADER.unpack_from(changed))
        values[13] = hashlib.sha256(
            changed[contracts_v1.ACBO_HEADER.size:record_end]
        ).digest()
        changed[:contracts_v1.ACBO_HEADER.size] = contracts_v1.ACBO_HEADER.pack(*values)
        with self.assertRaisesRegex(contracts_v1.ContractError, "BoundId"):
            contracts_v1.parse_acbo(bytes(changed))

    def test_acbr_unknown_and_exact_entries_are_explicit(self):
        rows = self.unpack(
            self.blobs["ACBR"], "ACBR", 2, contracts_v1.CLEARANCE_ENTRY
        )
        self.assertEqual(
            {row[2] for row in rows},
            {contracts_v1.Disposition.UNKNOWN, contracts_v1.Disposition.EXACT},
        )
        self.assertTrue(all(row[6] > 0 and row[8] > 0 for row in rows))

    def test_acbr_unreferenced_semantic_key_rejects(self):
        parsed = contracts_v1.parse_artifact(self.blobs["ACBR"], "ACBR")
        keys = contracts_v1._parse_key_table(
            parsed.sections[0].payload, parsed.sections[0].count
        )
        payload, _indices = contracts_v1._key_table(
            [row.decode("ascii") for row in keys] + ["zz/unreferenced"]
        )
        changed = self.rebuild("ACBR", {1: (payload, len(keys) + 1)})
        changed_acbx_identity = contracts_v1.parse_artifact(
            self.blobs["ACBX"], "ACBX"
        ).identities
        rebuilt_acbx = self.rebuild(
            "ACBX",
            identities=contracts_v1.Identities(
                changed_acbx_identity.source,
                changed_acbx_identity.input,
                hashlib.sha256(changed).digest(),
                  changed_acbx_identity.bounds,
                  changed_acbx_identity.water,
                  changed_acbx_identity.exclusion,
                  changed_acbx_identity.classifier,
                changed_acbx_identity.recipe,
                changed_acbx_identity.producer,
            ),
        )
        changed_acbd_identity = contracts_v1.parse_artifact(
            self.blobs["ACBD"], "ACBD"
        ).identities
        rebuilt_acbd = self.rebuild(
            "ACBD",
            identities=contracts_v1.Identities(
                changed_acbd_identity.source,
                changed_acbd_identity.input,
                hashlib.sha256(changed).digest(),
                  changed_acbd_identity.bounds,
                  changed_acbd_identity.water,
                  hashlib.sha256(rebuilt_acbx).digest(),
                  changed_acbd_identity.classifier,
                changed_acbd_identity.recipe,
                changed_acbd_identity.producer,
            ),
        )
        with self.assertRaisesRegex(contracts_v1.ContractError, "keys are incomplete"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBR=changed, ACBX=rebuilt_acbx, ACBD=rebuilt_acbd
            ))

    def test_acbx_and_acbd_require_exact_acwm_identity(self):
        parsed = contracts_v1.parse_artifact(self.blobs["ACBX"], "ACBX")
        changed_identity = contracts_v1.Identities(
            parsed.identities.source,
            parsed.identities.input,
            parsed.identities.registry,
              parsed.identities.bounds,
              hashlib.sha256(b"wrong-water").digest(),
              parsed.identities.exclusion,
              parsed.identities.classifier,
            parsed.identities.recipe,
            parsed.identities.producer,
        )
        changed = self.rebuild("ACBX", identities=changed_identity)
        with self.assertRaisesRegex(contracts_v1.ContractError, "accepted ACWM"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBX=changed))

    def test_acbd_binds_exact_acbx_bytes(self):
        cells = self.unpack(
            self.blobs["ACBX"], "ACBX", 4, contracts_v1.EXCLUSION_CELL
        )
        cells[0][6] ^= 1
        changed = self.rebuild("ACBX", {
            4: (self.pack(cells, contracts_v1.EXCLUSION_CELL), len(cells)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "exact ACBX"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBX=changed))

    def test_acbx_block_and_water_mask_source_identities_reproduce(self):
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        blocks[0][2] = hashlib.sha256(b"wrong-block").digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "block identity"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        water = next(row for row in masks if row[1] == contracts_v1.MaskClass.WATER)
        water[3] = hashlib.sha256(b"wrong-water-source").digest()
        mask_payload = self.pack(masks, contracts_v1.EXCLUSION_MASK)
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        zones = self.unpack(
            self.blobs["ACBX"], "ACBX", 2, contracts_v1.EXCLUSION_ZONE
        )
        complete = next(
            row for row in blocks
            if row[0] == int(self.manifest["fixture_summary"]["complete_landblock"], 16)
        )
        complete[7] = hashlib.sha256(
            self.pack(zones, contracts_v1.EXCLUSION_ZONE) + mask_payload
        ).digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            3: (mask_payload, len(masks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "bind ACWM"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

    def test_missing_neighbor_forces_exact_fail_empty_fanout(self):
        neighbors = self.unpack(
            self.blobs["ACBX"], "ACBX", 5, contracts_v1.EXCLUSION_NEIGHBOR
        )
        complete_landblock = int(
            self.manifest["fixture_summary"]["complete_landblock"], 16
        )
        neighbor = next(
            row for row in neighbors
            if row[0] == complete_landblock
            and row[2] == contracts_v1.NeighborStatus.PRESENT
        )
        neighbor[2] = contracts_v1.NeighborStatus.MISSING
        neighbor[3] = contracts_v1._domain_hash(
            "MattekarBiomeNeighborV1",
            contracts_v1.parse_artifact(self.blobs["ACBX"], "ACBX").identities.source,
            struct.pack("<III", neighbor[0], neighbor[1], neighbor[2]),
        )
        changed = self.rebuild("ACBX", {
            5: (self.pack(neighbors, contracts_v1.EXCLUSION_NEIGHBOR), len(neighbors)),
        })
        changed_acbd = self.rebind_acbd_to_acbx(changed)
        with self.assertRaisesRegex(contracts_v1.ContractError, "fail-empty"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=changed_acbd
            ))

    def test_incomplete_exclusion_block_cannot_carry_zones(self):
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete_landblock = int(
            self.manifest["fixture_summary"]["complete_landblock"], 16
        )
        next(row for row in blocks if row[0] == complete_landblock)[1] = (
            contracts_v1.BlockStatus.EXCLUSION_INCOMPLETE
        )
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
        })
        changed_acbd = self.rebind_acbd_to_acbx(changed)
        with self.assertRaisesRegex(contracts_v1.ContractError, "fail empty"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=changed_acbd
            ))

    def test_water_bank_and_road_exclusion_cells_are_frozen(self):
        cells = self.unpack(
            self.blobs["ACBX"], "ACBX", 4, contracts_v1.EXCLUSION_CELL
        )
        bits = {cell[4] for cell in cells}
        self.assertIn(1 << contracts_v1.MaskClass.WATER, bits)
        self.assertIn(1 << contracts_v1.MaskClass.BANK, bits)
        self.assertIn(1 << contracts_v1.MaskClass.ROAD, bits)
        self.assertEqual(sorted(cell[5] for cell in cells), [0, 0, 0, 128, 255])

    def test_every_fixture_placement_joins_to_an_unexcluded_acbx_cell(self):
        cells = self.unpack(
            self.blobs["ACBX"], "ACBX", 4, contracts_v1.EXCLUSION_CELL
        )
        by_coordinate = {(row[0], row[1], row[2]): row for row in cells}
        placements = self.unpack(
            self.blobs["ACBD"], "ACBD", 2, contracts_v1.PLACEMENT_RECORD
        )
        self.assertTrue(placements)
        self.assertTrue(all(
            by_coordinate[(row[2], row[4], row[5])][4] == 0
            for row in placements
        ))

        placements[-1][4:6] = [0, 1]
        payload = self.pack(placements, contracts_v1.PLACEMENT_RECORD)
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][7] = hashlib.sha256(payload).digest()
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (payload, len(placements)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "occupies an excluded"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

    def test_zone_and_mask_cell_spans_fail_closed(self):
        zones = self.unpack(
            self.blobs["ACBX"], "ACBX", 2, contracts_v1.EXCLUSION_ZONE
        )
        zones[0][6] += 1
        zone_payload = self.pack(zones, contracts_v1.EXCLUSION_ZONE)
        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete = next(row for row in blocks if row[4] == 1)
        complete[7] = hashlib.sha256(
            zone_payload + self.pack(masks, contracts_v1.EXCLUSION_MASK)
        ).digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            2: (zone_payload, len(zones)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "bounded and contiguous"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        masks[0][4] = 999
        mask_payload = self.pack(masks, contracts_v1.EXCLUSION_MASK)
        zones = self.unpack(
            self.blobs["ACBX"], "ACBX", 2, contracts_v1.EXCLUSION_ZONE
        )
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete = next(row for row in blocks if row[4] == 1)
        complete[7] = hashlib.sha256(
            self.pack(zones, contracts_v1.EXCLUSION_ZONE) + mask_payload
        ).digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            3: (mask_payload, len(masks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "outside the cell"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

        cells = self.unpack(
            self.blobs["ACBX"], "ACBX", 4, contracts_v1.EXCLUSION_CELL
        )
        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        masks[0][4] = 0
        masks[0][6] = hashlib.sha256(
            contracts_v1.EXCLUSION_CELL.pack(*cells[0])
        ).digest()
        mask_payload = self.pack(masks, contracts_v1.EXCLUSION_MASK)
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete = next(row for row in blocks if row[4] == 1)
        complete[7] = hashlib.sha256(
            self.pack(zones, contracts_v1.EXCLUSION_ZONE) + mask_payload
        ).digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            3: (mask_payload, len(masks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "declared exclusion"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

    def test_world_boundary_and_zone_revision_are_identity_bearing(self):
        self.assertEqual(
            contracts_v1._neighbor_landblocks(0x0000)[:4],
            [contracts_v1.WORLD_BOUNDARY_LANDBLOCK] * 4,
        )
        with self.assertRaisesRegex(contracts_v1.ContractError, "outside"):
            contracts_v1._neighbor_landblocks(0xFFFF)
        neighbors = self.unpack(
            self.blobs["ACBX"], "ACBX", 5, contracts_v1.EXCLUSION_NEIGHBOR
        )
        edge = int(self.manifest["fixture_summary"]["edge_world_boundary_landblock"], 16)
        self.assertEqual(
            sum(
                row[0] == edge
                and row[2] == contracts_v1.NeighborStatus.WORLD_BOUNDARY
                for row in neighbors
            ),
            5,
        )

        zones = self.unpack(
            self.blobs["ACBX"], "ACBX", 2, contracts_v1.EXCLUSION_ZONE
        )
        zones[0][3] += 1
        zone_payload = self.pack(zones, contracts_v1.EXCLUSION_ZONE)
        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete = next(row for row in blocks if row[4] == 1)
        complete[7] = hashlib.sha256(
            zone_payload + self.pack(masks, contracts_v1.EXCLUSION_MASK)
        ).digest()
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            2: (zone_payload, len(zones)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "zone identity"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

    def test_all_failed_empty_acbd_is_semantically_valid(self):
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        coverage = []
        for index, block in enumerate(blocks):
            block[1] = contracts_v1.BlockStatus.FAILED_EMPTY
            block[3] = 0
            block[4] = 0
            block[5] = index
            block[7] = hashlib.sha256(b"").digest()
            coverage.append([block[0], 0, 0, 0, 0, 0, 1, 0])
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (b"", 0),
            4: (self.pack(coverage, contracts_v1.COVERAGE_RECORD), len(coverage)),
        })
        summary = contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))
        self.assertEqual(summary["acbd_placement_count"], 0)

    def test_acbd_placement_order_and_containing_landblock_are_enforced(self):
        placements = self.unpack(
            self.blobs["ACBD"], "ACBD", 2, contracts_v1.PLACEMENT_RECORD
        )
        reversed_rows = list(reversed(placements))
        payload = self.pack(reversed_rows, contracts_v1.PLACEMENT_RECORD)
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][7] = hashlib.sha256(payload).digest()
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (payload, len(reversed_rows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "canonical zone"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

        placements = self.unpack(
            self.blobs["ACBD"], "ACBD", 2, contracts_v1.PLACEMENT_RECORD
        )
        placements[0][2] += 1
        payload = self.pack(placements, contracts_v1.PLACEMENT_RECORD)
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][7] = hashlib.sha256(payload).digest()
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (payload, len(placements)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "containing block"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

    def test_every_exclusion_cell_bit_has_mask_provenance(self):
        masks = self.unpack(
            self.blobs["ACBX"], "ACBX", 3, contracts_v1.EXCLUSION_MASK
        )
        masks = [
            row for row in masks if row[1] != contracts_v1.MaskClass.WATER
        ]
        mask_payload = self.pack(masks, contracts_v1.EXCLUSION_MASK)
        zones = self.unpack(
            self.blobs["ACBX"], "ACBX", 2, contracts_v1.EXCLUSION_ZONE
        )
        blocks = self.unpack(
            self.blobs["ACBX"], "ACBX", 1, contracts_v1.EXCLUSION_BLOCK
        )
        complete = next(row for row in blocks if row[4] == 1)
        complete[6] = len(masks)
        complete[7] = hashlib.sha256(
            self.pack(zones, contracts_v1.EXCLUSION_ZONE) + mask_payload
        ).digest()
        failed = next(
            row for row in blocks
            if row[1] == contracts_v1.BlockStatus.EXCLUSION_INCOMPLETE
        )
        failed[5] = len(masks)
        changed = self.rebuild("ACBX", {
            1: (self.pack(blocks, contracts_v1.EXCLUSION_BLOCK), len(blocks)),
            3: (mask_payload, len(masks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "no mask provenance"):
            contracts_v1.validate_semantics(self.changed_blobs(
                ACBX=changed, ACBD=self.rebind_acbd_to_acbx(changed)
            ))

    def test_placement_domain_tag_is_nul_terminated(self):
        preimage = b"fixture-preimage"
        self.assertEqual(
            contracts_v1._placement_key(preimage),
            hashlib.sha256(b"MattekarBiomePlacementV1\0" + preimage).digest(),
        )

    def test_placement_key_and_quality_rank_tamper_reject(self):
        rows = self.unpack(
            self.blobs["ACBD"], "ACBD", 2, contracts_v1.PLACEMENT_RECORD
        )
        rows[0][24] = hashlib.sha256(b"wrong-placement").digest()
        payload = self.pack(rows, contracts_v1.PLACEMENT_RECORD)
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][7] = hashlib.sha256(payload).digest()
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (payload, len(rows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "identity"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

        rows = self.unpack(
            self.blobs["ACBD"], "ACBD", 2, contracts_v1.PLACEMENT_RECORD
        )
        rows[0][25] = hashlib.sha256(b"wrong-rank").digest()
        payload = self.pack(rows, contracts_v1.PLACEMENT_RECORD)
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][7] = hashlib.sha256(payload).digest()
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
            2: (payload, len(rows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "quality rank"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

    def test_failed_block_cannot_gain_a_placement(self):
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][1] = contracts_v1.BlockStatus.FAILED_EMPTY
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "no placements"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

    def test_acbd_coverage_indices_are_exact(self):
        blocks = self.unpack(
            self.blobs["ACBD"], "ACBD", 1, contracts_v1.DRESSING_BLOCK
        )
        blocks[0][5] = 1
        changed = self.rebuild("ACBD", {
            1: (self.pack(blocks, contracts_v1.DRESSING_BLOCK), len(blocks)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "coverage index"):
            contracts_v1.validate_semantics(self.changed_blobs(ACBD=changed))

    def test_micro_and_meso_prototypes_have_no_runtime_owner(self):
        summary = self.manifest["fixture_summary"]
        self.assertEqual(summary["micro_prototype_count"], 1)
        self.assertEqual(summary["meso_prototype_count"], 1)
        prototype = self.manifest["prototype_contract"]
        self.assertEqual(prototype["runtime_components"], 0)
        self.assertFalse(prototype["runtime_ownership_landed"])
        self.assertFalse(prototype["coverage_claimed"])

    def test_numeric_rounding_scale_and_turn_contract(self):
        self.assertEqual(
            [contracts_v1._round_half_away(value)
             for value in (-1.5, -0.5, -0.0, 0.0, 0.5, 1.5)],
            [-2, -1, 0, 0, 1, 2],
        )
        self.assertEqual(contracts_v1._q16_16(1.0), 65536)
        self.assertEqual(contracts_v1._turn_i16(0.5), -16384)
        self.assertEqual(contracts_v1._turn_i16(-0.5), -16384)
        with self.assertRaises(contracts_v1.ContractError):
            contracts_v1._q16_16(float("inf"))

    def test_limits_histories_hism_and_pack_roles_are_explicit(self):
        limits = self.manifest["limits"]
        self.assertEqual(limits["retail_surface_history_entries_unchanged"], 16384)
        self.assertEqual(limits["maximum_commit_microseconds"], 200)
        self.assertEqual(limits["maximum_unknown_object_radius_cm"], 2400)
        self.assertEqual(limits["maximum_added_draw_calls_per_landblock"], 128)
        self.assertEqual(limits["maximum_contact_demand_per_frame"], 512)
        self.assertEqual(limits["maximum_dormant_cpu_microseconds"], 30)
        self.assertEqual(
            self.manifest["hism_contract"]["channels"],
            ["SurfaceSnowHistory", "SurfaceSnowHistoryMode", "Variation01"],
        )
        self.assertEqual(
            set(self.manifest["pack_contract"]["local"]),
            {"ACBO", "ACBX", "ACBD", "ACWM"},
        )
        self.assertEqual(
            self.manifest["classifier_config"]["member_cell_order"],
            "landblock-then-y-then-x",
        )
        self.assertEqual(
            self.manifest["recipe_config"]["candidate_order"],
            "landblock-zone-id-bytes-ascending-layer-species-placement-key",
        )
        self.assertEqual(
            self.manifest["exclusion_contract"]["world_boundary_landblock_sentinel"],
            contracts_v1.WORLD_BOUNDARY_LANDBLOCK,
        )

    def test_p0b_binds_water(self):
        self.assertEqual(
            self.manifest["bindings"]["acwm"]["recipe_sha256"],
            contracts_v1.ACWM_RECIPE_IDENTITY,
        )
        self.assertEqual(
            self.manifest["acceptance"]["production_generation_status"],
            "not-implemented-until-p1",
        )


if __name__ == "__main__":
    unittest.main()
