"""The records of a server's DAT overlay file (.ovl), as datpipe's DatOverlay.Read walks them."""

from __future__ import annotations

import hashlib
import os
import struct
import zlib
from pathlib import Path

from tools.rendition.dat_source_v1 import DAT_OVERLAY_HEADER

STORED, PURGED, ITERATION_APPLIED = 1, 2, 3
_HEAD = struct.Struct("<BIIBI")  # kind, id, iteration, compressed, size

# Read by the game (AcPreparedOverlay.cpp): the header, then for each file a u32 count and that many
# u32 id + SHA-256 entries, ids ascending.
PREPARED_RECORDS_NAME = "overlay-records-v1.bin"
PREPARED_RECORDS_HEADER = b"MKOP\x01\x00\x00\x00"
CELL_FILE = "client_cell_1.ovl"
PREPARED_RECORDS_FILES = ("client_portal.ovl", CELL_FILE, "client_local_English.ovl")


def record_ids(path: Path) -> frozenset[int]:
    """Every id the file stores or deletes. ValueError unless it is records to its end: the client cuts a
    broken tail off when it opens the file, so what was made from it would no longer match."""
    length = path.stat().st_size
    position = len(DAT_OVERLAY_HEADER)
    ids = set()
    with path.open("rb") as stream:
        if stream.read(position) != DAT_OVERLAY_HEADER:
            raise ValueError(f"{path} is not a DAT overlay")
        while position < length:
            stream.seek(position)
            data = stream.read(_HEAD.size)
            if len(data) < _HEAD.size:
                raise ValueError(f"{path} is cut off")
            kind, record, _iteration, compressed, size = _HEAD.unpack(data)
            if kind not in (STORED, PURGED, ITERATION_APPLIED) or compressed > 1 or (kind != STORED and size):
                raise ValueError(f"{path} has a damaged record at byte {position}")
            if kind != ITERATION_APPLIED:
                ids.add(record)
            position += _HEAD.size + size
    if position != length:
        raise ValueError(f"{path} is cut off")
    return frozenset(ids)


def content_digests(path: Path, length: int) -> dict[int, bytes]:
    """The SHA-256 of each record's current content in the file's first `length` bytes, uncompressed, and
    zeros for a deleted record. The client only appends, so those bytes are what a slot was prepared from."""
    digests = {}
    with path.open("rb") as stream:
        data = stream.read(length)
    position = len(DAT_OVERLAY_HEADER)
    if len(data) != length or data[:position] != DAT_OVERLAY_HEADER:
        raise ValueError(f"{path} is not a DAT overlay of {length} bytes")
    while position < length:
        if length - position < _HEAD.size:
            raise ValueError(f"{path} is cut off")
        kind, record, _iteration, compressed, size = _HEAD.unpack_from(data, position)
        position += _HEAD.size
        if kind not in (STORED, PURGED, ITERATION_APPLIED) or size > length - position:
            raise ValueError(f"{path} has a damaged record at byte {position - _HEAD.size}")
        content = data[position:position + size]
        position += size
        if kind == STORED:
            # A compressed record is its length and a zlib stream.
            digests[record] = hashlib.sha256(zlib.decompress(content[4:]) if compressed else content).digest()
        elif kind == PURGED:
            digests[record] = bytes(32)
    return digests


def _records_bytes(digests_by_file: dict[str, dict[int, bytes]]) -> bytes:
    parts = [PREPARED_RECORDS_HEADER]
    for name in PREPARED_RECORDS_FILES:
        digests = digests_by_file.get(name, {})
        parts.append(struct.pack("<I", len(digests)))
        parts.extend(struct.pack("<I", record) + digests[record] for record in sorted(digests))
    return b"".join(parts)


def land_records(overlay: Path) -> bytes:
    """The overlay's land records in the form of a slot's record file, for a world set baked from them."""
    path = overlay / CELL_FILE
    return _records_bytes({CELL_FILE: content_digests(path, path.stat().st_size)} if path.is_file() else {})


def write_prepared_records(slot_root: Path, source: dict) -> None:
    """Record which overlay records a Local slot was prepared from, so the game draws the slot's content only
    for records that still match the server's (#10013). Without the file it draws them from the DATs, so a
    failure here only prints."""
    target = slot_root / PREPARED_RECORDS_NAME
    try:
        target.unlink(missing_ok=True)
        if not source["overlay"]:
            return
        stamps = source["overlay_files"]
        records = _records_bytes({name: content_digests(Path(source["overlay"]) / name, stamps[name]["bytes"])
                                  for name in PREPARED_RECORDS_FILES if name in stamps})
        temporary = target.with_suffix(".tmp")
        temporary.write_bytes(records)
        os.replace(temporary, target)
    except (OSError, ValueError, zlib.error) as error:
        print(f"[cookless] the server's changed places will draw from the DATs: {error}", flush=True)
