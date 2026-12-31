"""Archives of a further game data folder that leave out what the default folder's hold (#10448)."""

import contextlib
import hashlib
import io
import os
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.rendition import shared_archives_v1 as shared
from tools.rendition import cookless_export_cache_v1 as export_cache

COMMON = {number: bytes([number]) * 1000 for number in range(1, 9)}


def archive_bytes(records: dict[int, bytes]) -> bytes:
    """What datpipe writes for these payloads, by source id."""
    count = len(records)
    end = data_offset = shared._align(shared._HEADER_BYTES + count * shared._ENTRY.size)
    index, data = b"", b""
    for source_id, payload in sorted(records.items()):
        offset = shared._align(end)
        data += bytes(offset - end) + payload
        index += shared._ENTRY.pack(1, 0, source_id, 0, 0, offset, len(payload), len(payload), 64, 0,
                                    hashlib.sha256(payload).digest(), bytes(16))
        end = offset + len(payload)
    header = bytearray(256)
    header[:8] = b"ACARCH01"
    struct.pack_into("<HHIII", header, 8, 1, 1, 256, shared._ENTRY.size, 0)
    struct.pack_into("<QQQQQQ", header, 24, end, 256, len(index), data_offset, len(data), count)
    header[136:168] = hashlib.sha256(index).digest()
    header[168:200] = hashlib.sha256(data).digest()
    header[200:232] = hashlib.sha256(header[:200]).digest()
    return bytes(header) + index + bytes(data_offset - 256 - len(index)) + data


class SharedArchivesTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.default = Path(scratch.name) / "default"
        self.further = Path(scratch.name) / "further"
        self.default.mkdir()
        self.further.mkdir()
        self.path = self.further / "runtime-a.accontent"
        self.base = self.default / self.path.name
        self.base.write_bytes(archive_bytes({**COMMON, 20: b"only here" * 9}))
        self.full = archive_bytes({**COMMON, 3: b"changed" * 50, 30: b"new" * 70})
        self.path.write_bytes(self.full)
        self.entries = {"step": {"fingerprint": "f", "outputs": export_cache._output_stats([self.path])}}
        self.saves = 0
        self.enterContext(mock.patch.object(shared, "MINIMUM_SAVING_BYTES", 1000))
        self.output = io.StringIO()
        self.enterContext(contextlib.redirect_stdout(self.output))

    def share(self, **options):
        def save():
            self.saves += 1
        return shared.share_outputs(self.entries, self.further, self.default, save, **options)

    def record(self):
        return self.entries["step"]["shared"][str(self.path)]

    def test_the_rewritten_archive_stands_for_the_full_one(self):
        self.assertEqual(self.share(), 1)
        self.assertLess(self.path.stat().st_size, len(self.full) // 2)
        self.assertEqual(b"".join(shared.full_chunks(self.path, self.record())), self.full)
        self.assertEqual(shared.full_bytes(self.record()), len(self.full))
        self.assertTrue(shared.is_intact(self.path, self.record(), verify=True))
        self.assertTrue(os.path.samefile(self.base, self.further / self.record()["base"]))
        self.assertEqual(self.entries["step"]["outputs"], export_cache._output_stats([self.path]))
        # An earlier Setup compares the fingerprint alone, and must export the step in full.
        self.assertNotEqual(self.entries["step"]["fingerprint"], "f")
        self.assertEqual(self.entries["step"]["fingerprint"],
                         shared.entry_fingerprint(self.entries["step"], "f"))
        # The steps that read it must not run again.
        plain = self.further / "plain" / self.path.name
        plain.parent.mkdir()
        plain.write_bytes(self.full)
        self.assertEqual(
            export_cache._hash_paths([self.path], root=self.further, shared=shared.shared_records(self.entries)),
            export_cache._hash_paths([plain], root=plain.parent))
        self.assertEqual((self.share(), self.saves), (0, 1), "nothing is left to do")

    def test_an_archive_stays_full_without_a_hard_link_or_a_saving(self):
        with mock.patch.object(shared.os, "link", side_effect=OSError("no hard links here")):
            self.assertEqual(self.share(), 0)
        self.assertIn("is not shared with the default folder", self.output.getvalue())
        with mock.patch.object(shared, "MINIMUM_SAVING_BYTES", 1 << 20):
            self.assertEqual(self.share(), 0)
        self.assertEqual(self.path.read_bytes(), self.full)
        self.assertEqual(self.entries["step"]["fingerprint"], "f")
        self.assertTrue(shared.bases_usable(self.further))

    def test_a_missing_or_damaged_base_is_found(self):
        self.share()
        base = self.further / self.record()["base"]
        good = base.read_bytes()
        for damaged in (None, good[:-1], good[:80] + b"x" + good[81:]):
            base.unlink()
            if damaged is not None:
                base.write_bytes(damaged)
            self.assertFalse(shared.bases_usable(self.further))
            self.assertFalse(shared.is_intact(self.path, self.record()))
            base.write_bytes(good)
        base.write_bytes(good[:-1] + b"x")
        self.assertFalse(shared.is_intact(self.path, self.record(), verify=True))

    def test_a_default_folder_exported_again_replaces_the_base(self):
        self.share()
        old = self.record()["base"]
        self.base.unlink()
        self.base.write_bytes(archive_bytes({**COMMON, 21: b"another" * 9}))
        self.assertEqual(self.share(), 1)
        self.assertNotEqual(self.record()["base"], old)
        self.assertEqual(shared.full_sha256(self.path, self.record()), hashlib.sha256(self.full).digest())
        for leftover in (".sharing", ".shared-prior"):
            Path(str(self.path) + leftover).write_bytes(b"left by a stopped run")
        shared.remove_unused(self.entries, self.further)
        self.assertEqual(shared.shared_names(self.further), (self.record()["base"],))
        self.assertEqual(sorted(path.name for path in self.further.iterdir()), [self.path.name, "shared"])

    def test_the_same_base_in_another_file_is_linked_again(self):
        self.share()
        rewritten = self.path.read_bytes()
        content = self.base.read_bytes()
        self.base.unlink()
        self.base.write_bytes(content)
        self.share()
        self.assertTrue(os.path.samefile(self.base, self.further / self.record()["base"]))
        self.assertEqual(self.path.read_bytes(), rewritten)

    def test_an_archive_that_shares_is_no_base(self):
        self.share()
        third = self.further.parent / "third"
        third.mkdir()
        (third / self.path.name).write_bytes(self.full)
        entries = {"step": {"fingerprint": "f", "outputs": export_cache._output_stats([third / self.path.name])}}
        self.assertEqual(shared.share_outputs(entries, third, self.further, lambda: None), 0)


if __name__ == "__main__":
    unittest.main()
