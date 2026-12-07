"""Reader for the raw game-message ring (shared/include/ac_message_ring.h; ADR 0059 stage 0, #5023).

The bridge copies every complete game message the retail client receives or sends into its own
section, AC1Bridge.Messages.v1. This module reads it the way AcMessageRing_ReadNext does, and its
CLI summarizes what flowed over a few seconds by direction and opcode:

    py stack/message_ring.py --seconds 10

Read-only: it opens the existing section and never creates it."""
import argparse
import ctypes
import os
import struct
import sys
import time
from collections import Counter
from contextlib import ExitStack, contextmanager, nullcontext
from ctypes import wintypes
from dataclasses import dataclass
from io import SEEK_END
from itertools import count

MAGIC = 0x31524D41  # 'AMR1'
VERSION = 1
NAME_GLOBAL = "Global\\AC1Bridge.Messages.v1"
NAME_LOCAL = "Local\\AC1Bridge.Messages.v1"
HEADER_BYTES = 64
RECORD_BYTES = 24
DATA_BYTES = 4 * 1024 * 1024
DIR_PAD, DIR_INBOUND, DIR_OUTBOUND = 0, 1, 2
_FILE_MAP_READ = 0x0004
_FILE_MAP_WRITE = 0x0002

# magic, version, header_bytes, data_bytes, writer_pid, epoch, reserve, commit, committed, dropped
_HEADER = struct.Struct("<10I")
# The header's last word: 1 once the ring has passed its size in this epoch (#5604).
_WRAPPED = struct.Struct("<I")
_WRAPPED_OFFSET = 60
# Same header prefix, then the creation FILETIME after the counters and max payload.
_WRITER_IDENTITY = struct.Struct("<5I24xQ")
# record_bytes, payload_bytes, sequence, direction, flags, queue_id, client_time
_RECORD = struct.Struct("<IIIBBHd")

_CORPUS_HEADER = struct.Struct("<4sI")
_CORPUS_MAGIC = b"AMCR"
_CORPUS_VERSION = 2
# direction, queue_id, client_time, payload_bytes
_CORPUS_RECORD = struct.Struct("<BHdI")
_CORPUS_MAX_PAYLOAD = 256 * 1024
# magic, reader laps, epoch changes, producer drops observed during recording
_CORPUS_TRAILER = struct.Struct("<4sQQQ")
_CORPUS_TRAILER_MAGIC = b"AMCL"

GAME_EVENT = 0xF7B0   # server -> client: object id, sequence, event type, ...
GAME_ACTION = 0xF7B1  # client -> server: sequence, action type, ...


def record_bytes(payload_bytes):
    return (RECORD_BYTES + payload_bytes + 7) & ~7


@dataclass(frozen=True)
class CorpusLoss:
    laps: int
    epoch_changes: int
    producer_drops: int

    @property
    def incomplete(self):
        return bool(self.laps or self.epoch_changes or self.producer_drops)


class Reader:
    """One consumer's position in the ring; mirrors AcMessageRingReader."""

    def __init__(self):
        self.cursor = 0
        self.epoch = None
        self.laps = 0
        self.epoch_changes = 0
        self.producer_drops = 0
        self._last_dropped = 0

    def snapshot(self, view):
        """Sample the ring header and track observed loss for the records this reader covers."""
        header = _HEADER.unpack_from(view, 0)
        magic, version, _hb, data_bytes, _pid, epoch, reserve, commit, _c, dropped = header
        if magic != MAGIC or version != VERSION or data_bytes != DATA_BYTES:
            return None
        if self.epoch != epoch:
            # Like AcMessageRing_ReadNextSized: the cursors are 32-bit, so after a rollover a small
            # reserve no longer shows the early records are there; the writer's wrapped word does.
            wrapped = _WRAPPED.unpack_from(view, _WRAPPED_OFFSET)[0]
            reads_backlog = reserve <= DATA_BYTES and not wrapped
            if self.epoch is not None:
                self.epoch_changes += 1
            if reads_backlog or self.epoch is not None:
                # Include prior drops with backlog and all drops in an epoch that starts mid-read.
                self.producer_drops += dropped
            self.cursor = 0 if reads_backlog else commit
            self.epoch = epoch
            self._last_dropped = dropped
        elif dropped > self._last_dropped:
            self.producer_drops += dropped - self._last_dropped
            self._last_dropped = dropped
        return header

    def read_next(self, view):
        """Return ('record', direction, queue_id, client_time, sequence, payload), ('lapped',),
        ('epoch_changed',), ('none',) or ('no_ring',). `view` is the whole section (header + data)."""
        while True:
            header = self.snapshot(view)
            if header is None:
                return ("no_ring",)
            epoch, commit = header[5], header[7]
            available = (commit - self.cursor) & 0xFFFFFFFF
            if available == 0:
                return ("none",)
            if available > DATA_BYTES:
                self.cursor = commit
                self.laps += 1
                return ("lapped",)
            start = self.cursor
            offset = start & (DATA_BYTES - 1)
            tail = DATA_BYTES - offset
            if tail < RECORD_BYTES:
                self.cursor = (start + tail) & 0xFFFFFFFF
                continue
            at = HEADER_BYTES + offset
            size, payload_bytes, sequence, direction, _flags, queue_id, client_time = \
                _RECORD.unpack_from(view, at)
            shaped = (size >= RECORD_BYTES and size % 8 == 0 and size <= tail and size <= available
                      and (direction == DIR_PAD or record_bytes(payload_bytes) == size))
            payload = bytes(view[at + RECORD_BYTES:at + RECORD_BYTES + payload_bytes]) \
                if shaped and direction != DIR_PAD else b""
            after = self.snapshot(view)
            if after is None:
                return ("no_ring",)
            if after[5] != epoch:
                # The writer restarted while we copied. The snapshot already attached to it.
                return ("epoch_changed",)
            reserve = after[6]
            if ((reserve - start) & 0xFFFFFFFF) > DATA_BYTES or not shaped:
                self.cursor = after[7]
                self.laps += 1
                return ("lapped",)
            self.cursor = (start + size) & 0xFFFFFFFF
            if direction == DIR_PAD:
                continue
            return ("record", direction, queue_id, client_time, sequence, payload)


def opcode_label(direction, payload):
    """The message type, plus the event or action type inside a game event or action."""
    if len(payload) < 4:
        return "short"
    opcode = struct.unpack_from("<I", payload, 0)[0]
    if opcode == GAME_EVENT and len(payload) >= 16:
        return f"F7B0/{struct.unpack_from('<I', payload, 12)[0]:04X}"
    if opcode == GAME_ACTION and len(payload) >= 12:
        return f"F7B1/{struct.unpack_from('<I', payload, 8)[0]:04X}"
    return f"{opcode:04X}"


def is_initialized(view):
    """Whether `view` starts with this reader's v1 ring header (magic, version and sizes)."""
    return _HEADER.unpack_from(view, 0)[:4] == (MAGIC, VERSION, HEADER_BYTES, DATA_BYTES)


@contextmanager
def open_view(instance_suffix="", *, names=None, writable=False):
    """Yield (view, name) for the first existing Global or Local section that holds an initialized
    v1 ring. Opens existing mappings only, never creates one (#5152). A section that exists but
    is not an initialized ring (a stale or foreign one) is skipped for the next name, so a live
    Local writer is still found behind an unusable Global section."""
    if sys.platform != "win32":
        raise OSError("the live message ring requires Windows")
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    kernel32.OpenFileMappingW.restype = wintypes.HANDLE
    kernel32.MapViewOfFile.argtypes = (
        wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_size_t)
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.UnmapViewOfFile.argtypes = (ctypes.c_void_p,)
    kernel32.UnmapViewOfFile.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel32.CloseHandle.restype = wintypes.BOOL

    size = HEADER_BYTES + DATA_BYTES
    access = _FILE_MAP_WRITE if writable else _FILE_MAP_READ
    open_error = None
    for base in names if names is not None else (NAME_GLOBAL, NAME_LOCAL):
        name = base + instance_suffix
        handle = kernel32.OpenFileMappingW(access, False, name)
        if not handle:
            error = ctypes.WinError(ctypes.get_last_error())
            if not isinstance(error, FileNotFoundError):
                open_error = error
            continue
        try:
            address = kernel32.MapViewOfFile(handle, access, 0, 0, size)
            if not address:
                open_error = ctypes.WinError(ctypes.get_last_error())
                continue
            try:
                buffer = (ctypes.c_ubyte * size).from_address(address)
                with memoryview(buffer).cast("B") as view:
                    if not is_initialized(view):
                        open_error = OSError(f"{name} is not an initialized v1 message ring")
                        continue
                    if writable:
                        yield view, name
                    else:
                        with view.toreadonly() as readonly:
                            yield readonly, name
            finally:
                kernel32.UnmapViewOfFile(address)
        finally:
            kernel32.CloseHandle(handle)
        return
    if open_error is not None:
        raise open_error
    raise FileNotFoundError("ring absent (is the bridge running?)")


def writer_start_tokens(pid, instance_suffix):
    """Creation FILETIMEs published for this pid on the instance's message rings."""
    tokens = set()
    for base in (NAME_GLOBAL, NAME_LOCAL):
        try:
            with open_view(instance_suffix, names=(base,)) as (view, _):
                identity = _WRITER_IDENTITY.unpack_from(view)
                if (identity == _WRITER_IDENTITY.unpack_from(view)
                        and identity[:5] == (MAGIC, VERSION, HEADER_BYTES, DATA_BYTES, pid)
                        and identity[5]):
                    tokens.add(identity[5])
        except OSError:
            continue
    return tokens


def _read_corpus_records(corpus, end):
    for index in count(1):
        remaining = end - corpus.tell()
        if remaining == 0:
            return
        if remaining < _CORPUS_RECORD.size:
            raise ValueError(f"truncated corpus record {index} header")
        header = corpus.read(_CORPUS_RECORD.size)
        if len(header) != _CORPUS_RECORD.size:
            raise ValueError(f"truncated corpus record {index} header")
        direction, queue_id, client_time, size = _CORPUS_RECORD.unpack(header)
        if direction not in (DIR_INBOUND, DIR_OUTBOUND) or size > _CORPUS_MAX_PAYLOAD:
            raise ValueError(f"invalid corpus record {index} header")
        if size > remaining - _CORPUS_RECORD.size:
            raise ValueError(f"truncated corpus record {index} payload")
        payload = corpus.read(size)
        if len(payload) != size:
            raise ValueError(f"truncated corpus record {index} payload")
        yield direction, queue_id, client_time, payload


@contextmanager
def read_corpus(path):
    """Open a corpus as (loss, records), where v1 has unknown loss (None).

    Iterate (direction, queue_id, client_time, payload) records inside the context.
    """
    with open(path, "rb") as corpus:
        header = corpus.read(_CORPUS_HEADER.size)
        if len(header) != _CORPUS_HEADER.size:
            raise ValueError("expected an AMCR corpus header")
        magic, version = _CORPUS_HEADER.unpack(header)
        if magic != _CORPUS_MAGIC or version not in (1, _CORPUS_VERSION):
            raise ValueError("expected an AMCR v1 or v2 corpus header")
        end = corpus.seek(0, SEEK_END)
        loss = None
        if version == _CORPUS_VERSION:
            end -= _CORPUS_TRAILER.size
            if end < _CORPUS_HEADER.size:
                raise ValueError("missing AMCR v2 loss trailer")
            corpus.seek(end)
            trailer = corpus.read(_CORPUS_TRAILER.size)
            if len(trailer) != _CORPUS_TRAILER.size or not trailer.startswith(_CORPUS_TRAILER_MAGIC):
                raise ValueError("missing or invalid AMCR v2 loss trailer")
            _, laps, epoch_changes, producer_drops = _CORPUS_TRAILER.unpack(trailer)
            loss = CorpusLoss(laps, epoch_changes, producer_drops)
        corpus.seek(_CORPUS_HEADER.size)
        yield loss, _read_corpus_records(corpus, end)


def summarize(view, seconds, poll=0.01, *, corpus=None):
    """Drain the ring for `seconds`, count records, and optionally write them to a binary stream."""
    reader = Reader()
    counts = Counter()
    total_bytes = Counter()
    if reader.snapshot(view) is None:
        raise RuntimeError("the section is not an initialized v1 message ring")
    if corpus is not None:
        corpus.write(_CORPUS_HEADER.pack(_CORPUS_MAGIC, _CORPUS_VERSION))
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = reader.read_next(view)
        if result[0] == "record":
            _, direction, queue_id, client_time, _seq, payload = result
            if corpus is not None:
                corpus.write(_CORPUS_RECORD.pack(direction, queue_id, client_time, len(payload)))
                corpus.write(payload)
            side = "in" if direction == DIR_INBOUND else "out"
            counts[(side, opcode_label(direction, payload))] += 1
            total_bytes[side] += len(payload)
        elif result[0] == "no_ring":
            raise RuntimeError("the section is not an initialized v1 message ring")
        elif result[0] == "none":
            time.sleep(poll)
    header = reader.snapshot(view)
    if header is None:
        raise RuntimeError("the section is not an initialized v1 message ring")
    loss = CorpusLoss(reader.laps, reader.epoch_changes, reader.producer_drops)
    if corpus is not None:
        corpus.write(_CORPUS_TRAILER.pack(_CORPUS_TRAILER_MAGIC, loss.laps,
                                          loss.epoch_changes, loss.producer_drops))
    return {"counts": counts, "bytes": total_bytes, "laps": reader.laps,
            "dropped": header[9], "committed": header[8], "writer_pid": header[4], "loss": loss}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seconds", type=float, default=10.0)
    parser.add_argument("--instance-suffix", default="", help="'.i<n>' for bridge instance n > 0")
    parser.add_argument("--record", metavar="FILE", help="write a local corpus to a new file")
    args = parser.parse_args(argv)
    with ExitStack() as stack:
        try:
            view, name = stack.enter_context(open_view(args.instance_suffix))
        except OSError as error:
            print(error, file=sys.stderr)
            return 1
        # Created only now: open_view has already found an initialized ring.
        corpus = stack.enter_context(open(args.record, "xb") if args.record else nullcontext())
        try:
            summary = summarize(view, args.seconds, corpus=corpus)
        except RuntimeError as error:
            # The ring stopped being one mid-read. A capture without its loss trailer is not a
            # valid corpus, so remove the file this run created rather than leave it behind.
            if corpus is not None:
                corpus.close()
                os.remove(args.record)
            print(error, file=sys.stderr)
            return 1
    print(f"{name}: writer pid {summary['writer_pid']}, {summary['committed']} records this epoch, "
          f"{summary['dropped']} dropped, {summary['laps']} laps while reading")
    loss = summary["loss"]
    if loss.incomplete:
        print(f"incomplete capture: {loss.laps} reader laps, {loss.epoch_changes} epoch changes, "
              f"{loss.producer_drops} producer drops")
    print(f"read {sum(summary['counts'].values())} records "
          f"(in {summary['bytes']['in']} bytes, out {summary['bytes']['out']} bytes)")
    for (side, label), count in summary["counts"].most_common():
        print(f"  {side:3} {label:12} {count}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
