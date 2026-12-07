"""Regression checks for activation's raw runtime-record requirements."""
import struct
import tempfile
import unittest
from pathlib import Path

from tools.activation_conformance import activation_proof as proof
from tools.runtime_content_archive import ArchiveError


class ActivationRuntimeTests(unittest.TestCase):
    def setUp(self):
        self.setup = 0x020019FF
        self.raw = 0x03000C20
        self.expected = {"motion_table": "0x09000202", "raw_animation": "0x03000C20"}
        descriptor = bytearray(96)
        struct.pack_into("<I", descriptor, 12, 2)
        struct.pack_into("<III", descriptor, 24, 0x09000202, self.raw, 1)
        struct.pack_into("<IIIIfffI", descriptor, 64,
                         self.raw, 0, 29, 30, 30.0, 0.0, 1.0, 0)
        clip = bytearray(64)
        struct.pack_into("<I", clip, 12, 1)
        struct.pack_into("<I", clip, 28, 30)
        # verify_setup consumes records already structurally checked by validate_archive.
        self.records = {(7, self.setup, 0): b"rig",
                        (4, self.setup, 0xFFFF0003): b"validated idle descriptor",
                        (4, self.setup, self.raw): descriptor, (4, self.raw, 0): clip}

    def test_full_raw_clip_supports_both_endpoints(self):
        self.assertIsNone(proof.verify_setup(self.records, self.setup, self.expected))

    def test_missing_rig_idle_descriptor_or_clip_fails(self):
        for key in self.records:
            with self.subTest(key=key):
                records = {k: v for k, v in self.records.items() if k != key}
                self.assertIsNotNone(proof.verify_setup(records, self.setup, self.expected))

    def test_truncated_or_held_raw_descriptor_fails(self):
        original = self.records[4, self.setup, self.raw]
        for offset, value in ((68, 1), (72, 28), (92, 2)):
            with self.subTest(offset=offset):
                descriptor = bytearray(original)
                struct.pack_into("<I", descriptor, offset, value)
                records = dict(self.records)
                records[4, self.setup, self.raw] = descriptor
                self.assertIsNotNone(proof.verify_setup(records, self.setup, self.expected))

    def test_wrong_motion_table_fails(self):
        expected = dict(self.expected, motion_table="0x09000004")
        self.assertIsNotNone(proof.verify_setup(self.records, self.setup, expected))

    def test_corrupt_archive_is_rejected_before_record_checks(self):
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "invalid.accontent"
            path.write_bytes(b"not an archive")
            with self.assertRaises(ArchiveError):
                proof._read_records(path)
