"""Record the retail physics shadow streams from one live bridge instance."""

import argparse
import ctypes
import math
import secrets
import struct
import sys
import time
from collections import Counter
from contextlib import ExitStack, contextmanager
from ctypes import wintypes
from pathlib import Path

from stack import message_ring

_NAMES = (r"Global\AC1Bridge.PhysicsShadow.v4", r"Local\AC1Bridge.PhysicsShadow.v4")
_WRITER_TOKEN = struct.Struct("<Q")
_WRITER_TOKEN_OFFSET = 44
_LEASE = struct.Struct("<I")
_LEASE_OFFSET = 52
_STARTUP_REQUEST_OFFSET = 56
_READER_MUTEX_SUFFIX = ".Reader"

FRAME = 3
INPUT = 4
WORLD_TICK = 5
OBJECT_TICK = 6
ACTIVATION = 7
STARTUP = 8
FRAME_TRUNCATED = 1 << 0
FRAME_BATCH = struct.Struct("<Q8I")
OBJECT = struct.Struct("<dIIfffIIIIffffIIIII")
STARTUP_BATCH = struct.Struct("<Q8IQ")
STARTUP_OBJECT = struct.Struct("<dIIfffIIIIffffIIIIIdfiiIdII")
LOCAL_INPUT = struct.Struct("<IIIIfII")
TIMING_RECORDS = {
    WORLD_TICK: struct.Struct("<QII"),
    OBJECT_TICK: struct.Struct("<QIIdII"),
    ACTIVATION: struct.Struct("<QIIddIIfiiIII"),
}
FILE_HEADER = struct.Struct("<4sI")
# Epoch is from the originating ring.
FILE_RECORD = struct.Struct("<IIIBBHd")
FILE_LOSS = struct.Struct("<8I")
END = 255


def _identity(view, header):
    return header[4], _WRITER_TOKEN.unpack_from(view, _WRITER_TOKEN_OFFSET)[0]


@contextmanager
def _acquire_reader(section_name):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateMutexW.argtypes = (ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR)
    kernel.CreateMutexW.restype = wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel.WaitForSingleObject.restype = wintypes.DWORD
    kernel.ReleaseMutex.argtypes = (wintypes.HANDLE,)
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    handle = kernel.CreateMutexW(None, False, section_name + _READER_MUTEX_SUFFIX)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        state = kernel.WaitForSingleObject(handle, 0)
        if state == 0x102:  # WAIT_TIMEOUT
            raise RuntimeError("this bridge already has a physics shadow reader")
        if state not in (0, 0x80):  # WAIT_OBJECT_0 or WAIT_ABANDONED
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            yield
        finally:
            kernel.ReleaseMutex(handle)
    finally:
        kernel.CloseHandle(handle)


class FrameCounter:
    def __init__(self):
        self.index = 0
        self.expected_row = 0
        self.total_rows = 0
        self.frames = 0
        self.in_world = 0
        self.rows = 0
        self.gaps = 0
        self.pending = False
        self.startup_frame = 0
        self.pending_startup = False

    def observe(self, payload, startup=False):
        batch_size = STARTUP_BATCH.size if startup else FRAME_BATCH.size
        row_size = STARTUP_OBJECT.size if startup else OBJECT.size
        if len(payload) < batch_size:
            raise ValueError("truncated physics frame batch")
        index, player, flags, _epoch, _sequence, _drops, total, first, count = FRAME_BATCH.unpack_from(payload)
        end = first + count
        if (total > 8192 or end > total or (not count and total)
                or len(payload) != batch_size + count * row_size):
            raise ValueError("invalid physics frame batch")
        if startup and (self.startup_frame or not player or not total or flags & FRAME_TRUNCATED):
            raise ValueError("invalid physics startup snapshot")
        if first == 0:
            if index <= self.index:
                raise ValueError("physics frame index did not advance")
            self.gaps += max(0, index - self.index - 1) if self.index else 0
            self.gaps += self.pending
            self.index = index
            self.expected_row = 0
            self.total_rows = total
            self.pending = True
            self.pending_startup = startup
        if (not self.pending or index != self.index or total != self.total_rows
                or first != self.expected_row or startup != self.pending_startup):
            return
        self.expected_row = end
        if end == total:
            self.pending = False
            self.frames += 1
            self.in_world += player != 0
            self.rows += total
            if startup:
                self.startup_frame = index


def _capture(raw_view, physics_view, target, seconds, tick_count):
    raw, physics = message_ring.Reader(), message_ring.Reader()
    raw_header = raw.snapshot(raw_view)
    physics_header = physics.snapshot(physics_view)
    if raw_header is None or physics_header is None:
        raise RuntimeError("both initialized bridge rings are required")
    writer = _identity(raw_view, raw_header)
    if not all(writer) or writer != _identity(physics_view, physics_header):
        raise RuntimeError("the raw and physics rings have different writers")

    raw_started_late = raw.cursor != 0
    # The raw ring supplies login backlog. Physics frames are from this capture's lease.
    physics.cursor = physics_header[7]
    frames = FrameCounter()
    counts = Counter()
    target.write(FILE_HEADER.pack(b"APSC", 4))
    deadline = time.monotonic() + seconds
    refresh_at = 0.0
    last_heartbeat = 0
    last_world_tick = 0
    completed = False
    _LEASE.pack_into(physics_view, _STARTUP_REQUEST_OFFSET, secrets.randbits(32) or 1)
    try:
        while time.monotonic() < deadline:
            now = time.monotonic()
            if now >= refresh_at:
                headers = raw.snapshot(raw_view), physics.snapshot(physics_view)
                if any(header is None for header in headers) or (
                    writer != _identity(raw_view, headers[0])
                    or writer != _identity(physics_view, headers[1])
                ):
                    raise RuntimeError("bridge writer changed during capture")
                last_heartbeat = tick_count() or 1
                _LEASE.pack_into(physics_view, _LEASE_OFFSET, last_heartbeat)
                refresh_at = now + 1.0
            read = 0
            # Observe the frame watermark before draining the raw ring for it.
            for reader, view in ((physics, physics_view), (raw, raw_view)):
                for _ in range(4096):
                    result = reader.read_next(view)
                    if result[0] != "record":
                        break
                    _, direction, queue, client_time, sequence, payload = result
                    if reader is raw and direction not in (message_ring.DIR_INBOUND, message_ring.DIR_OUTBOUND):
                        raise ValueError("unexpected record in raw message ring")
                    if reader is physics and direction not in (FRAME, INPUT, STARTUP):
                        layout = TIMING_RECORDS.get(direction)
                        if layout is None or len(payload) != layout.size or not math.isfinite(client_time):
                            raise ValueError("invalid record in physics observation ring")
                        world_tick = layout.unpack_from(payload)[0]
                        if direction == WORLD_TICK:
                            if not world_tick or (last_world_tick and world_tick != last_world_tick + 1):
                                raise ValueError("missing physics world tick")
                            last_world_tick = world_tick
                        elif (last_world_tick and world_tick != last_world_tick
                              or direction == OBJECT_TICK and not last_world_tick):
                            raise ValueError("physics timing record is out of order")
                    if direction in (FRAME, STARTUP):
                        frames.observe(payload, startup=direction == STARTUP)
                        if direction == STARTUP and last_world_tick and STARTUP_BATCH.unpack_from(payload)[-1] != last_world_tick:
                            raise ValueError("physics startup snapshot is out of order")
                    elif direction == INPUT and len(payload) != LOCAL_INPUT.size:
                        raise ValueError("invalid local movement record")
                    counts[direction] += 1
                    # Preserve every raw sequence number, including egress. Egress
                    # bytes are unnecessary for replay and can include login traffic.
                    if direction == message_ring.DIR_OUTBOUND:
                        payload = b""
                    target.write(FILE_RECORD.pack(reader.epoch, sequence, len(payload),
                                                  direction, 0, queue, client_time))
                    target.write(payload)
                    read += 1
            if not read:
                time.sleep(0.005)
        completed = bool(last_world_tick and frames.startup_frame)
    finally:
        if last_heartbeat and _LEASE.unpack_from(physics_view, _LEASE_OFFSET)[0] == last_heartbeat:
            _LEASE.pack_into(physics_view, _LEASE_OFFSET, 0)
            _LEASE.pack_into(physics_view, _STARTUP_REQUEST_OFFSET, 0)
        loss = (raw_started_late, raw.laps, raw.epoch_changes, raw.producer_drops,
                physics.laps, physics.epoch_changes, physics.producer_drops, frames.gaps + frames.pending)
        if completed or any(loss):
            target.write(FILE_RECORD.pack(0, 0, FILE_LOSS.size, END, 0, 0, 0.0))
            target.write(FILE_LOSS.pack(*loss))
    return writer[0], frames, counts, loss


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--instance", type=int, choices=range(16), required=True)
    parser.add_argument("--seconds", type=float, required=True)
    parser.add_argument("--record", type=Path, required=True, help="new local capture file")
    args = parser.parse_args(argv)
    if not math.isfinite(args.seconds) or args.seconds <= 0:
        parser.error("--seconds must be finite and positive")
    suffix = f".i{args.instance}" if args.instance else ""
    try:
        with ExitStack() as stack:
            raw, _ = stack.enter_context(message_ring.open_view(suffix))
            physics, name = stack.enter_context(message_ring.open_view(suffix, names=_NAMES, writable=True))
            stack.enter_context(_acquire_reader(name))
            target = stack.enter_context(args.record.open("xb"))
            clock = ctypes.WinDLL("kernel32").GetTickCount
            clock.restype = ctypes.c_uint32
            pid, frames, counts, loss = _capture(raw, physics, target, args.seconds, clock)
    except (OSError, RuntimeError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    print(f"writer={pid} frames={frames.frames} in_world={frames.in_world} objects={frames.rows} "
          f"inbound={counts[message_ring.DIR_INBOUND]} local_inputs={counts[INPUT]} "
          f"world_ticks={counts[WORLD_TICK]} object_ticks={counts[OBJECT_TICK]} activations={counts[ACTIVATION]} "
          f"startup_frame={frames.startup_frame}")
    print("loss (partial raw attach, raw laps/epochs/drops, physics laps/epochs/drops, "
          f"frame gaps): {loss}")
    return int(not frames.startup_frame or not counts[WORLD_TICK] or any(loss))


if __name__ == "__main__":
    sys.exit(main())
