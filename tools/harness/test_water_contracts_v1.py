import hashlib
import pathlib
import struct
import tempfile
import unittest
from unittest import mock

from tools.water import _contracts_codec, contracts_v1


ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURE_PATH = ROOT / "tests" / "water" / "p0" / "contracts_v1"


class WaterContractsV1Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.blobs, cls.manifest = contracts_v1.build_fixture()

    def rebuild(self, name, replacements=None, identities=None):
        parsed = contracts_v1.parse_artifact(self.blobs[name], name)
        replacements = replacements or {}
        sections = []
        for section in parsed.sections:
            payload, count = replacements.get(
                section.kind, (section.payload, section.count)
            )
            sections.append(contracts_v1.Section(
                section.kind, payload, count, section.record_bytes,
                section.flags,
            ))
        return contracts_v1.build_artifact(
            name, identities or parsed.identities, sections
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

    def changed_blobs(self, **changes):
        return {**self.blobs, **changes}

    def test_committed_fixture_validates_against_the_current_source(self):
        manifest = contracts_v1.validate_fixture(FIXTURE_PATH)
        self.assertEqual(
            manifest["identities"]["source_corpus_sha256"],
            contracts_v1.EXPECTED_SOURCE_IDENTITY,
        )
        self.assertEqual(manifest["acceptance"]["composed_p0_status"], "accepted")

    def test_regeneration_is_byte_exact(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            generated = contracts_v1.write_fixture(directory)
            self.assertEqual(generated, self.manifest)
            for name, blob in self.blobs.items():
                path = directory / self.manifest["artifacts"][name]["path"]
                self.assertEqual(path.read_bytes(), blob)

    def test_reversed_semantic_inputs_emit_byte_identical_local_artifacts(self):
        identity = contracts_v1.parse_artifact(
            self.blobs["ACWB"], "ACWB"
        ).identities
        reversed_blobs, _ = contracts_v1._fixture_artifacts(
            identity.source, identity.registry, identity.classifier,
            identity.mesher, identity.recipe, reverse_input=True,
        )
        self.assertEqual(reversed_blobs, {
            name: self.blobs[name] for name in ("ACWB", "ACWT", "ACWM")
        })

    def test_registry_preserves_source_unknowns_and_closed_negative_classes(self):
        summary = self.manifest["registry_summary"]
        self.assertEqual(summary["entry_count"], summary["key_count"])
        self.assertEqual(summary["envcell_surface_entry_count"], 804)
        self.assertEqual(summary["terrain_dispositions"], {
            "NotFluid": 0,
            "OrdinaryWater": 1,
            "SpecialFluid": 0,
            "Unknown": 31,
        })
        self.assertEqual(summary["envcell_surface_dispositions"]["Unknown"], 804)
        self.assertEqual(summary["synthetic_dispositions"], {
            "NotFluid": 1, "OrdinaryWater": 0, "SpecialFluid": 0,
            "Unknown": 3,
        })
        entries = self.unpack(
            self.blobs["ACWR"], "ACWR", 2, contracts_v1.REGISTRY_ENTRY
        )
        sea_slime = next(row for row in entries if row[6] == 23)
        self.assertEqual(sea_slime[3], contracts_v1.RegistryDisposition.UNKNOWN)
        self.assertEqual(sea_slime[4], contracts_v1.SpecialFluid.SEA_SLIME)
        self.assertEqual(sea_slime[5], contracts_v1.RouteCapability.EXISTING_OWNER_ONLY)

    def test_envelope_magic_and_section_hash_tamper_are_rejected(self):
        bad_magic = bytearray(self.blobs["ACWM"])
        bad_magic[0] ^= 0x01
        with self.assertRaisesRegex(contracts_v1.ContractError, "magic or version"):
            contracts_v1.parse_artifact(bytes(bad_magic), "ACWM")
        bad_payload = bytearray(self.blobs["ACWM"])
        bad_payload[-1] ^= 0x01
        with self.assertRaisesRegex(contracts_v1.ContractError, "section hash"):
            contracts_v1.parse_artifact(bytes(bad_payload), "ACWM")

    def test_duplicate_overlap_and_trailing_section_shapes_are_rejected(self):
        duplicate = bytearray(self.blobs["ACWB"])
        second_directory = (
            contracts_v1.HEADER_BYTES + contracts_v1.DIRECTORY_BYTES
        )
        struct.pack_into("<H", duplicate, second_directory, 1)
        with self.assertRaisesRegex(contracts_v1.ContractError, "duplicated, or unsorted"):
            contracts_v1.parse_artifact(bytes(duplicate), "ACWB")

        overlap = bytearray(self.blobs["ACWB"])
        first_offset = struct.unpack_from(
            "<Q", overlap, contracts_v1.HEADER_BYTES + 8
        )[0]
        struct.pack_into("<Q", overlap, second_directory + 8, first_offset)
        with self.assertRaisesRegex(contracts_v1.ContractError, "overlap"):
            contracts_v1.parse_artifact(bytes(overlap), "ACWB")

        trailing = bytearray(self.blobs["ACWB"] + b"\0")
        struct.pack_into("<Q", trailing, 16, len(trailing))
        with self.assertRaisesRegex(contracts_v1.ContractError, "trailing"):
            contracts_v1.parse_artifact(bytes(trailing), "ACWB")

    def test_directory_shape_count_alignment_and_file_caps_are_rejected(self):
        unknown = bytearray(self.blobs["ACWB"])
        struct.pack_into("<H", unknown, contracts_v1.HEADER_BYTES, 99)
        with self.assertRaisesRegex(contracts_v1.ContractError, "unknown"):
            contracts_v1.parse_artifact(bytes(unknown), "ACWB")

        wrong_width = bytearray(self.blobs["ACWB"])
        struct.pack_into("<I", wrong_width, contracts_v1.HEADER_BYTES + 24, 1)
        with self.assertRaisesRegex(contracts_v1.ContractError, "record width"):
            contracts_v1.parse_artifact(bytes(wrong_width), "ACWB")

        too_many = bytearray(self.blobs["ACWB"])
        struct.pack_into(
            "<I", too_many, contracts_v1.HEADER_BYTES + 4,
            contracts_v1.MAX_SECTION_RECORDS + 1,
        )
        with self.assertRaisesRegex(contracts_v1.ContractError, "count"):
            contracts_v1.parse_artifact(bytes(too_many), "ACWB")

        unaligned = bytearray(self.blobs["ACWB"])
        offset = struct.unpack_from(
            "<Q", unaligned, contracts_v1.HEADER_BYTES + 8
        )[0]
        struct.pack_into("<Q", unaligned, contracts_v1.HEADER_BYTES + 8, offset + 1)
        with self.assertRaisesRegex(contracts_v1.ContractError, "alignment"):
            contracts_v1.parse_artifact(bytes(unaligned), "ACWB")

        # parse_artifact reads the cap from its own module (_contracts_codec),
        # so patch the constant where the codec reads it, not the facade alias.
        with mock.patch.object(
                _contracts_codec, "MAX_FILE_BYTES", len(self.blobs["ACWB"]) - 1):
            with self.assertRaisesRegex(contracts_v1.ContractError, "length"):
                contracts_v1.parse_artifact(self.blobs["ACWB"], "ACWB")

    def test_noncanonical_zero_gap_between_sections_is_rejected(self):
        parsed = contracts_v1.parse_artifact(self.blobs["ACWB"], "ACWB")
        insertion = parsed.sections[1].offset
        changed = bytearray(self.blobs["ACWB"][:insertion] + b"\0" * 8 +
                            self.blobs["ACWB"][insertion:])
        struct.pack_into("<Q", changed, 16, len(changed))
        for index in range(1, len(parsed.sections)):
            directory = contracts_v1.HEADER_BYTES + index * contracts_v1.DIRECTORY_BYTES
            offset = struct.unpack_from("<Q", changed, directory + 8)[0]
            struct.pack_into("<Q", changed, directory + 8, offset + 8)
        with self.assertRaisesRegex(contracts_v1.ContractError, "overlap"):
            contracts_v1.parse_artifact(bytes(changed), "ACWB")

    def test_registry_unreferenced_key_is_rejected(self):
        parsed = contracts_v1.parse_artifact(self.blobs["ACWR"], "ACWR")
        keys = contracts_v1._parse_key_table(
            parsed.sections[0].payload, parsed.sections[0].count
        )
        payload, _ = contracts_v1._key_table(
            [row.decode("ascii") for row in keys] + ["fixture/unreferenced"]
        )
        changed = self.rebuild(
            "ACWR", {1: (payload, len(keys) + 1)}
        )
        changed_blobs = {"ACWR": changed}
        registry_hash = hashlib.sha256(changed).digest()
        for name in ("ACWB", "ACWT", "ACWM"):
            identity = contracts_v1.parse_artifact(
                self.blobs[name], name
            ).identities
            changed_blobs[name] = self.rebuild(
                name, identities=contracts_v1.Identities(
                    identity.source, registry_hash, identity.classifier,
                    identity.mesher, identity.recipe,
                )
            )
        with self.assertRaisesRegex(contracts_v1.ContractError, "one-to-one"):
            contracts_v1.validate_contract_semantics(changed_blobs)

    def test_registry_cannot_promote_a_source_unknown_surface(self):
        entries = self.unpack(
            self.blobs["ACWR"], "ACWR", 2, contracts_v1.REGISTRY_ENTRY
        )
        surface = next(
            row for row in entries if row[2] == contracts_v1.KeyKind.ENVCELL_SURFACE
        )
        surface[3] = contracts_v1.RegistryDisposition.ORDINARY_WATER
        surface[4] = contracts_v1.SpecialFluid.NONE
        surface[5] = contracts_v1.RouteCapability.DEDICATED_ELIGIBLE
        changed_registry = self.rebuild("ACWR", {
            2: (self.pack(entries, contracts_v1.REGISTRY_ENTRY), len(entries)),
        })
        registry_hash = hashlib.sha256(changed_registry).digest()
        changed_blobs = {"ACWR": changed_registry}
        for name in ("ACWB", "ACWT", "ACWM"):
            identity = contracts_v1.parse_artifact(
                self.blobs[name], name
            ).identities
            changed_blobs[name] = self.rebuild(
                name, identities=contracts_v1.Identities(
                    identity.source, registry_hash, identity.classifier,
                    identity.mesher, identity.recipe,
                )
            )
        with self.assertRaisesRegex(contracts_v1.ContractError, "disagrees with P0-A"):
            contracts_v1.validate_contract_semantics(changed_blobs)

    def test_registry_override_cannot_duplicate_fixture_identity(self):
        overrides = self.unpack(
            self.blobs["ACWR"], "ACWR", 3, contracts_v1.REGISTRY_OVERRIDE
        )
        overrides.append(list(overrides[0]))
        changed_registry = self.rebuild("ACWR", {
            3: (self.pack(overrides, contracts_v1.REGISTRY_OVERRIDE), len(overrides)),
        })
        registry_hash = hashlib.sha256(changed_registry).digest()
        changed_blobs = {"ACWR": changed_registry}
        for name in ("ACWB", "ACWT", "ACWM"):
            identity = contracts_v1.parse_artifact(
                self.blobs[name], name
            ).identities
            changed_blobs[name] = self.rebuild(
                name, identities=contracts_v1.Identities(
                    identity.source, registry_hash, identity.classifier,
                    identity.mesher, identity.recipe,
                )
            )
        with self.assertRaisesRegex(
                contracts_v1.ContractError, "reviewed override is duplicated"):
            contracts_v1.validate_contract_semantics(changed_blobs)

    def test_local_identity_disagreement_is_rejected(self):
        parsed = contracts_v1.parse_artifact(self.blobs["ACWM"], "ACWM")
        identity = parsed.identities
        changed_identity = contracts_v1.Identities(
            hashlib.sha256(b"different-source").digest(), identity.registry,
            identity.classifier, identity.mesher, identity.recipe,
        )
        changed = self.rebuild("ACWM", identities=changed_identity)
        with self.assertRaisesRegex(contracts_v1.ContractError, "headers disagree"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWM=changed)
            )

    def test_body_identity_and_region_span_tamper_are_rejected(self):
        rows = self.unpack(
            self.blobs["ACWB"], "ACWB", 1, contracts_v1.BODY_RECORD
        )
        rows[0][1] = hashlib.sha256(b"wrong-component-preimage").digest()
        changed = self.rebuild("ACWB", {
            1: (self.pack(rows, contracts_v1.BODY_RECORD), len(rows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "identity does not reproduce"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWB=changed)
            )

        rows = self.unpack(
            self.blobs["ACWB"], "ACWB", 1, contracts_v1.BODY_RECORD
        )
        managed = next(row for row in rows if row[18])
        managed[17] += 1
        changed = self.rebuild("ACWB", {
            1: (self.pack(rows, contracts_v1.BODY_RECORD), len(rows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "region span"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWB=changed)
            )

    def test_triangle_outside_tile_span_is_rejected_after_digest_repair(self):
        metas = self.unpack(
            self.blobs["ACWT"], "ACWT", 1, contracts_v1.TILE_META_RECORD
        )
        triangles = self.unpack(
            self.blobs["ACWT"], "ACWT", 3, contracts_v1.TRIANGLE_RECORD
        )
        meta = metas[0]
        triangles[meta[10]][0] = meta[8] + meta[9]
        triangle_bytes = self.pack(triangles, contracts_v1.TRIANGLE_RECORD)
        start = meta[10] * contracts_v1.TRIANGLE_RECORD.size
        end = start + meta[11] * contracts_v1.TRIANGLE_RECORD.size
        meta[17] = hashlib.sha256(triangle_bytes[start:end]).digest()
        changed = self.rebuild("ACWT", {
            1: (self.pack(metas, contracts_v1.TILE_META_RECORD), len(metas)),
            3: (triangle_bytes, len(triangles)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "outside its tile"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWT=changed)
            )

    def test_invalid_mask_sample_fails_closed_after_digest_repair(self):
        masks = self.unpack(
            self.blobs["ACWM"], "ACWM", 1, contracts_v1.MASK_META_RECORD
        )
        samples = self.unpack(
            self.blobs["ACWM"], "ACWM", 2, contracts_v1.MASK_SAMPLE_RECORD
        )
        mask_index = next(index for index, mask in enumerate(masks)
                          if any(not samples[row][3]
                                 for row in range(mask[6], mask[6] + mask[11])))
        mask = masks[mask_index]
        sample_index = next(row for row in range(mask[6], mask[6] + mask[11])
                            if not samples[row][3])
        samples[sample_index][4] = 1
        sample_bytes = self.pack(samples, contracts_v1.MASK_SAMPLE_RECORD)
        start = mask[6] * contracts_v1.MASK_SAMPLE_RECORD.size
        end = start + mask[11] * contracts_v1.MASK_SAMPLE_RECORD.size
        repaired_digest = hashlib.sha256(sample_bytes[start:end]).digest()
        mask[15] = repaired_digest
        changed_acwm = self.rebuild("ACWM", {
            1: (self.pack(masks, contracts_v1.MASK_META_RECORD), len(masks)),
            2: (sample_bytes, len(samples)),
        })

        regions = self.unpack(
            self.blobs["ACWB"], "ACWB", 2, contracts_v1.REGION_RECORD
        )
        tiles = self.unpack(
            self.blobs["ACWB"], "ACWB", 3, contracts_v1.TILE_INDEX_RECORD
        )
        region = next(row for row in regions if row[0] == mask[0])
        region[13] = repaired_digest
        tiles[region[6]][9] = repaired_digest
        changed_acwb = self.rebuild("ACWB", {
            2: (self.pack(regions, contracts_v1.REGION_RECORD), len(regions)),
            3: (self.pack(tiles, contracts_v1.TILE_INDEX_RECORD), len(tiles)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "not fail-closed"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWB=changed_acwb, ACWM=changed_acwm)
            )

    def test_orphan_mask_sample_is_rejected_by_exact_partition(self):
        samples = self.unpack(
            self.blobs["ACWM"], "ACWM", 2, contracts_v1.MASK_SAMPLE_RECORD
        )
        orphan = list(samples[-1])
        orphan[0] ^= 0xFFFFFFFFFFFFFFFF
        samples.append(orphan)
        changed = self.rebuild("ACWM", {
            2: (self.pack(samples, contracts_v1.MASK_SAMPLE_RECORD), len(samples)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "orphan"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWM=changed)
            )

    def test_region_source_owner_is_a_valid_enum(self):
        regions = self.unpack(
            self.blobs["ACWB"], "ACWB", 2, contracts_v1.REGION_RECORD
        )
        regions[0][5] = 0x1000
        changed = self.rebuild("ACWB", {
            2: (self.pack(regions, contracts_v1.REGION_RECORD), len(regions)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "owner partition"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWB=changed)
            )

    def test_second_seam_outcome_and_cardinal_direction_are_representable(self):
        adjacency = self.unpack(
            self.blobs["ACWB"], "ACWB", 4, contracts_v1.ADJACENCY_RECORD
        )
        adjacency[0][2] = contracts_v1.SeamOutcome.SEAM_TO_DEDICATED
        adjacency[0][3] = contracts_v1.CardinalDirection.EAST
        changed = self.rebuild("ACWB", {
            4: (self.pack(adjacency, contracts_v1.ADJACENCY_RECORD), len(adjacency)),
        })
        contracts_v1.validate_contract_semantics(
            self.changed_blobs(ACWB=changed)
        )

    def test_low_confidence_nonzero_flow_is_rejected(self):
        flows = self.unpack(
            self.blobs["ACWT"], "ACWT", 5, contracts_v1.FLOW_RECORD
        )
        flows[0][2] = 749999
        changed = self.rebuild("ACWT", {
            5: (self.pack(flows, contracts_v1.FLOW_RECORD), len(flows)),
        })
        with self.assertRaisesRegex(contracts_v1.ContractError, "flow confidence"):
            contracts_v1.validate_contract_semantics(
                self.changed_blobs(ACWT=changed)
            )

    def test_identity_preimages_are_stable_and_split_merge_sensitive(self):
        identity = contracts_v1.parse_artifact(
            self.blobs["ACWB"], "ACWB"
        ).identities
        seed = bytes.fromhex("11" * 16)
        component_a = hashlib.sha256(b"component-a").digest()
        component_b = hashlib.sha256(b"component-b").digest()
        body_a = contracts_v1._body_id(identity, seed, component_a)
        self.assertEqual(body_a, contracts_v1._body_id(identity, seed, component_a))
        self.assertNotEqual(body_a, contracts_v1._body_id(identity, seed, component_b))
        region = contracts_v1._region_id(identity, body_a, 4, 7)
        self.assertNotEqual(region, contracts_v1._region_id(identity, body_a, 5, 7))
        tile = contracts_v1._tile_id(identity, region, 0, 0)
        self.assertNotEqual(tile, contracts_v1._tile_id(identity, region, 1, 0))

    def test_identity_collision_and_history_expiry_are_fail_closed(self):
        digest = hashlib.sha256(b"claimed-id").digest()
        claims = {}
        contracts_v1._claim_identity(claims, digest, b"preimage-a", "fixture")
        with self.assertRaisesRegex(contracts_v1.ContractError, "different preimages"):
            contracts_v1._claim_identity(
                claims, digest, b"preimage-b", "fixture"
            )
        old_a = hashlib.sha256(b"old-a").digest()
        old_b = hashlib.sha256(b"old-b").digest()
        new = hashlib.sha256(b"new").digest()
        retained = contracts_v1._expire_identity_history((
            (old_a, new, 85), (old_b, new, 84),
        ), 100)
        self.assertEqual(retained, [(old_a, new, 85)])

    def test_rounding_nonfinite_and_octahedral_vectors_are_enforced(self):
        self.assertEqual(
            [contracts_v1._round_half_away_from_zero(value)
             for value in (-1.5, -0.5, -0.0, 0.5, 1.5)],
            [-2, -1, 0, 1, 2],
        )
        for value in (float("inf"), float("-inf"), float("nan")):
            with self.assertRaisesRegex(contracts_v1.ContractError, "not finite"):
                contracts_v1._round_half_away_from_zero(value)
        for normal in ((0.0, 0.0, 1.0), (1.0, 2.0, 3.0)):
            encoded = contracts_v1._encode_octahedral(*normal)
            decoded = contracts_v1._decode_octahedral(*encoded)
            self.assertEqual(contracts_v1._encode_octahedral(*decoded), encoded)

    def test_mask_fixture_covers_default_partial_full_and_owner_partition(self):
        samples = self.unpack(
            self.blobs["ACWM"], "ACWM", 2, contracts_v1.MASK_SAMPLE_RECORD
        )
        self.assertEqual({row[4] for row in samples}, {0, 128, 255})
        invalid = [row for row in samples if not row[3]]
        valid = [row for row in samples if row[3]]
        self.assertTrue(invalid)
        self.assertTrue(all(
            row[4] == 0 and row[5] == 0 and row[6] == 0 and
            row[11] == contracts_v1.CoverageDisposition.UNKNOWN
            for row in invalid
        ))
        self.assertTrue(all(
            row[11] == contracts_v1.CoverageDisposition.MANAGED_EXTERIOR
            for row in valid
        ))
        self.assertEqual(
            self.manifest["numeric_contract"]["coverage"], {
                "base_water": "255-blend",
                "both_water": 255,
                "neither_water": 0,
                "overlay_water": "blend",
                "range": [0, 255],
            },
        )
        bodies = self.unpack(
            self.blobs["ACWB"], "ACWB", 1, contracts_v1.BODY_RECORD
        )
        coverage = self.unpack(
            self.blobs["ACWB"], "ACWB", 5, contracts_v1.COVERAGE_RECORD
        )
        for body, row in zip(bodies, coverage):
            self.assertEqual(row[1], body[8])
            if body[18]:
                self.assertEqual(row[2], body[18])
                self.assertEqual((row[5], row[6]), (body[18], 0))
            else:
                self.assertEqual(row[2], 0)
                self.assertEqual((row[5], row[6]), (0, 0))

    def test_limits_ownership_and_reference_boundary_are_explicit(self):
        limits = self.manifest["limits"]
        self.assertEqual(limits["terrain_restore_ack_deadline_ms"], 250)
        self.assertEqual(limits["underwater_uncertainty_lower_bound_cm"], 25)
        self.assertEqual(limits["artifact_file_bytes"], 512 * 1024 * 1024)
        self.assertEqual(limits["maximum_tiles_per_region"], 1)
        self.assertEqual(limits["maximum_reflection_allocations"], 1)
        self.assertEqual(
            self.manifest["identity_contract"][
                "history_expiry_successful_generations"
            ], 16,
        )
        self.assertEqual(
            self.manifest["ownership_contract"]["unsupported_route"],
            "ExistingOwnerUnsupported-without-owner-bit",
        )
        self.assertEqual(
            self.manifest["acceptance"]["production_generation_status"],
            "not-implemented-until-p1",
        )

    def test_p4c_class_accept_or_defer_policy_covers_every_class(self):
        # ADR 0031 P4C accept-or-defer policy: Ocean/Lake/River/Pond/Wetland are dedicated-eligible
        # (accept); Interior/Special/Unknown are deferred to their existing owner. Every class has a
        # disposition and a nonempty reason, and the two sets partition all eight classes.
        accept_classes = {
            contracts_v1.BodyClass.OCEAN_COASTAL,
            contracts_v1.BodyClass.LAKE,
            contracts_v1.BodyClass.RIVER_STREAM,
            contracts_v1.BodyClass.POND_POOL,
            contracts_v1.BodyClass.WETLAND_SHALLOW,
        }
        defer_classes = {
            contracts_v1.BodyClass.INTERIOR,
            contracts_v1.BodyClass.SPECIAL_FLUID,
            contracts_v1.BodyClass.UNKNOWN,
        }
        self.assertEqual(
            contracts_v1.DEDICATED_ELIGIBLE_CLASSES | contracts_v1.DEFERRED_CLASSES,
            set(contracts_v1.BodyClass),
        )
        self.assertFalse(
            contracts_v1.DEDICATED_ELIGIBLE_CLASSES & contracts_v1.DEFERRED_CLASSES
        )
        for body_class in contracts_v1.BodyClass:
            disposition, reason = contracts_v1.class_disposition(body_class)
            self.assertTrue(reason)
            if body_class in accept_classes:
                self.assertTrue(contracts_v1.is_dedicated_eligible(body_class))
                self.assertEqual(disposition, "accept")
            else:
                self.assertIn(body_class, defer_classes)
                self.assertFalse(contracts_v1.is_dedicated_eligible(body_class))
                self.assertEqual(disposition, "defer")
        # Wetland is accepted with minimal displacement (owner-confirmed decision).
        self.assertTrue(
            contracts_v1.is_dedicated_eligible(contracts_v1.BodyClass.WETLAND_SHALLOW)
        )
        # Accepts an int as well as an enum.
        self.assertTrue(contracts_v1.is_dedicated_eligible(2))
        self.assertFalse(contracts_v1.is_dedicated_eligible(255))


if __name__ == "__main__":
    unittest.main()
