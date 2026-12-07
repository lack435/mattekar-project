"""The Python reader of the raw message ring (stack/message_ring.py, #5023): it mirrors the C
header's constants, and it reads in order across the wrap and reports a lap."""
import mmap
import os
import re
import struct
import sys
import tempfile
import unittest
from contextlib import nullcontext
from io import StringIO
from pathlib import Path
from unittest.mock import patch
from uuid import uuid4

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, "stack"))

import message_ring as ring  # noqa: E402

HEADER_PATH = os.path.join(REPO, "shared", "include", "ac_message_ring.h")


class _Writer:
    """A test-side writer following AcMessageRing_Write's rules."""

    def __init__(self, view=None):
        self.view = bytearray(ring.HEADER_BYTES + ring.DATA_BYTES) if view is None else view
        self.commit = 0
        self.sequence = 0
        self.epoch = 1
        self.dropped = 0
        self.wrapped = 0
        self._header()

    def _header(self):
        struct.pack_into("<10I", self.view, 0, ring.MAGIC, ring.VERSION, ring.HEADER_BYTES,
                         ring.DATA_BYTES, 42, self.epoch, self.commit, self.commit, self.sequence,
                         self.dropped)
        struct.pack_into("<I", self.view, 60, self.wrapped)

    def drop(self, count):
        self.dropped += count
        self._header()

    def restart(self):
        self.epoch += 1
        self.commit = self.sequence = self.dropped = self.wrapped = 0
        self._header()

    def write(self, payload, direction=ring.DIR_INBOUND, queue_id=3, client_time=1.5):
        need = ring.record_bytes(len(payload))
        offset = self.commit & (ring.DATA_BYTES - 1)
        tail = ring.DATA_BYTES - offset
        skip = tail if tail < need else 0
        end = self.commit + skip + need
        if end > ring.DATA_BYTES or end > 0xFFFFFFFF:
            self.wrapped = 1
        if skip >= ring.RECORD_BYTES:
            struct.pack_into("<IIIBBHd", self.view, ring.HEADER_BYTES + offset, skip, 0, 0,
                             ring.DIR_PAD, 0, 0, 0.0)
        at = ring.HEADER_BYTES + ((self.commit + skip) & (ring.DATA_BYTES - 1))
        self.sequence += 1
        struct.pack_into("<IIIBBHd", self.view, at, need, len(payload), self.sequence, direction,
                         0, queue_id, client_time)
        self.view[at + ring.RECORD_BYTES:at + ring.RECORD_BYTES + len(payload)] = payload
        self.commit = (self.commit + skip + need) & 0xFFFFFFFF
        self._header()


def _payload(i):
    size = (i * 7919) % 9000
    return bytes((i * 131 + k * 7) & 0xFF for k in range(size))


class MessageRingMirrorTest(unittest.TestCase):
    def test_constants_match_the_c_header(self):
        text = Path(HEADER_PATH).read_text(encoding="ascii")
        self.assertEqual(int(re.search(r"#define AC_MESSAGE_RING_MAGIC (0x[0-9A-Fa-f]+)u", text)
                             .group(1), 16), ring.MAGIC)
        self.assertEqual(int(re.search(r"#define AC_MESSAGE_RING_VERSION (\d+)", text).group(1)),
                         ring.VERSION)
        mib = int(re.search(r"#define AC_MESSAGE_RING_DATA_BYTES \((\d+)u \* 1024u \* 1024u\)",
                            text).group(1))
        self.assertEqual(mib * 1024 * 1024, ring.DATA_BYTES)
        name = re.search(r'#define AC_MESSAGE_RING_SHMEM_NAME\s+"([^"]+)"', text).group(1)
        self.assertEqual(name.replace("\\\\", "\\"), ring.NAME_GLOBAL)


@unittest.skipUnless(sys.platform == "win32", "named file mappings require Windows")
class MessageRingMappingTest(unittest.TestCase):
    def setUp(self):
        name = f"Mattekar.MessageRingTest.{uuid4().hex}"
        # Use distinct names so Local fallback is exercised even in session zero.
        self.enterContext(patch.object(ring, "NAME_GLOBAL", f"Global\\{name}.unused"))
        self.enterContext(patch.object(ring, "NAME_LOCAL", f"Local\\{name}"))

    def test_reads_a_writer_owned_local_section(self):
        suffix = ".i42"
        name = ring.NAME_LOCAL + suffix
        with mmap.mmap(-1, ring.HEADER_BYTES + ring.DATA_BYTES, tagname=name) as mapping:
            writer = _Writer(mapping)
            with ring.open_view(suffix) as (view, opened_name):
                self.assertEqual(opened_name, name)
                self.assertTrue(view.readonly)
                reader = ring.Reader()
                self.assertEqual(reader.read_next(view), ("none",))
                writer.write(b"live")
                self.assertEqual(reader.read_next(view), ("record", ring.DIR_INBOUND, 3, 1.5, 1,
                                                          b"live"))
        with self.assertRaises(FileNotFoundError), ring.open_view(suffix):
            self.fail("closed ring is still present")

    def test_absent_ring_reports_cleanly_before_recording(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with patch.object(ring.sys, "stderr", new_callable=StringIO) as stderr:
                self.assertEqual(ring.main(["--seconds", "0", "--record", str(path)]), 1)
            self.assertIn("ring absent", stderr.getvalue())
            self.assertFalse(path.exists())
        # Looking for the ring did not create it (#5152).
        with self.assertRaises(FileNotFoundError), ring.open_view():
            self.fail("the reader created the section it looked for")

    def test_an_unusable_section_falls_through_to_the_next_name(self):
        """A stale or foreign section under the first name must not hide a live writer (#5152)."""
        stale, live = ring.NAME_LOCAL + ".stale", ring.NAME_LOCAL
        size = ring.HEADER_BYTES + ring.DATA_BYTES
        with mmap.mmap(-1, size, tagname=stale), mmap.mmap(-1, size, tagname=live) as mapping:
            _Writer(mapping).write(b"live")
            with ring.open_view(names=(stale, live)) as (view, opened_name):
                self.assertEqual(opened_name, live)
                self.assertEqual(ring.Reader().read_next(view)[5], b"live")

    def test_an_uninitialized_ring_creates_no_capture(self):
        with mmap.mmap(-1, ring.HEADER_BYTES + ring.DATA_BYTES, tagname=ring.NAME_LOCAL), \
                tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with patch.object(ring.sys, "stderr", new_callable=StringIO) as stderr:
                self.assertEqual(ring.main(["--seconds", "0", "--record", str(path)]), 1)
            self.assertIn("not an initialized v1 message ring", stderr.getvalue())
            self.assertFalse(path.exists())


class MessageRingReaderTest(unittest.TestCase):
    def test_reads_in_order_across_wraps(self):
        writer = _Writer()
        reader = ring.Reader()
        expected = 1
        for i in range(1, 1500):
            writer.write(_payload(i))
            if i % 5 == 0:
                while True:
                    result = reader.read_next(writer.view)
                    if result[0] != "record":
                        self.assertEqual(result[0], "none")
                        break
                    self.assertEqual(result[4], expected)
                    self.assertEqual(result[5], _payload(expected))
                    expected += 1
        self.assertGreater(writer.commit, ring.DATA_BYTES)  # wrapped
        self.assertEqual(reader.laps, 0)

    def test_a_reader_a_ring_behind_reports_a_lap(self):
        writer = _Writer()
        reader = ring.Reader()
        writer.write(b"hello")
        self.assertEqual(reader.read_next(writer.view)[0], "record")
        for i in range(1100):
            writer.write(bytes(4000))
        self.assertEqual(reader.read_next(writer.view), ("lapped",))
        self.assertEqual(reader.read_next(writer.view), ("none",))

    def test_a_late_reader_after_cursor_rollover_starts_live(self):
        """After 4 GiB the 32-bit reserve is small again, but the early records are long gone (#5621)."""
        writer = _Writer()
        writer.commit = 0x100000000 - 64  # the writer has passed its size many times
        writer.wrapped = 1
        for _ in range(3):
            writer.write(b"after rollover")
        self.assertLess(writer.commit, ring.DATA_BYTES)
        reader = ring.Reader()
        self.assertEqual(reader.read_next(writer.view), ("none",))
        writer.write(b"live")
        self.assertEqual(reader.read_next(writer.view)[5], b"live")
        self.assertEqual(reader.laps, 0)

    def test_an_early_reader_reads_the_backlog(self):
        writer = _Writer()
        writer.write(b"first")
        self.assertEqual(ring.Reader().read_next(writer.view)[5], b"first")

    def test_labels_game_events_and_actions(self):
        self.assertEqual(ring.opcode_label(1, struct.pack("<IIII", 0xF7B0, 5, 1, 0x02C2)),
                         "F7B0/02C2")
        self.assertEqual(ring.opcode_label(2, struct.pack("<III", 0xF7B1, 9, 0x0008)), "F7B1/0008")
        self.assertEqual(ring.opcode_label(1, struct.pack("<I", 0xF745)), "F745")

    def test_record_command_round_trips_corpus(self):
        records = [
            (ring.DIR_INBOUND, 3, 1.5, struct.pack("<IIH", 0xF747, 45, 10)),
            (ring.DIR_OUTBOUND, 11, 2.25, b"\xff\x00\x07"),
            (ring.DIR_INBOUND, 0, 3.5, b""),
        ]
        writer = _Writer()
        for direction, queue_id, client_time, payload in records:
            writer.write(payload, direction, queue_id, client_time)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with patch.object(ring, "open_view", return_value=nullcontext((writer.view, "test"))), \
                    patch.object(ring.time, "monotonic", side_effect=[0, 0, 0, 0, 1]), \
                    patch("builtins.print"):
                self.assertEqual(ring.main(["--seconds", "1", "--record", str(path)]), 0)
            with ring.read_corpus(path) as (loss, entries):
                self.assertFalse(loss.incomplete)
                self.assertEqual(list(entries), records)
            path.write_bytes(path.read_bytes()[:-1])
            with self.assertRaisesRegex(ValueError, "AMCR v2 loss trailer"):
                with ring.read_corpus(path):
                    pass

    def test_a_ring_lost_mid_recording_leaves_no_partial_capture(self):
        writer = _Writer()

        def lose_ring(_poll):
            writer.view[0:4] = bytes(4)  # the section no longer holds a ring

        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with patch.object(ring, "open_view", return_value=nullcontext((writer.view, "test"))), \
                    patch.object(ring.time, "monotonic", side_effect=[0, 0, 0, 0, 1]), \
                    patch.object(ring.time, "sleep", side_effect=lose_ring), \
                    patch.object(ring.sys, "stderr", new_callable=StringIO) as stderr:
                self.assertEqual(ring.main(["--seconds", "1", "--record", str(path)]), 1)
            self.assertIn("not an initialized v1 message ring", stderr.getvalue())
            self.assertFalse(path.exists())

    def test_recording_with_backlog_includes_prior_producer_drops(self):
        writer = _Writer()
        writer.drop(4)
        writer.write(b"backlog")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with path.open("xb") as corpus, \
                    patch.object(ring.time, "monotonic", side_effect=[0, 0, 1]):
                ring.summarize(writer.view, 1, corpus=corpus)
            with ring.read_corpus(path) as (loss, entries):
                self.assertTrue(loss.incomplete)
                self.assertEqual(loss, ring.CorpusLoss(laps=0, epoch_changes=0, producer_drops=4))
                self.assertEqual([entry[3] for entry in entries], [b"backlog"])

    def test_recording_after_wrap_counts_only_drops_after_attachment(self):
        writer = _Writer()
        payload = bytes(256 * 1024)
        while writer.commit <= ring.DATA_BYTES:
            writer.write(payload)
        writer.drop(4)

        def write_after_attachment(_poll):
            writer.drop(1)
            writer.write(b"after attachment")

        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with path.open("xb") as corpus, \
                    patch.object(ring.time, "monotonic", side_effect=[0, 0, 0, 1]), \
                    patch.object(ring.time, "sleep", side_effect=write_after_attachment):
                ring.summarize(writer.view, 1, corpus=corpus)
            with ring.read_corpus(path) as (loss, entries):
                self.assertTrue(loss.incomplete)
                self.assertEqual(loss, ring.CorpusLoss(laps=0, epoch_changes=0, producer_drops=1))
                self.assertEqual([entry[3] for entry in entries], [b"after attachment"])

    def test_recording_exposes_epoch_change_and_producer_drops(self):
        writer = _Writer()
        writer.drop(4)  # Before the recording starts.
        writer.write(b"before")

        def restart_writer():
            writer.restart()
            writer.drop(3)
            writer.write(b"after")

        events = iter([lambda: writer.drop(2), restart_writer, lambda: writer.drop(1)])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "traffic.amcr"
            with path.open("xb") as corpus, \
                    patch.object(ring.time, "monotonic", side_effect=[0, 0, 0, 0, 0, 0, 1]), \
                    patch.object(ring.time, "sleep", side_effect=lambda _: next(events)()):
                ring.summarize(writer.view, 1, corpus=corpus)
            with ring.read_corpus(path) as (loss, entries):
                self.assertTrue(loss.incomplete)
                self.assertEqual(loss, ring.CorpusLoss(laps=0, epoch_changes=1, producer_drops=10))
                self.assertEqual([entry[3] for entry in entries], [b"before", b"after"])


if __name__ == "__main__":
    unittest.main()
