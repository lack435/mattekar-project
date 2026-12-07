"""ACBF scene/scenery footprint artifact: format round trip, per-target fail-closed,
and the datpipe-produced fixture the Python reader must agree with."""

import hashlib
from pathlib import Path
import struct
import unittest

from tools.biome import scenery_footprints_v1 as sf

ROOT = Path(__file__).resolve().parents[2]
# `datpipe export-biome-scenery-footprints 0xAEAD 1` against the retail DATs: one target,
# 547 placements from 23 models. Its masks equal the retired v3 JSON report for the block.
FIXTURE = ROOT / "tests/biome/p0/scenery_footprints_0xAEAD_v1.acbf"
INPUT = hashlib.sha256(b"fixture-input").digest()


def _blocks(*words):
    return {
        word: (
            1 << (word & 63),
            {32: 1 << (word % 1024), 64: 3 << (word % 4000), 128: 1 << (word % 16384)},
        )
        for word in words
    }


class SceneryFootprintsV1Tests(unittest.TestCase):
    def test_round_trip_keeps_masks_statuses_and_identity(self):
        data = sf.serialize(
            _blocks(0x1010, 0x1012), failed={0x1011: 5}, input_sha256=INPUT,
            source_block_count=12, placement_count=34, model_count=5,
        )
        result = sf.parse(data)
        self.assertEqual(result.target_count, 3)
        self.assertEqual(result.complete_count, 2)
        self.assertEqual(result.failed_words, frozenset({0x1011}))
        self.assertEqual(result.statuses, {0x1010: 0, 0x1011: 5, 0x1012: 0})
        self.assertEqual(result.masks, {0x1010: 1 << 16, 0x1012: 1 << 18})
        self.assertEqual(result.fine_masks[128][0x1012], 1 << (0x1012 % 16384))
        self.assertEqual(result.input_sha256, INPUT)
        self.assertEqual(result.report_sha256, hashlib.sha256(data).digest())
        self.assertNotIn(0x1011, result.masks)

    def test_required_targets_select_a_subset_and_report_failed_ones(self):
        data = sf.serialize(_blocks(0x1010, 0x1012), failed={0x1011: 2}, input_sha256=INPUT)
        result = sf.parse(data, required_targets=(0x1011, 0x1012))
        self.assertEqual(set(result.masks), {0x1012})
        self.assertEqual(result.failed_words, frozenset({0x1011}))
        self.assertEqual(result.complete_count, 2)  # whole-artifact count, not the subset
        with self.assertRaisesRegex(sf.FootprintError, "does not cover requested targets"):
            sf.parse(data, required_targets=(0x1010, 0x2020))
        with self.assertRaisesRegex(sf.FootprintError, "empty, duplicate"):
            sf.parse(data, required_targets=(0x1010, 0x1010))

    def test_corrupt_payload_directory_and_framing_are_rejected(self):
        data = bytearray(sf.serialize(_blocks(0x1010), input_sha256=INPUT))
        tampered = bytearray(data)
        tampered[-1] ^= 0x01
        with self.assertRaisesRegex(sf.FootprintError, "payload identity"):
            sf.parse(bytes(tampered))
        unknown_status = bytearray(data)
        unknown_status[sf.HEADER.size + 4] = 9
        with self.assertRaisesRegex(sf.FootprintError, "directory is noncanonical"):
            sf.parse(bytes(unknown_status))
        with self.assertRaisesRegex(sf.FootprintError, "payload identity"):
            sf.parse(bytes(data) + b"\0")
        with self.assertRaisesRegex(sf.FootprintError, "truncated"):
            sf.parse(bytes(data[:40]))
        # A failed target must not carry a record.
        with self.assertRaisesRegex(sf.FootprintError, "both complete and failed"):
            sf.serialize(_blocks(0x1010), failed={0x1010: 1}, input_sha256=INPUT)

    def test_record_must_decompress_to_exactly_one_record(self):
        good = sf.serialize(_blocks(0x1010), input_sha256=INPUT)
        header = sf.HEADER.unpack_from(good)
        payload_offset = header[10]
        entry = list(sf.ENTRY.unpack_from(good, sf.HEADER.size))
        import zlib
        short = zlib.compress(b"\0" * (sf.RECORD_BYTES - 8), 9)
        entry[5] = len(short)
        rebuilt = bytearray(good[:sf.HEADER.size]) + sf.ENTRY.pack(*entry) + short
        rebuilt[60:64] = struct.pack("<I", sf.HEADER.size)
        rebuilt[68:72] = struct.pack("<I", len(short))
        rebuilt[72:104] = hashlib.sha256(short).digest()
        self.assertEqual(payload_offset, sf.HEADER.size + sf.ENTRY.size)
        with self.assertRaisesRegex(sf.FootprintError, "length or framing"):
            sf.parse(bytes(rebuilt))

    def test_datpipe_fixture_reads_with_the_retired_report_values(self):
        result = sf.read(FIXTURE)
        word = 0xAEAD
        self.assertEqual(result.statuses, {word: sf.STATUS_COMPLETE})
        self.assertEqual(result.failed_words, frozenset())
        self.assertEqual(result.masks[word], 0x011208AEE7066635)
        self.assertEqual(
            {side: result.fine_masks[side][word].bit_count() for side in sf.FINE_GRID_SIDES},
            {32: 64, 64: 108, 128: 243},
        )
        # Coarser grids are exactly the OR-reduction of the 128 grid: a disc that
        # touches a coarse cell touches at least one of its fine cells and vice versa.
        fine = result.fine_masks[128][word]
        for side in (8, 32, 64):
            factor = 128 // side
            reduced = 0
            for y in range(side):
                for x in range(side):
                    touched = any(
                        fine >> ((y * factor + dy) * 128 + x * factor + dx) & 1
                        for dy in range(factor) for dx in range(factor)
                    )
                    reduced |= touched << (y * side + x)
            expected = result.masks[word] if side == 8 else result.fine_masks[side][word]
            self.assertEqual(reduced, expected, f"{side}x{side} grid")


if __name__ == "__main__":
    unittest.main()
