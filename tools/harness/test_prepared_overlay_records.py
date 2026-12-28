"""What a slot remembers of the server overlay it was prepared from (#10013)."""

import contextlib
import hashlib
import io
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from tools.rendition import dat_overlay_v1 as overlay


def record(kind, record_id, content=b"", *, compressed=False):
    stored = struct.pack("<I", len(content)) + zlib.compress(content) if compressed else content
    return struct.pack("<BIIBI", kind, record_id, 7, compressed, len(stored)) + stored


class PreparedOverlayRecordTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.slot = self.root / "slot"
        self.slot.mkdir()
        self.output = io.StringIO()
        self.enterContext(contextlib.redirect_stdout(self.output))

    def write(self, *, tail=b"", cut=0):
        """A cell overlay prepared up to `tail`; returns the slot's source record."""
        cell = self.root / "client_cell_1.ovl"
        body = overlay.DAT_OVERLAY_HEADER + b"".join((
            record(overlay.STORED, 0x0002FFFF, b"first"),
            record(overlay.STORED, 0x0001FFFF, b"land", compressed=True),
            record(overlay.ITERATION_APPLIED, 0),
            record(overlay.STORED, 0x00010100, b"room"),
            record(overlay.PURGED, 0x00010100),
            record(overlay.STORED, 0x0002FFFF, b"newer")))
        cell.write_bytes(body + tail)
        overlay.write_prepared_records(self.slot, {
            "overlay": str(self.root),
            "overlay_files": {cell.name: {"bytes": len(body) - cut, "mtime_ns": "0"}}})
        return self.slot / overlay.PREPARED_RECORDS_NAME

    def test_lists_each_record_the_slot_was_prepared_from_once(self):
        # A record the server sent since the preparation is not the slot's.
        path = self.write(tail=record(overlay.STORED, 0x0002FFFF, b"since"))
        expected = {0x0001FFFF: hashlib.sha256(b"land").digest(), 0x00010100: bytes(32),
                    0x0002FFFF: hashlib.sha256(b"newer").digest()}
        entries = b"".join(struct.pack("<I", key) + expected[key] for key in sorted(expected))
        self.assertEqual(path.read_bytes(), overlay.PREPARED_RECORDS_HEADER + struct.pack("<I", 0)
                         + struct.pack("<I", 3) + entries + struct.pack("<I", 0))

    def test_a_list_that_cannot_be_made_is_left_out_and_setup_goes_on(self):
        path = self.write()
        self.assertTrue(path.is_file())
        self.write(cut=1)
        self.assertFalse(path.exists(), "an earlier list would describe other content")
        self.assertIn("will draw from the DATs", self.output.getvalue())

    def test_a_slot_without_an_overlay_keeps_no_list(self):
        path = self.write()
        overlay.write_prepared_records(self.slot, {"overlay": None, "overlay_files": {}})
        self.assertFalse(path.exists())


if __name__ == "__main__":
    unittest.main()
