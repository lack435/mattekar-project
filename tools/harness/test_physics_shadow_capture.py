import io
import struct
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from unittest.mock import patch
from uuid import uuid4

from stack import message_ring
from stack import physics_shadow_capture as capture


def frame_batch(index, total, first, count, player=42):
    return capture.FRAME_BATCH.pack(index, player, 2, 1, 2, 0, total, first, count) + (
        b"\0" * (capture.OBJECT.size * count)
    )


def startup_batch(index, total, first, count, last_check=0.0):
    row = bytearray(capture.STARTUP_OBJECT.size)
    if last_check:
        struct.pack_into("<dII", row, 104, last_check, 1, 0)
    return capture.STARTUP_BATCH.pack(index, 42, 2, 1, 2, 0, total, first, count, 4) + (
        bytes(row) * count
    )


def ring_view():
    view = bytearray(message_ring.HEADER_BYTES + message_ring.DATA_BYTES)
    struct.pack_into("<10I", view, 0, message_ring.MAGIC, message_ring.VERSION,
                     message_ring.HEADER_BYTES, message_ring.DATA_BYTES, 12, 1, 0, 0, 0, 0)
    struct.pack_into("<Q", view, capture._WRITER_TOKEN_OFFSET, 123456)
    return view


def append(view, direction, payload):
    cursor, last = struct.unpack_from("<II", view, 28)
    end = cursor + message_ring.record_bytes(len(payload))
    at = message_ring.HEADER_BYTES + cursor
    struct.pack_into("<IIIBBHd", view, at, end - cursor, len(payload), last + 1,
                     direction, 0, 10, 34.5)
    view[at + message_ring.RECORD_BYTES:at + message_ring.RECORD_BYTES + len(payload)] = payload
    struct.pack_into("<III", view, 24, end, end, last + 1)


class PhysicsShadowCaptureTest(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "win32", "named mutex requires Windows")
    def test_second_reader_cannot_take_active_lease(self):
        name = f"Local\\Mattekar.PhysicsShadowTest.{uuid4().hex}"

        def compete():
            with capture._acquire_reader(name):
                return True

        with ThreadPoolExecutor(max_workers=1) as pool:
            with capture._acquire_reader(name):
                with self.assertRaisesRegex(RuntimeError, "already has a physics shadow reader"):
                    pool.submit(compete).result(timeout=5)
            self.assertTrue(pool.submit(compete).result(timeout=5))

    def test_pending_frame_and_skipped_frame_are_both_reported(self):
        frames = capture.FrameCounter()
        frames.observe(frame_batch(5, 2, 0, 1))
        self.assertEqual(frames.frames, 0)
        frames.observe(frame_batch(5, 2, 1, 1))
        frames.observe(frame_batch(6, 2, 0, 1))
        frames.observe(frame_batch(8, 0, 0, 0, player=0))
        self.assertEqual((frames.frames, frames.in_world, frames.rows, frames.gaps), (2, 1, 2, 2))

    def test_startup_snapshot_requires_complete_batches_and_cannot_repeat(self):
        frames = capture.FrameCounter()
        frames.observe(startup_batch(5, 2, 0, 1), startup=True)
        self.assertEqual(frames.startup_frame, 0)
        frames.observe(startup_batch(5, 2, 1, 1), startup=True)
        self.assertEqual(frames.startup_frame, 5)
        with self.assertRaisesRegex(ValueError, "invalid physics startup snapshot"):
            frames.observe(startup_batch(6, 1, 0, 1), startup=True)

    def test_capture_preserves_raw_sequence_without_outbound_payload(self):
        raw, physics = ring_view(), ring_view()
        append(raw, message_ring.DIR_INBOUND, b"game message")
        append(raw, message_ring.DIR_OUTBOUND, b"outbound payload")
        world = capture.TIMING_RECORDS[capture.WORLD_TICK].pack(4, 1, 2)
        step = capture.TIMING_RECORDS[capture.OBJECT_TICK].pack(4, 1, 2, 33.5, 42, 0)
        activation = capture.TIMING_RECORDS[capture.ACTIVATION].pack(
            4, 1, 2, 34.5, 3.5, 43, 0x03000001, 30.0, 0, 29, 3, 1, 0,
        )
        startup = startup_batch(90, 1, 0, 1, last_check=34.25)
        target = io.BytesIO()
        timeline = iter((0.0, 0.01, 0.02, 1.01, 1.02, 2.01))

        def monotonic():
            now = next(timeline)
            if now == 1.01:
                self.assertEqual(struct.unpack_from("<I", physics, capture._LEASE_OFFSET)[0], 100)
                self.assertNotEqual(struct.unpack_from("<I", physics, capture._STARTUP_REQUEST_OFFSET)[0], 0)
                append(physics, capture.WORLD_TICK, world)
                append(physics, capture.OBJECT_TICK, step)
                append(physics, capture.ACTIVATION, activation)
                append(physics, capture.STARTUP, startup)
                append(physics, capture.FRAME, frame_batch(91, 1, 0, 1))
            return now

        with patch.object(capture.time, "monotonic", monotonic), patch.object(capture.time, "sleep"):
            pid, frames, counts, loss = capture._capture(raw, physics, target, 2.0, lambda: 100)
        self.assertEqual((pid, frames.in_world, counts[capture.FRAME], frames.startup_frame), (12, 2, 1, 90))
        self.assertFalse(any(loss))
        self.assertEqual(struct.unpack_from("<I", physics, capture._LEASE_OFFSET)[0], 0)
        self.assertEqual(struct.unpack_from("<I", physics, capture._STARTUP_REQUEST_OFFSET)[0], 0)
        target.seek(0)
        self.assertEqual(capture.FILE_HEADER.unpack(target.read(capture.FILE_HEADER.size)), (b"APSC", 4))
        records = []
        while header := target.read(capture.FILE_RECORD.size):
            epoch, sequence, size, direction, _, queue, client_time = capture.FILE_RECORD.unpack(header)
            records.append((epoch, sequence, direction, queue, client_time, target.read(size)))
        self.assertEqual(records[:-1], [
            (1, 1, message_ring.DIR_INBOUND, 10, 34.5, b"game message"),
            (1, 2, message_ring.DIR_OUTBOUND, 10, 34.5, b""),
            (1, 1, capture.WORLD_TICK, 10, 34.5, world),
            (1, 2, capture.OBJECT_TICK, 10, 34.5, step),
            (1, 3, capture.ACTIVATION, 10, 34.5, activation),
            (1, 4, capture.STARTUP, 10, 34.5, startup),
            (1, 5, capture.FRAME, 10, 34.5, frame_batch(91, 1, 0, 1)),
        ])
        self.assertEqual(records[-1][2], capture.END)
        self.assertEqual(capture.FILE_LOSS.unpack(records[-1][-1]), (0,) * 8)
