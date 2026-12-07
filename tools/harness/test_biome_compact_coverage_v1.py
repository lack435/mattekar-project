import hashlib
import math
import re
from pathlib import Path
import struct
import tempfile
import unittest
import zlib
from unittest import mock

from tools.biome import compact_coverage_v1 as compact
from tools.biome import contracts_v1 as contracts
from tools.biome import production_v1 as production


def make_artifact() -> bytes:
    word = 0xA0A0
    base_z = -120
    mask = bytearray(compact.MASK_BYTES)
    mask[0] = 0b00000101
    heights = struct.pack("<2H", 0, 321)
    frames = bytes(compact.SURFACE_FRAME_BYTES)
    payload = bytes(mask) + frames + heights
    block_hash = hashlib.sha256(struct.pack("<IiI", word, base_z, 2) + payload).digest()
    entry = compact.ENTRY.pack(
        word, base_z, 2, 0, compact.MASK_BYTES + compact.SURFACE_FRAME_BYTES, len(heights), block_hash,
        compact.ENTRY_FLAG_COMPLETE, 0,
    )
    payload_offset = compact.HEADER.size + compact.ENTRY.size
    file_bytes = payload_offset + len(payload)
    header = compact.HEADER.pack(
        compact.MAGIC, compact.VERSION, compact.HEADER.size, file_bytes,
        word, 1, compact.GRID_SIDE, 1, compact.RECIPE_REVISION,
        compact.ENTRY.size, payload_offset,
        bytes.fromhex("11" * 32), bytes.fromhex("22" * 32),
        bytes.fromhex("33" * 32), hashlib.sha256(payload).digest(),
    )
    return header + entry + payload


class CompactCoverageV1Tests(unittest.TestCase):
    def parse_bytes(self, data: bytes):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "coverage.acbc"
            path.write_bytes(data)
            return compact.parse(path)

    def test_region_words_are_canonical_and_bounded(self):
        self.assertEqual(compact.region_words(0xA0A0, 2), (0xA0A0, 0xA0A1, 0xA1A0, 0xA1A1))
        with self.assertRaises(compact.CompactCoverageError):
            compact.region_words(0xFEFE, 2)
        self.assertEqual(len(compact.region_words(0x0000, compact.WORLD_SIDE)), 65025)
        with self.assertRaises(compact.CompactCoverageError):
            compact.region_words(0x0000, compact.WORLD_SIDE + 1)
        with self.assertRaises(compact.CompactCoverageError):
            compact.region_words(0x0100, compact.WORLD_SIDE)

    def test_parent_admission_rejects_sparse_path_settlement_cells(self):
        block = production.SourceBlock(
            0xA0A0, 0, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32),
        )
        admitted = compact._parent_admitted(
            block,
            {(0xA0 * 8, 0xA0 * 8)},
        )
        # Every cell of a complete block may hold something (a building cell its town lawn and
        # uncut patches); outside an uncut patch the building cell's own ground holds no long grass.
        self.assertTrue(all(admitted))
        with mock.patch.object(production, "_temperate_coverage_noise", return_value=.5):
            self.assertFalse(admitted.admits(1200, 1200))

    def test_settlement_keepout_rounds_and_feathers_and_crosses_block_edges(self):
        # Regression: the keepout bared whole dilated 24 m cells, leaving hard grid-aligned squares.
        block = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
        # A building in the eastern neighbour's first column, level with this block's cell row 3.
        admission = compact._parent_admitted(block, {(0xA1 * 8, 0xA0 * 8 + 3)})
        self.assertTrue(all(admission))
        inner, outer = compact.SETTLEMENT_CLEAR_INNER_CM, compact.SETTLEMENT_CLEAR_OUTER_CM
        wobble = compact.SETTLEMENT_CLEAR_WOBBLE_CM
        edge, row = compact.BLOCK_CM, 3 * 2400 + 1200
        # Outside an uncut patch (no town-care noise) the keepout clears the long grass.
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            self.assertFalse(admission.admits(edge - (inner - wobble) + 10, row))
            self.assertTrue(admission.admits(edge - (outer + wobble) - 10, row))
            band = [admission.admits(x, y) for x in range(edge - outer, edge - inner, 50)
                    for y in range(row - 600, row + 600, 50)]
            self.assertTrue(any(band) and not all(band))
        # The clear ground is round, not square: 22 m out along x is still inside the margin,
        # but 22 m out along both axes past the building cell's corner (31 m away) is open.
        corner_y = 3 * 2400
        with mock.patch.object(production, "_temperate_coverage_noise", return_value=.5):
            straight = [admission.admits(edge - 2200, row + y) for y in range(-600, 600, 10)]
            self.assertFalse(all(straight))
            self.assertTrue(admission.admits(edge - 2200, corner_y - 2200))
        # A building cell holds no long grass outside an uncut patch, a little inside a full one
        # (the full care there keeps TOWN_UNCUT_KEPT of it, and then cuts most of that), and an
        # incomplete block admits nowhere. Every other kit keeps the keepout exactly.
        own = compact._parent_admitted(block, {(0xA0 * 8, 0xA0 * 8)})
        points = [(x, y) for x in range(100, 2400, 23) for y in range(100, 2400, 23)]
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            self.assertFalse(any(own.admits(x, y, long_grass=True) for x, y in points))
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=1.0):
            self.assertFalse(any(own.admits(x, y) for x, y in points))
            uncut = sum(own.admits(x, y, long_grass=True) for x, y in points) / len(points)
            self.assertGreater(uncut, 0.0)
            self.assertLess(uncut, compact.TOWN_UNCUT_SHARE * compact.TOWN_UNCUT_KEPT)
        flagged = production.SourceBlock(0xA0A0, 1, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
        self.assertFalse(compact._parent_admitted(flagged, set()).admits(9600, 9600))

    def test_road_buffer_does_not_override_compact_terrain_profile(self):
        word = 0xA0A0
        block = production.SourceBlock(
            word, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32),
        )
        source = production.SourceDocument(
            bytes(32), bytes(32), bytes(32), 1, {word: block}, (),
        )
        roads, statics, semantics = production.coarse_classification_cells(source)
        terrain_map = {0: "profile/temperate"}
        coarse, _ = production.classify_block(
            block, terrain_map, {}, roads, statics, semantics,
        )
        self.assertEqual(coarse[0].profile, "profile/settlement")
        self.assertEqual(coarse[1].profile, "profile/settlement")
        admitted = compact._parent_admitted(block, semantics)
        self.assertTrue(all(admitted))
        # A building/interaction cell overlapping that road remains excluded.
        semantics.add((0xA0 * 8, 0xA0 * 8))
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            self.assertFalse(compact._parent_admitted(block, semantics).admits(1200, 1200))
        mixed = production.SourceBlock(
            word, 0, (21 << 2,) + (0,) * 80, (0,) * 81, 1, 0, 0, 0, bytes(32),
        )
        self.assertTrue(compact._parent_admitted(mixed, set())[0])

    def test_compact_worker_still_applies_fine_road_water_and_scenery_masks(self):
        word = 0xA0A0
        block = production.SourceBlock(
            word, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32),
        )
        parents = compact._parent_admitted(block, set())

        def build(uniform, scenery_mask=0):
            control = production.TerrainControl(
                b"", 128, {
                    (x << 8) | y: production.TerrainControlEntry(0, uniform, 0, 0)
                    for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)
                }, bytes(32),
            )
            with mock.patch.object(compact, "_WORKER_CONTROL", control):
                return compact._build_block((word, block, parents, scenery_mask))

        with mock.patch.object(production, "_temperate_coverage_noise", return_value=1.0):
            grass = build(bytes((3, 3, 0, 0)))
            road = build(bytes((3, 3, 0, 255)))
            water = build(bytes((16, 16, 0, 0)))
            obsidian = build(bytes((6, 6, 0, 0)))
            unknown = build(bytes((31, 31, 0, 0)))
            scenery = build(bytes((3, 3, 0, 0)), (1 << (128 * 128)) - 1)
        self.assertEqual(grass[5], 128 * 128)
        self.assertLess(road[5], grass[5] * 0.15)
        self.assertEqual(water[5], 0)
        self.assertEqual(obsidian[5], 0)
        self.assertEqual(unknown[5], 0)
        self.assertEqual(scenery[5], 0)

    def test_semibarren_hillsides_carry_short_grass_unless_volcanic_and_cliffs_stay_bare(self):
        word = 0xA0A0

        def build(uniform, rise_per_cell=0):
            heights = tuple(x * rise_per_cell for x in range(9) for _y in range(9))
            block = production.SourceBlock(word, 0, (0,) * 81, heights, 1, 0, 0, 0, bytes(32))
            control = production.TerrainControl(
                b"", 128, {
                    (x << 8) | y: production.TerrainControlEntry(0, uniform, 0, 0)
                    for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)
                }, bytes(32),
            )
            with mock.patch.object(compact, "_WORKER_CONTROL", control):
                return compact._build_block((word, block, compact._parent_admitted(block, set()), 0))[5]

        with mock.patch.object(production, "_temperate_coverage_noise", return_value=1.0):
            # Regression: SemiBarrenRock (14) hills had no short grass beside grassy flats.
            self.assertEqual(build(bytes((14, 14, 0, 0))), 128 * 128)
            # A trace of dry ash makes the block volcanic: 14 is transition rock there.
            self.assertEqual(build(bytes((14, 26, 1, 0))), 0)
            # A 45 degree hillside keeps every tuft; a 63 degree cliff keeps none.
            self.assertEqual(build(bytes((3, 3, 0, 0)), 2400), 128 * 128)
            self.assertEqual(build(bytes((3, 3, 0, 0)), 4800), 0)

    def test_fine_palette_ignores_zero_weight_and_rejects_unsupported_surfaces(self):
        self.assertTrue(compact._fine_terrain_admitted((3, 31, 0, 0)))
        self.assertTrue(compact._fine_terrain_admitted((31, 3, 255, 0)))
        self.assertTrue(compact._fine_terrain_admitted((3, 21, 128, 0)))
        self.assertTrue(compact._fine_terrain_admitted((3, 5, 128, 0)))
        self.assertFalse(compact._fine_terrain_admitted((3, 31, 128, 0)))
        self.assertFalse(compact._fine_terrain_admitted((10, 10, 0, 0)))

    def test_mixed_parent_keeps_grass_and_fine_obsidian_edge_at_both_control_resolutions(self):
        word = 0xA0A0
        block = production.SourceBlock(
            word, 0, (6 << 2,) + (3 << 2,) * 80, (0,) * 81,
            0, 0, 0, 0, bytes(32),
        )
        parents = compact._parent_admitted(block, set())
        for resolution in (128, 256):
            # A grass/obsidian edge inside the first 24m mixed parent; all rows
            # carry the same pattern so control-grid scaling is directly testable.
            indices = bytes((3, 6)) * (resolution * resolution)
            weights = b"".join(bytes((0 if x < resolution // 16 else
                                      128 if x < resolution // 8 else 255, 0))
                               for y in range(resolution) for x in range(resolution))
            payload = zlib.compress(indices + weights)
            entries = {(x << 8) | y: production.TerrainControlEntry(0, bytes((3, 3, 0, 0)), 0, 0)
                       for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)}
            entries[word] = production.TerrainControlEntry(1, b"", len(payload), 0)
            control = production.TerrainControl(payload, resolution, entries, bytes(32))
            with mock.patch.object(compact, "_WORKER_CONTROL", control), \
                    mock.patch.object(production, "_temperate_coverage_noise", return_value=1.0):
                result = compact._build_block((word, block, parents, 0))
            mask = int.from_bytes(result[2], "little")
            count = lambda lo, hi: sum(bool(mask & (1 << (y * 128 + x)))
                                       for y in range(128) for x in range(lo, hi))
            self.assertEqual(count(0, 8), 8 * 128)
            self.assertGreater(count(8, 16), 0)
            self.assertLess(count(8, 16), 8 * 128)
            self.assertEqual(count(16, 128), 0)
        # Edge dithering is sampled in control-texel space; exact random edge
        # positions can differ, but the full grass and bare core cannot move.

    def test_mixed_water_parent_keeps_dry_grass_outside_the_six_meter_bank(self):
        word = 0xA0A0
        block = production.SourceBlock(
            word, 0, (16 << 2,) + (3 << 2,) * 80, (0,) * 81,
            0, 1, 0, 0, bytes(32),
        )
        resolution = 128
        # Dry shore soil remains eligible; it is the water/bank mask that owns
        # the exclusion, rather than a blanket ban on a mixed soil/water cell.
        indices = bytes((5, 16)) * (resolution * resolution)
        weights = b"".join(bytes((0 if x < 8 else 255, 0))
                           for y in range(resolution) for x in range(resolution))
        payload = zlib.compress(indices + weights)
        entries = {(x << 8) | y: production.TerrainControlEntry(0, bytes((3, 3, 0, 0)), 0, 0)
                   for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)}
        entries[word] = production.TerrainControlEntry(1, b"", len(payload), 0)
        control = production.TerrainControl(payload, resolution, entries, bytes(32))
        with mock.patch.object(compact, "_WORKER_CONTROL", control), \
                mock.patch.object(production, "_temperate_coverage_noise", return_value=1.0):
            result = compact._build_block((word, block, compact._parent_admitted(block, set()), 0))
        mask = int.from_bytes(result[2], "little")
        self.assertEqual(result[5], 4 * 128)
        self.assertTrue(all(bool(mask & (1 << (y * 128 + x))) == (x < 4)
                            for y in range(128) for x in range(128)))

    def test_default_region_includes_every_original_preview_location(self):
        words = compact.region_words(0xA0A0)
        self.assertTrue({0xAEAD, 0xAEAE, 0xAFAD, 0xAFAE, 0xAFAF, 0xB0AE} <= set(words))

    def test_a_regions_forest_accents_open_the_coverage(self):
        word = 0xA0A0
        block = production.SourceBlock(
            word, 0, (3 << 2,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32),
        )
        control = production.TerrainControl(b"", 128, {}, bytes(32))
        clearing = (compact.corner_accents.MACRO_ORDINAL_BASE, 1, 9600, 9600)  # one moss rock
        from tools.biome import family_dressing_compositions_v1 as compositions
        from tools.harness.test_biome_ground_cover_bake_v1 import fields

        def coverage(steering):
            with mock.patch.object(compact, "_WORKER_CONTROL", control),                     mock.patch.object(compact, "_WORKER_FIELDS", steering),                     mock.patch.object(compositions, "forest_accent_rows",
                                      side_effect=lambda *args: ([], (clearing,) if args[4] else (), 0)),                     mock.patch.object(production, "_temperate_control_sample", return_value=(3, 3, 0, 0)),                     mock.patch.object(production, "_temperate_coverage_masked", return_value=False),                     mock.patch.object(production, "_temperate_coverage_noise", return_value=1.0):
                return compact._build_block((word, block, compact._parent_admitted(block, set()), 0))

        plain = coverage(None)
        opened = coverage(fields(("kit/temperate-forest-accent.density", 1.0)))
        opened_mask = int.from_bytes(opened[2], "little")
        plain_mask = int.from_bytes(plain[2], "little")
        self.assertLess(opened[5], plain[5])
        self.assertEqual(opened_mask & plain_mask, opened_mask)

    def test_cpp_reconstruction_contract_matches_producer_constants(self):
        header = (compact.ROOT / (
            "ue/Plugins/AcBridge/Source/AcBridge/Public/"
            "AcBiomeCompactCoverageArtifact.h"
        )).read_text(encoding="ascii")
        def constant(name):
            return float(re.search(rf"\b{name} = ([0-9.]+);", header).group(1))

        self.assertEqual(constant("RecipeRevision"),
                         compact.RECIPE_REVISION)
        self.assertEqual(constant("JitterMaximumCm"),
                         production.TEMPERATE_COVERAGE_JITTER_MAX_CM)
        self.assertEqual(constant("MinimumScale"), production.TEMPERATE_COVERAGE_MIN_SCALE)
        self.assertEqual(constant("MaximumScale"), production.TEMPERATE_COVERAGE_MAX_SCALE)

    def test_reconstruction_golden_vector(self):
        seed = contracts._domain_hash(
            "MattekarTemperateCoverageCandidateV1",
            production.EXPECTED_SOURCE,
            struct.pack("<IHH", 0xA0A0, 0, 0),
        )
        jitter_span = production.TEMPERATE_COVERAGE_JITTER_MAX_CM * 2 + 1
        local_x = 75 + int.from_bytes(seed[0:2], "little") * jitter_span // 65536 - 58
        local_y = 75 + int.from_bytes(seed[2:4], "little") * jitter_span // 65536 - 58
        scale = contracts._q16_16(
            production.TEMPERATE_COVERAGE_MIN_SCALE
            + seed[8] / 255.0
            * (production.TEMPERATE_COVERAGE_MAX_SCALE - production.TEMPERATE_COVERAGE_MIN_SCALE)
        )
        yaw = contracts._turn_i16(int.from_bytes(seed[9:11], "little") / 65536.0 - 0.5)
        self.assertEqual((local_x, local_y, scale, yaw), (39, 76, 68507, -133))

    def test_parse_accepts_canonical_mask_and_height_stream(self):
        metadata, blocks = self.parse_bytes(make_artifact())
        self.assertEqual(metadata["origin_word"], 0xA0A0)
        self.assertEqual(blocks[0][0:3], (0xA0A0, -120, 2))
        self.assertEqual(blocks[0][4], (0, 321))
        self.assertEqual(blocks[0][5], bytes(compact.SURFACE_FRAME_BYTES))
        self.assertEqual(blocks[0][6], compact.ENTRY_FLAG_COMPLETE)

    def test_parse_incomplete_block_must_be_empty_and_unknown_flags_reject(self):
        def with_flags(flags, mask_byte=0b00000101, accepted=2):
            data = bytearray(make_artifact())
            entry = list(compact.ENTRY.unpack_from(data, compact.HEADER.size))
            entry[2] = accepted
            entry[7] = flags
            payload_offset = compact.HEADER.size + compact.ENTRY.size
            data[payload_offset] = mask_byte
            heights = data[payload_offset + compact.MASK_BYTES + compact.SURFACE_FRAME_BYTES:]
            if accepted == 0:
                del data[payload_offset + compact.MASK_BYTES + compact.SURFACE_FRAME_BYTES:]
                entry[5] = 0
                struct.pack_into("<Q", data, 12, len(data))
            payload = bytes(data[payload_offset:])
            entry[6] = hashlib.sha256(struct.pack("<IiI", entry[0], entry[1], accepted) + payload).digest()
            compact.ENTRY.pack_into(data, compact.HEADER.size, *entry)
            data[144:176] = hashlib.sha256(payload).digest()
            return bytes(data)

        _, blocks = self.parse_bytes(with_flags(compact.ENTRY_FLAG_INCOMPLETE, mask_byte=0, accepted=0))
        self.assertEqual(blocks[0][2], 0)
        self.assertEqual(blocks[0][6], compact.ENTRY_FLAG_INCOMPLETE)
        # An incomplete block may not admit anything; unknown flags fail closed.
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(with_flags(compact.ENTRY_FLAG_INCOMPLETE))
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(with_flags(4))

    def test_baked_frames_match_both_triangles_and_ground_plane(self):
        # Noncoplanar corners exercise both diagonal rules and both triangles.
        block = production.SourceBlock(
            0xA0A0, 0, (0,) * 81,
            tuple(200 * x - 800 * y + 75 * x * y for x in range(9) for y in range(9)),
            0, 0, 0, 0, bytes(32),
        )
        frames = compact._surface_frames(block)
        self.assertEqual(len(frames), 520)
        splits = int.from_bytes(frames[:compact.SPLIT_BYTES], "little")
        visited = set()
        for cy in range(8):
            for cx in range(8):
                cell = cy * 8 + cx
                split = bool(splits & (1 << cell))
                self.assertEqual(split, production._terrain_split(block.word, cx, cy))
                for lx, ly in ((150, 300), (2100, 2300), (2200, 100), (1200, 1200)):
                    first = lx + ly <= 2400 if split else ly <= lx
                    visited.add((split, first))
                    pitch, roll = struct.unpack_from(
                        "<hh", frames, compact.SPLIT_BYTES + (cell * 2 + int(not first)) * 4,
                    )
                    gx, gy = production._terrain_gradient(block, cx * 2400 + lx, cy * 2400 + ly)
                    self.assertEqual((pitch, roll), production._surface_orientation(gx, gy))
                    # UE reflects AC Y: transformed local up must be (-gx, gy, 2400).
                    p, r = pitch * math.tau / 32768, roll * math.tau / 32768
                    up = (-math.sin(p) * math.cos(r), math.sin(r), math.cos(p) * math.cos(r))
                    length = math.sqrt(gx * gx + gy * gy + 2400 * 2400)
                    expected = (-gx / length, gy / length, 2400 / length)
                    self.assertLess(max(abs(a - b) for a, b in zip(up, expected)), 0.0002)
        self.assertEqual(visited, {(False, False), (False, True), (True, False), (True, True)})

    def test_parse_rejects_pre_orientation_version_and_missing_frames(self):
        old = bytearray(make_artifact())
        struct.pack_into("<I", old, 4, 2)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(old)
        missing = bytearray(make_artifact())
        struct.pack_into("<I", missing, compact.HEADER.size + 16, compact.MASK_BYTES)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(missing)

    def test_parse_rejects_wrong_recipe_zero_identity_and_block_outside_region(self):
        wrong_recipe = bytearray(make_artifact())
        struct.pack_into("<I", wrong_recipe, 32, compact.RECIPE_REVISION + 1)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(wrong_recipe)
        zero_identity = bytearray(make_artifact())
        zero_identity[48:80] = bytes(32)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(zero_identity)
        outside = bytearray(make_artifact())
        entry = list(compact.ENTRY.unpack_from(outside, compact.HEADER.size))
        entry[0] = 0xA0A1
        payload = bytes(outside[compact.HEADER.size + compact.ENTRY.size:])
        entry[6] = hashlib.sha256(struct.pack("<IiI", entry[0], entry[1], entry[2]) + payload).digest()
        compact.ENTRY.pack_into(outside, compact.HEADER.size, *entry)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(outside)

    def test_parse_rejects_corrupt_payload(self):
        data = bytearray(make_artifact())
        data[-1] ^= 0x01
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(data)

    def test_parse_rejects_noncanonical_or_trailing_payload(self):
        data = bytearray(make_artifact())
        entry_offset = compact.HEADER.size
        values = list(compact.ENTRY.unpack_from(data, entry_offset))
        values[3] = 1
        compact.ENTRY.pack_into(data, entry_offset, *values)
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(data)

        trailing = bytearray(make_artifact())
        trailing.extend(b"x")
        struct.pack_into("<Q", trailing, 12, len(trailing))
        with self.assertRaises(compact.CompactCoverageError):
            self.parse_bytes(trailing)


class BakeFastPathTests(unittest.TestCase):
    """The bake's two precomputed fast paths must answer exactly what the per-point scans
    they replaced answered, at the places where they could differ: block seams, the world
    edge, and a clearings tuple swapped for another."""

    def test_water_bank_plane_matches_the_per_texel_scan_across_block_and_world_edges(self):
        word = 0x0100  # block_y == 0: the south neighbour is outside the world
        resolution = 64
        bank = 2
        # Centre block: land with a two-texel water strip; east neighbour all water.
        indices = b"".join(bytes((0x10, 0x10)) if 30 <= x < 32 else bytes((3, 3))
                           for y in range(resolution) for x in range(resolution))
        weights = bytes((0, 0)) * (resolution * resolution)
        payload = zlib.compress(indices + weights)
        entries = {(x << 8) | y: production.TerrainControlEntry(0, bytes((3, 3, 0, 0)), 0, 0)
                   for x in range(0, 3) for y in range(0, 2)}
        entries[0x0200] = production.TerrainControlEntry(0, bytes((0x10, 0x10, 0, 0)), 0, 0)
        entries[word] = production.TerrainControlEntry(1, b"", len(payload), 0)
        control = production.TerrainControl(payload, resolution, entries, bytes(32))

        def per_texel_scan(x, y):
            for dy in range(-bank, bank + 1):
                for dx in range(-bank, bank + 1):
                    if dx * dx + dy * dy > bank * bank:
                        continue
                    sample = production._temperate_control_sample_uncached(control, word, x + dx, y + dy)
                    if production._temperate_terrain_type_coverage(
                            sample, production.TEMPERATE_COVERAGE_WATER_TERRAIN_TYPE,
                    ) >= production.TEMPERATE_COVERAGE_WATER_THRESHOLD:
                        return True
            return False

        answers = {(x, y): production._temperate_water_within_bank(control, word, x, y, bank)
                   for y in range(resolution) for x in range(resolution)}
        self.assertEqual(answers, {(x, y): per_texel_scan(x, y) for (x, y) in answers})
        # The plane sees the water neighbour across the east seam and the strip, and nothing
        # leaks in from the world edge to the south.
        self.assertTrue(answers[(resolution - 1, 10)] and answers[(resolution - 2, 10)])
        self.assertFalse(answers[(resolution - 3, 10)])
        self.assertTrue(answers[(28, 0)] and answers[(33, 0)])
        self.assertFalse(answers[(27, 0)] and answers[(34, 0)])
        self.assertFalse(answers[(10, 0)])
        # Off-block coordinates take the scan path and agree too.
        for x, y in ((-1, 5), (resolution, 5), (5, -1), (5, resolution)):
            self.assertEqual(production._temperate_water_within_bank(control, word, x, y, bank),
                             per_texel_scan(x, y), (x, y))

    def test_sparse_control_keeps_the_per_point_scan_and_its_failure(self):
        # Only the block itself is present: a query the scan never carried into a
        # neighbour still succeeds, and one that did still fails the same way.
        word = 0x0505
        resolution = 32
        bank = 1
        entries = {word: production.TerrainControlEntry(0, bytes((3, 3, 0, 0)), 0, 0)}
        control = production.TerrainControl(b"", resolution, entries, bytes(32))
        self.assertFalse(production._temperate_water_within_bank(control, word, 10, 10, bank))
        self.assertIsNone(control._water_bank_planes[(word, bank)])
        with self.assertRaises(production.ProductionError):
            production._temperate_water_within_bank(control, word, 0, 10, bank)

    def test_sample_and_plane_caches_are_bounded(self):
        word = 0x0505
        entries = {(x << 8) | y: production.TerrainControlEntry(0, bytes((3, 3, 0, 0)), 0, 0)
                   for x in range(4, 7) for y in range(4, 7)}
        control = production.TerrainControl(b"", 16, entries, bytes(32))
        with mock.patch.object(production, "TERRAIN_SAMPLE_CACHE_LIMIT", 100), \
                mock.patch.object(production, "WATER_BANK_PLANE_CACHE_LIMIT", 2):
            for y in range(16):
                for x in range(16):
                    production._temperate_control_sample(control, word, x, y)
            self.assertLessEqual(len(control._samples), 100)
            for bank in (1, 2, 3):
                production._temperate_water_within_bank(control, word, 5, 5, bank)
            self.assertLessEqual(len(control._water_bank_planes), 2)

    def test_grass_clearing_index_agrees_with_the_full_scan_and_refreshes_per_tuple(self):
        accents = compact.corner_accents

        def full_scan(x, y, clearings):
            for ordinal, species, cx, cy in clearings:
                dx, dy = x - cx, y - cy
                radius = accents.GRASS_CLEARING_RADII_CM[species]
                if abs(dx) > radius * 1.14 or abs(dy) > radius * 1.14:
                    continue
                angle = math.atan2(dy, dx)
                radius *= 1 + .14 * math.sin(angle * 3 + ordinal)
                if dx * dx + dy * dy < radius * radius:
                    return True
            return False

        import random
        rng = random.Random(0xC1EA)
        radii = accents.GRASS_CLEARING_RADII_CM
        clearings = tuple((rng.randrange(1 << 16), rng.randrange(len(radii)),
                           rng.randrange(19200), rng.randrange(19200)) for _ in range(300))
        points = [(rng.randrange(19200), rng.randrange(19200)) for _ in range(1500)]
        # Points on and around each clearing's box edge, where bucketing could miss.
        for ordinal, species, cx, cy in clearings[:60]:
            reach = radii[species] * 1.14
            for dx in (-reach - 1, -reach, 0, reach, reach + 1):
                for dy in (-reach - 1, 0, reach + 1):
                    points.append((int(cx + dx), int(cy + dy)))
        for x, y in points:
            self.assertEqual(accents.in_clearing(x, y, clearings),
                             full_scan(x, y, clearings), (x, y))
        self.assertTrue(any(accents.in_clearing(x, y, clearings) for x, y in points))
        # A different tuple (same length) must not be answered from the previous index.
        shifted = tuple((o, s, (cx + 9000) % 19200, (cy + 9000) % 19200)
                        for o, s, cx, cy in clearings)
        for x, y in points[:400]:
            self.assertEqual(accents.in_clearing(x, y, shifted),
                             full_scan(x, y, shifted), (x, y))


if __name__ == "__main__":
    unittest.main()
