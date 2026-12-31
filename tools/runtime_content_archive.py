"""Strict validator and inspector for Mattekar ACARCH01 runtime-content archives."""

from __future__ import annotations

import argparse
import contextlib
import dataclasses
import hashlib
import io
import json
import math
import os
import struct
from pathlib import Path
from typing import BinaryIO


MAGIC = b"ACARCH01"
# By minor version. 1.1 may store a record as an LZ4 block; a digest is always of the stored bytes.
GENERATOR_CONTRACTS = (
    b"mattekar.runtime-content-archive.v1;header=256;entry=96;alignment=64;codec=none",
    b"mattekar.runtime-content-archive.v1.1;header=256;entry=96;alignment=64;codec=none|lz4-block;digest=stored",
    # A further game data folder's archive (tools/rendition/shared_archives_v1.py): an entry with flag 1 is in
    # the base, shared/<first 8 bytes of its header digest>.accontent, at the offset it gives there.
    b"mattekar.runtime-content-archive.v1.2;header=256;entry=96;alignment=64;codec=none|lz4-block;digest=stored;"
    b"flags=none|in-base;base=shared",
)
SHARED_MINOR = 2
FLAG_IN_BASE = 1
CODEC_NONE = 0
CODEC_LZ4_BLOCK = 1
HEADER_BYTES = 256
ENTRY_BYTES = 96
ALIGNMENT = 64
MAX_ARCHIVE_BYTES = 64 * 1024 * 1024 * 1024
MAX_RECORDS = 2_000_000
MAX_RECORD_BYTES = 2_147_483_647
MINIMUM_NORMAL_LENGTH_SQUARED = 1.0e-12
MINIMUM_SCALE_MAGNITUDE = 1.0e-8
MAX_SOUND_SAMPLE_RATE = 384_000
# Must match RuntimeContentArchive.MaxSoundFrameCount; a defensive symmetry bound on ACWV size.
MAX_SOUND_FRAME_COUNT = 200_000_000
KNOWN_KINDS = {
    1: "texture2d",
    2: "static-mesh",
    3: "skeletal-mesh",
    4: "animation",
    5: "material-binding",
    6: "sound",
    7: "skeleton",
    8: "effect-descriptor",
    9: "palette-index",
    10: "default-palette",
    11: "unsupported",
    12: "setup-parts",
    13: "original-view-degrade",
    14: "original-view-entity-surfaces",
    15: "original-view-entity-sphere",
}
ENTRY = struct.Struct("<HHIIIQQQII32s16s")


class ArchiveError(RuntimeError):
    """The archive is unsupported, malformed, non-canonical, or corrupt."""


@dataclasses.dataclass(frozen=True)
class ArchiveEntry:
    kind: int
    source_id: int
    variant: int
    offset: int
    stored_bytes: int
    raw_bytes: int
    sha256: bytes

    @property
    def key(self) -> tuple[int, int, int]:
        return (self.kind, self.source_id, self.variant)


@dataclasses.dataclass(frozen=True)
class ArchiveReport:
    path: str
    file_bytes: int
    record_count: int
    data_bytes: int
    source_identity: str
    generator_identity: str
    kinds: dict[str, int]

    def as_dict(self) -> dict[str, object]:
        return dataclasses.asdict(self)


@dataclasses.dataclass(frozen=True)
class _AcanClip:
    animation_id: int
    frame_count: int


@dataclasses.dataclass(frozen=True)
class _AcanCycle:
    dependencies: tuple[tuple[int, int], ...]


def _u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def _u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def _u64(data: bytes, offset: int) -> int:
    return struct.unpack_from("<Q", data, offset)[0]


def _f32(value: float) -> float:
    try:
        result = struct.unpack("<f", struct.pack("<f", value))[0]
    except (OverflowError, struct.error) as exc:
        raise ArchiveError("ACAN v2 float32 calculation overflow") from exc
    if not math.isfinite(result):
        raise ArchiveError("ACAN v2 float32 calculation overflow")
    return result


def unpack_lz4_block(block: bytes, raw_bytes: int) -> bytes:
    """An LZ4 block's content (https://github.com/lz4/lz4/blob/dev/doc/lz4_Block_format.md)."""
    result = bytearray()
    position = 0

    def length(nibble: int) -> int:
        nonlocal position
        more = 255 if nibble == 15 else 0
        while more == 255:
            more = block[position]
            position += 1
            nibble += more
        return nibble

    try:
        while True:
            token = block[position]
            position += 1
            literals = length(token >> 4)
            if position + literals > len(block):
                raise ArchiveError("LZ4 literals run past their block")
            result += block[position:position + literals]
            position += literals
            if position == len(block):
                break
            offset = block[position] | block[position + 1] << 8
            position += 2
            count = length(token & 15) + 4
            start = len(result) - offset
            if offset == 0 or start < 0:
                raise ArchiveError("LZ4 match starts before its block")
            if len(result) + count > raw_bytes:
                raise ArchiveError("LZ4 block unpacks to more than the recorded size")
            if offset >= count:
                result += result[start:start + count]
            else:
                result += (bytes(result[start:]) * (count // offset + 1))[:count]
    except IndexError as exc:
        raise ArchiveError("LZ4 block is truncated") from exc
    if len(result) != raw_bytes:
        raise ArchiveError("LZ4 block does not unpack to the recorded size")
    return bytes(result)


def open_base(path: Path) -> BinaryIO | None:
    """The archive this one shares records with, or None for a full archive."""
    with path.open("rb") as file:
        header = _read_exact(file, 0, HEADER_BYTES, "header")
    if _u16(header, 10) != SHARED_MINOR:
        return None
    base_id = header[232:256]
    base = (path.parent / "shared" / f"{base_id[:8].hex()}.accontent").open("rb")
    base_header = _read_exact(base, 0, HEADER_BYTES, "base header")
    if (hashlib.sha256(base_header[:200]).digest() != base_header[200:232] or base_header[200:224] != base_id
            or _u16(base_header, 10) >= SHARED_MINOR):
        base.close()
        raise ArchiveError("the base archive is not the one this archive names")
    return base


def read_payload(file: BinaryIO, entry: tuple, base: BinaryIO | None = None) -> bytes:
    """A record's payload, unpacked. ``entry`` is what ``ENTRY`` unpacks from the index, ``base`` what
    ``open_base`` gave."""
    if entry[1] & FLAG_IN_BASE:
        file = base
    codec, offset, stored_bytes, raw_bytes = entry[4:8]
    stored = _read_exact(file, offset, stored_bytes, "record")
    return unpack_lz4_block(stored, raw_bytes) if codec == CODEC_LZ4_BLOCK else stored


def _align(value: int) -> int:
    return (value + ALIGNMENT - 1) // ALIGNMENT * ALIGNMENT


def _read_exact(file: BinaryIO, offset: int, count: int, label: str) -> bytes:
    file.seek(offset)
    value = file.read(count)
    if len(value) != count:
        raise ArchiveError(f"short read for {label}")
    return value


def _hash_range(file: BinaryIO, offset: int, count: int) -> bytes:
    file.seek(offset)
    digest = hashlib.sha256()
    remaining = count
    while remaining:
        block = file.read(min(1024 * 1024, remaining))
        if not block:
            raise ArchiveError("short read while hashing archive")
        digest.update(block)
        remaining -= len(block)
    return digest.digest()


def _require_zero(value: bytes, label: str) -> None:
    if any(value):
        raise ArchiveError(f"{label} must be zero")


def _validate_actx(file: BinaryIO, offset: int, payload_bytes: int) -> None:
    if payload_bytes < 32:
        raise ArchiveError("ACTX header is invalid")
    payload = _read_exact(file, offset, 32, "ACTX header")
    if payload[:4] != b"ACTX":
        raise ArchiveError("ACTX header is invalid")
    major, minor = struct.unpack_from("<HH", payload, 4)
    header_bytes, pixel_format, width, height, flags, pixel_bytes = struct.unpack_from(
        "<IIIIII", payload, 8
    )
    if (major, minor) == (1, 0):
        if header_bytes != 32 or pixel_format != 1 or flags > 1:
            raise ArchiveError("ACTX structure is unsupported")
        if not (1 <= width <= 16384 and 1 <= height <= 16384):
            raise ArchiveError("ACTX dimensions are outside supported bounds")
        if pixel_bytes != width * height * 4 or payload_bytes != 32 + pixel_bytes:
            raise ArchiveError("ACTX pixel extent is invalid")
        return
    if (major, minor) != (2, 0):
        raise ArchiveError("ACTX structure is unsupported")
    _validate_actx_v2(file, offset, payload_bytes)


def _validate_actx_v2(file: BinaryIO, offset: int, payload_bytes: int) -> None:
    if payload_bytes < 64:
        raise ArchiveError("ACTX v2 header is invalid")
    header = _read_exact(file, offset, 64, "ACTX v2 header")
    (major, minor, header_bytes, pixel_format, width, height, flags, mip_count,
     mip_entry_bytes, mip_table_offset, data_offset, data_bytes) = struct.unpack_from(
        "<HHIIIIIIIIII", header, 4
    )
    if (major, minor, header_bytes, mip_entry_bytes, mip_table_offset) != (
            2, 0, 64, 16, 64) or pixel_format not in (1, 2, 3) or flags > 1:
        raise ArchiveError("ACTX v2 structure is unsupported")
    if not (1 <= width <= 16384 and 1 <= height <= 16384):
        raise ArchiveError("ACTX v2 dimensions are outside supported bounds")
    if pixel_format in (2, 3) and (
            width < 4 or height < 4 or width % 4 or height % 4):
        raise ArchiveError("ACTX v2 block-compressed base dimensions are invalid")
    _require_zero(header[48:64], "ACTX v2 reserved bytes")

    dimensions: list[tuple[int, int]] = []
    mip_width, mip_height = width, height
    while True:
        dimensions.append((mip_width, mip_height))
        if mip_width == 1 and mip_height == 1:
            break
        mip_width = max(1, mip_width // 2)
        mip_height = max(1, mip_height // 2)
    expected_data_offset = 64 + len(dimensions) * 16
    if mip_count != len(dimensions) or data_offset != expected_data_offset or \
            payload_bytes != data_offset + data_bytes:
        raise ArchiveError("ACTX v2 extents are non-canonical")

    table = _read_exact(file, offset + 64, mip_count * 16, "ACTX v2 mip table")
    cursor = data_offset
    block_bytes = 8 if pixel_format == 2 else 16
    for mip_index, (expected_width, expected_height) in enumerate(dimensions):
        mip_width, mip_height, mip_offset, mip_bytes = struct.unpack_from(
            "<IIII", table, mip_index * 16
        )
        if pixel_format == 1:
            expected_bytes = expected_width * expected_height * 4
        else:
            expected_bytes = ((expected_width + 3) // 4) * \
                ((expected_height + 3) // 4) * block_bytes
        if (mip_width, mip_height, mip_offset, mip_bytes) != (
                expected_width, expected_height, cursor, expected_bytes):
            raise ArchiveError("ACTX v2 mip table is non-canonical")
        cursor += mip_bytes
    if cursor != payload_bytes:
        raise ArchiveError("ACTX v2 data extent is invalid")


def _finite_float(payload: bytes, offset: int) -> float:
    value = struct.unpack_from("<f", payload, offset)[0]
    if not (-float("inf") < value < float("inf")):
        raise ArchiveError("ACSM contains a non-finite vertex value")
    return value


def _validate_acsm(file: BinaryIO, offset: int, payload_bytes: int) -> None:
    if payload_bytes < 64:
        raise ArchiveError("ACSM header is invalid")
    payload = _read_exact(file, offset, 64, "ACSM header")
    if payload[:4] != b"ACSM":
        raise ArchiveError("ACSM header is invalid")
    major, minor = struct.unpack_from("<HH", payload, 4)
    (header_bytes, section_bytes, vertex_bytes, vertex_count, index_count,
     section_count, section_offset, vertex_offset, index_offset) = struct.unpack_from(
        "<IIIIIIIII", payload, 8
    )
    if (major, minor, header_bytes, section_bytes, vertex_bytes) != (1, 0, 64, 16, 32):
        raise ArchiveError("ACSM structure is unsupported")
    _require_zero(payload[44:64], "ACSM reserved bytes")
    if not (1 <= vertex_count <= 5_000_000):
        raise ArchiveError("ACSM vertex count is outside supported bounds")
    if not (3 <= index_count <= 15_000_000) or index_count % 3:
        raise ArchiveError("ACSM index count is outside supported bounds")
    if not (1 <= section_count <= 65_536):
        raise ArchiveError("ACSM section count is outside supported bounds")
    expected_vertex_offset = 64 + section_count * 16
    expected_index_offset = expected_vertex_offset + vertex_count * 32
    if (section_offset, vertex_offset, index_offset) != (
        64, expected_vertex_offset, expected_index_offset
    ) or payload_bytes != expected_index_offset + index_count * 4:
        raise ArchiveError("ACSM extents are invalid")
    section_table = _read_exact(
        file, offset + section_offset, section_count * 16, "ACSM section table"
    )
    expected_first = 0
    previous_surface: int | None = None
    for number in range(section_count):
        surface, first, count, reserved = struct.unpack_from(
            "<IIII", section_table, number * 16
        )
        if (reserved or first != expected_first or not count or count % 3 or
                first + count > index_count or
                (previous_surface is not None and surface <= previous_surface)):
            raise ArchiveError("ACSM section table is non-canonical")
        expected_first += count
        previous_surface = surface
    if expected_first != index_count:
        raise ArchiveError("ACSM sections do not cover all indices")
    file.seek(offset + vertex_offset)
    for _ in range(vertex_count):
        vertex = file.read(32)
        if len(vertex) != 32:
            raise ArchiveError("short read for ACSM vertices")
        values = [_finite_float(vertex, field * 4) for field in range(8)]
        if sum(value * value for value in values[3:6]) <= MINIMUM_NORMAL_LENGTH_SQUARED:
            raise ArchiveError("ACSM contains a zero normal")
    file.seek(offset + index_offset)
    for _ in range(index_count):
        encoded = file.read(4)
        if len(encoded) != 4:
            raise ArchiveError("short read for ACSM indices")
        if _u32(encoded, 0) >= vertex_count:
            raise ArchiveError("ACSM index is out of bounds")


def _validate_acmb(
    file: BinaryIO, offset: int, payload_bytes: int, source_id: int, variant: int
) -> None:
    if payload_bytes != 64:
        raise ArchiveError("ACMB header is invalid")
    payload = _read_exact(file, offset, 64, "ACMB header")
    if payload[:4] != b"ACMB":
        raise ArchiveError("ACMB header is invalid")
    major, minor = struct.unpack_from("<HH", payload, 4)
    (header_bytes, surface_id, surface_type, texture_source_id, palette_id,
     _color_argb) = struct.unpack_from("<IIIIII", payload, 8)
    translucency, luminosity, diffuse = _finite_values(payload, 32, 3, "ACMB")
    blend_mode = _u32(payload, 44)
    texture_flags = _u32(payload, 48)
    if minor != 0 or header_bytes != 64 or variant != 0 or major not in (1, 2):
        raise ArchiveError("ACMB structure is unsupported")
    if major == 1:
        # v1 keeps the whole tail reserved and zero -- no policy word.
        _require_zero(payload[52:64], "ACMB reserved bytes")
    else:
        # v2 adds a policy word at offset 52. Bit 0 is retired (the #1226 linear additive transfer,
        # removed by #4097): older Local sets may carry it and it is ignored. The remaining tail
        # stays reserved. Mirrors AcRuntimeMaterialBinding.cpp / RuntimeMaterialBindingCodec.cs.
        if _u32(payload, 52) & ~0x1:
            raise ArchiveError("ACMB structure is unsupported")
        _require_zero(payload[56:64], "ACMB reserved bytes")
    if surface_id != source_id or (surface_id and surface_id >> 24 != 0x08):
        raise ArchiveError("ACMB surface identity is invalid")
    known_flags = 0xD0030377
    base_type = surface_type & 0x7
    textured = base_type in (0x2, 0x4)
    if surface_type & ~known_flags or base_type not in (0x1, 0x2, 0x4):
        raise ArchiveError("ACMB surface flags are invalid")
    if (textured and texture_source_id >> 24 not in (0x05, 0x06)) or \
            (not textured and (texture_source_id or palette_id)) or \
            (palette_id and palette_id >> 24 != 0x04):
        raise ArchiveError("ACMB dependencies are invalid")
    expected_texture_flags = 1 if surface_type & 0x200 else 0
    if texture_flags != expected_texture_flags:
        raise ArchiveError("ACMB texture flags are non-canonical")
    if surface_type & 0x10000:
        expected_blend = 3
    elif surface_type & (0x10 | 0x100 | 0x200) or translucency > 0.0:
        expected_blend = 2
    elif surface_type & (0x4 | 0x40000000):
        expected_blend = 1
    else:
        expected_blend = 0
    if blend_mode != expected_blend:
        raise ArchiveError("ACMB blend mode is non-canonical")


def _finite_values(data: bytes, offset: int, count: int, label: str) -> tuple[float, ...]:
    values = struct.unpack_from(f"<{count}f", data, offset)
    if not all(math.isfinite(value) for value in values):
        raise ArchiveError(f"{label} contains a non-finite value")
    return values


def _validate_unit_quaternion(values: tuple[float, ...], label: str) -> None:
    length_squared = sum(value * value for value in values)
    if not 0.999 <= length_squared <= 1.001:
        raise ArchiveError(f"{label} contains a non-unit rotation")


def _validate_acpj(file: BinaryIO, offset: int, payload_bytes: int, source_id: int,
                   variant: int) -> None:
    """ACPJ v1: a human Setup's part hierarchy for Restored part blending (issue #2722)."""
    if payload_bytes < 32:
        raise ArchiveError("ACPJ header is invalid")
    header = _read_exact(file, offset, 32, "ACPJ header")
    magic, major, minor, header_bytes, entry_bytes, part_count, setup_id = struct.unpack_from(
        "<4sHHIIII", header)
    if magic != b"ACPJ" or (major, minor, header_bytes, entry_bytes) != (1, 0, 32, 4):
        raise ArchiveError("ACPJ structure is unsupported")
    _require_zero(header[24:32], "ACPJ reserved bytes")
    if variant != 1 or setup_id != source_id or setup_id >> 24 != 0x02:
        raise ArchiveError("ACPJ identity is invalid")
    if not 1 <= part_count <= 1024 or payload_bytes != 32 + part_count * 4:
        raise ArchiveError("ACPJ extent is invalid")
    table = _read_exact(file, offset + 32, part_count * 4, "ACPJ part table")
    for part in range(part_count):
        parent, reserved = struct.unpack_from("<hH", table, part * 4)
        if reserved or parent == part or not -1 <= parent < part_count:
            raise ArchiveError("ACPJ part table is non-canonical")


def _validate_acrg(file: BinaryIO, offset: int, payload_bytes: int) -> None:
    if payload_bytes < 64:
        raise ArchiveError("ACRG header is invalid")
    header = _read_exact(file, offset, 64, "ACRG header")
    if header[:4] != b"ACRG":
        raise ArchiveError("ACRG header is invalid")
    major, minor = struct.unpack_from("<HH", header, 4)
    header_bytes, part_bytes, part_count, part_offset, setup_id, flags = struct.unpack_from(
        "<IIIIII", header, 8
    )
    if (major, minor, header_bytes, part_bytes) != (1, 0, 64, 64) or flags:
        raise ArchiveError("ACRG structure is unsupported")
    if not (1 <= part_count <= 1024) or setup_id >> 24 != 0x02:
        raise ArchiveError("ACRG identity or part count is outside supported bounds")
    if part_offset != 64 or payload_bytes != 64 + part_count * 64:
        raise ArchiveError("ACRG extent is invalid")
    _require_zero(header[32:64], "ACRG reserved bytes")
    table = _read_exact(file, offset + 64, part_count * 64, "ACRG part table")
    for part_index in range(part_count):
        entry = table[part_index * 64:(part_index + 1) * 64]
        gfx_id, encoded_index = struct.unpack_from("<II", entry)
        if encoded_index != part_index or (gfx_id and gfx_id >> 24 != 0x01):
            raise ArchiveError("ACRG part table is non-canonical")
        scale = _finite_values(entry, 8, 3, "ACRG")
        _finite_values(entry, 20, 3, "ACRG")
        rotation = _finite_values(entry, 32, 4, "ACRG")
        if any(abs(value) <= MINIMUM_SCALE_MAGNITUDE for value in scale):
            raise ArchiveError("ACRG contains a zero scale")
        _validate_unit_quaternion(rotation, "ACRG")
        _require_zero(entry[48:64], "ACRG part reserved bytes")


def _validate_acan(
    file: BinaryIO, offset: int, payload_bytes: int, source_id: int, variant: int
) -> _AcanClip | _AcanCycle | None:
    if payload_bytes < 64:
        raise ArchiveError("ACAN header is invalid")
    header = _read_exact(file, offset, 64, "ACAN header")
    if header[:4] != b"ACAN":
        raise ArchiveError("ACAN header is invalid")
    major, minor = struct.unpack_from("<HH", header, 4)
    if major in (2, 3) and minor == 0:
        return _validate_acan_shared(
            file, offset, payload_bytes, source_id, variant, header
        )
    (header_bytes, transform_bytes, part_count, sample_count, motion_key, flags,
     times_offset, transforms_offset) = struct.unpack_from("<IIIIIIII", header, 8)
    duration = _finite_values(header, 40, 1, "ACAN")[0]
    if (major, minor, header_bytes, transform_bytes, flags) != (1, 0, 64, 28, 1):
        raise ArchiveError("ACAN structure is unsupported")
    if not (1 <= part_count <= 1024 and 2 <= sample_count <= 1_000_000):
        raise ArchiveError("ACAN dimensions are outside supported bounds")
    expected_transforms = (64 + sample_count * 4 + 15) // 16 * 16
    expected_bytes = expected_transforms + sample_count * part_count * 28
    if (times_offset, transforms_offset, payload_bytes) != (64, expected_transforms, expected_bytes):
        raise ArchiveError("ACAN extent is invalid")
    if motion_key == 0 or duration <= 0:
        raise ArchiveError("ACAN motion identity or duration is invalid")
    _require_zero(header[44:64], "ACAN reserved bytes")
    times_bytes = _read_exact(file, offset + 64, sample_count * 4, "ACAN times")
    times = _finite_values(times_bytes, 0, sample_count, "ACAN")
    if abs(times[0]) > 1.0e-6 or any(right <= left for left, right in zip(times, times[1:])):
        raise ArchiveError("ACAN sample times are non-canonical")
    if abs(times[-1] - duration) > 1.0e-5:
        raise ArchiveError("ACAN duration does not match its last sample")
    _require_zero(
        _read_exact(file, offset + 64 + sample_count * 4,
                    transforms_offset - 64 - sample_count * 4, "ACAN padding"),
        "ACAN padding",
    )
    file.seek(offset + transforms_offset)
    for _ in range(sample_count * part_count):
        transform = file.read(28)
        if len(transform) != 28:
            raise ArchiveError("short read for ACAN transforms")
        _finite_values(transform, 0, 3, "ACAN")
        _validate_unit_quaternion(_finite_values(transform, 12, 4, "ACAN"), "ACAN")
    return None


def _validate_acan_shared(
    file: BinaryIO, offset: int, payload_bytes: int, source_id: int, variant: int,
    header: bytes,
) -> _AcanClip | _AcanCycle:
    version = _u16(header, 4)
    header_bytes, role = struct.unpack_from("<II", header, 8)
    if header_bytes != 64 or role not in (1, 2) or (version == 3 and role != 2):
        raise ArchiveError(f"ACAN v{version} structure is unsupported")
    if role == 1:
        transform_bytes, animation_id, part_count, frame_count, transforms_offset = \
            struct.unpack_from("<IIIII", header, 16)
        if transform_bytes != 28 or transforms_offset != 64:
            raise ArchiveError("ACAN v2 shared clip structure is unsupported")
        if animation_id != source_id or variant != 0 or animation_id >> 24 != 0x03:
            raise ArchiveError("ACAN v2 shared clip identity is invalid")
        if not (1 <= part_count <= 1024 and 1 <= frame_count <= 1_000_000):
            raise ArchiveError("ACAN v2 shared clip dimensions are outside supported bounds")
        if payload_bytes != 64 + frame_count * part_count * 28:
            raise ArchiveError("ACAN v2 shared clip extent is invalid")
        _require_zero(header[36:64], "ACAN v2 shared clip reserved bytes")
        file.seek(offset + 64)
        for _ in range(frame_count * part_count):
            transform = file.read(28)
            if len(transform) != 28:
                raise ArchiveError("short read for ACAN v2 shared clip transforms")
            _finite_values(transform, 0, 3, "ACAN v2 shared clip")
            _validate_unit_quaternion(
                _finite_values(transform, 12, 4, "ACAN v2 shared clip"),
                "ACAN v2 shared clip",
            )
        return _AcanClip(animation_id, frame_count)

    descriptor_bytes, setup_id, motion_table_id, motion_key, segment_count, \
        descriptors_offset = struct.unpack_from("<IIIIII", header, 16)
    duration = _finite_values(header, 40, 1, "ACAN v2 cycle")[0]
    flags = _u32(header, 44)
    if descriptor_bytes != 32 or descriptors_offset != 64 or flags > 1:
        raise ArchiveError("ACAN v2 cycle structure is unsupported")
    # Setup.DefaultAnimation has no motion table; only its reserved route permits table 0.
    valid_motion_source = motion_table_id >> 24 == 0x09 or (
        motion_table_id == 0 and motion_key == 0xFFFF0004
    )
    if setup_id != source_id or motion_key != variant or setup_id >> 24 != 0x02 or \
            not valid_motion_source or motion_key == 0:
        raise ArchiveError("ACAN v2 cycle identity is invalid")
    if not 1 <= segment_count <= 4096 or duration <= 0:
        raise ArchiveError("ACAN v2 cycle dimensions are outside supported bounds")
    if payload_bytes != 64 + segment_count * 32:
        raise ArchiveError("ACAN v2 cycle extent is invalid")
    if version == 2:
        _require_zero(header[48:64], "ACAN v2 cycle reserved bytes")
    else:
        control_flags = _u32(header, 60)
        if control_flags > 1:
            raise ArchiveError("ACAN v3 cycle control flags are unsupported")
        if control_flags == 0:
            _require_zero(header[48:60], "ACAN v3 cycle unused angular velocity")
        else:
            omega = _finite_values(header, 48, 3, "ACAN v3 angular velocity")
            # Match FVector3f::IsNearlyZero's default float32 tolerance in DecodeAnimation.
            if all(abs(value) <= _f32(1.0e-4) for value in omega):
                raise ArchiveError("ACAN v3 angular velocity is nearly zero")
    descriptors = _read_exact(
        file, offset + 64, segment_count * 32, "ACAN v2 cycle descriptors"
    )
    expected_start = 0.0
    dependencies: list[tuple[int, int]] = []
    for segment_index in range(segment_count):
        entry_offset = segment_index * 32
        animation_id, low_frame, high_frame, sample_count = struct.unpack_from(
            "<IIII", descriptors, entry_offset
        )
        fps, start, segment_duration = _finite_values(
            descriptors, entry_offset + 16, 3, "ACAN v2 cycle"
        )
        segment_flags = _u32(descriptors, entry_offset + 28)
        hold = bool(segment_flags & 2)
        if animation_id >> 24 != 0x03 or low_frame > high_frame or fps <= 0 or \
                start < 0 or segment_duration <= 0 or segment_flags & ~3 or \
                (hold and segment_flags & 1):
            raise ArchiveError("ACAN v2 cycle descriptor is invalid")
        expected_samples = 1 if hold else high_frame - low_frame + 1
        expected_duration = _f32(expected_samples / fps)
        tolerance = max(1.0e-6, expected_duration * 1.0e-6)
        if sample_count != expected_samples or abs(start - expected_start) > tolerance or \
                abs(segment_duration - expected_duration) > tolerance:
            raise ArchiveError("ACAN v2 cycle descriptor timing is non-canonical")
        dependencies.append((animation_id, high_frame))
        next_start = _f32(expected_start + segment_duration)
        if next_start <= expected_start:
            raise ArchiveError("ACAN v2 cycle descriptor does not advance float32 time")
        expected_start = next_start
    if abs(expected_start - duration) > max(1.0e-5, duration * 1.0e-6):
        raise ArchiveError("ACAN v2 cycle duration is inconsistent")
    return _AcanCycle(tuple(dependencies))


def _validate_acwv(
    file: BinaryIO, offset: int, payload_bytes: int, source_id: int
) -> None:
    if payload_bytes < 64:
        raise ArchiveError("ACWV header is invalid")
    header = _read_exact(file, offset, 64, "ACWV header")
    if header[:4] != b"ACWV":
        raise ArchiveError("ACWV header is invalid")
    major, minor = struct.unpack_from("<HH", header, 4)
    header_bytes, sample_rate = struct.unpack_from("<II", header, 8)
    channels, bits_per_sample = struct.unpack_from("<HH", header, 16)
    frame_count, wave_id, data_offset, data_bytes = struct.unpack_from("<IIII", header, 20)
    if (major, minor, header_bytes, bits_per_sample) != (1, 0, 64, 16):
        raise ArchiveError("ACWV structure is unsupported")
    if channels not in (1, 2) or not (1 <= sample_rate <= MAX_SOUND_SAMPLE_RATE):
        raise ArchiveError("ACWV audio format is outside supported bounds")
    if not (1 <= frame_count <= MAX_SOUND_FRAME_COUNT) or wave_id >> 24 != 0x0A:
        raise ArchiveError("ACWV identity or frame count is outside supported bounds")
    if wave_id != source_id:
        raise ArchiveError("ACWV wave id does not match the record key")
    expected_data_bytes = frame_count * channels * 2
    if data_offset != 64 or data_bytes != expected_data_bytes or \
            payload_bytes != 64 + expected_data_bytes:
        raise ArchiveError("ACWV extent is invalid")
    _require_zero(header[36:64], "ACWV reserved bytes")


def _validate_payload(
    file: BinaryIO, kind: int, source_id: int, variant: int,
    offset: int, payload_bytes: int
) -> _AcanClip | _AcanCycle | None:
    if kind == 1:
        _validate_actx(file, offset, payload_bytes)
    elif kind == 2:
        _validate_acsm(file, offset, payload_bytes)
    elif kind == 5:
        _validate_acmb(file, offset, payload_bytes, source_id, variant)
    elif kind == 4:
        return _validate_acan(file, offset, payload_bytes, source_id, variant)
    elif kind == 6:
        _validate_acwv(file, offset, payload_bytes, source_id)
    elif kind == 7:
        if _read_exact(file, offset, 4, "skeleton magic") == b"ACPJ":
            _validate_acpj(file, offset, payload_bytes, source_id, variant)
        else:
            _validate_acrg(file, offset, payload_bytes)
    elif kind == 11:
        if payload_bytes != 32 or variant != 0:
            raise ArchiveError("ACUR extent or variant is invalid")
        payload = _read_exact(file, offset, 32, "ACUR payload")
        if payload[:4] != b"ACUR" or struct.unpack_from("<HHII", payload, 4) != (1, 0, 32, 2):
            raise ArchiveError("ACUR structure or attempted kind is unsupported")
        reason = _u32(payload, 16)
        if reason not in (1, 2, 3):
            raise ArchiveError("ACUR reason is unsupported")
        _require_zero(payload[20:32], "ACUR reserved bytes")
    elif kind == 12:
        if source_id >> 24 != 2 or variant != 0:
            raise ArchiveError("Setup parts key is invalid")
        _validate_acrg(file, offset, payload_bytes)
    elif kind == 13:
        if source_id >> 24 != 1 or variant != 0 or payload_bytes < 36:
            raise ArchiveError("Original View degrade key or extent is invalid")
        x, y, z, levels = struct.unpack("<3fI", _read_exact(file, offset, 16, "degrade header"))
        if not all(math.isfinite(coord) for coord in (x, y, z)) or payload_bytes != 16 + 20 * levels:
            raise ArchiveError("Original View degrade header is invalid")
        rows = _read_exact(file, offset + 16, payload_bytes - 16, "degrade rows")
        for gfx, _, minimum, ideal, maximum in struct.iter_unpack("<II3f", rows):
            if (gfx and gfx >> 24 != 1) or not all(math.isfinite(dist) for dist in (minimum, ideal, maximum)):
                raise ArchiveError("Original View degrade row is invalid")
    elif kind == 14:
        clamp_variant = 1 << 31
        mesh_variant = variant & ~clamp_variant
        if source_id >> 24 != 1 or payload_bytes % 4 or payload_bytes > 65536 * 4:
            raise ArchiveError("Original View entity surface key or extent is invalid")
        if variant != 0:
            if not variant & clamp_variant or (mesh_variant and mesh_variant >> 24 != 1):
                raise ArchiveError("Original View entity clamp surface key is invalid")
            rows = _read_exact(file, offset, payload_bytes, "entity clamp surfaces")
            previous = 0
            for (surface,) in struct.iter_unpack("<I", rows):
                if surface >> 24 != 8 or surface <= previous:
                    raise ArchiveError("Original View entity clamp surfaces are invalid")
                previous = surface
    elif kind == 15:
        if source_id >> 24 != 1 or variant != 0 or payload_bytes != 16:
            raise ArchiveError("Original View entity sphere key or extent is invalid")
        x, y, z, radius = struct.unpack("<4f", _read_exact(file, offset, 16, "entity drawing sphere"))
        if not all(math.isfinite(value) for value in (x, y, z, radius)) or radius < 0:
            raise ArchiveError("Original View entity drawing sphere is invalid")
    return None


def validate_archive(path: Path) -> ArchiveReport:
    resolved = path.resolve()
    try:
        disk_bytes = resolved.stat().st_size
    except OSError as exc:
        raise ArchiveError(f"cannot stat archive: {exc}") from exc
    if disk_bytes < HEADER_BYTES or disk_bytes > MAX_ARCHIVE_BYTES:
        raise ArchiveError("archive size is outside the supported bounds")

    try:
        with contextlib.ExitStack() as stack, resolved.open("rb") as file:
            header = _read_exact(file, 0, HEADER_BYTES, "header")
            if header[:8] != MAGIC:
                raise ArchiveError("archive magic is not ACARCH01")
            minor_version = _u16(header, 10)
            if _u16(header, 8) != 1 or minor_version >= len(GENERATOR_CONTRACTS):
                raise ArchiveError("archive version is unsupported")
            if _u32(header, 12) != HEADER_BYTES or _u32(header, 16) != ENTRY_BYTES:
                raise ArchiveError("archive structure sizes are unsupported")
            if _u32(header, 20) != 0:
                raise ArchiveError("archive flags are unsupported")

            file_bytes = _u64(header, 24)
            index_offset = _u64(header, 32)
            index_bytes = _u64(header, 40)
            data_offset = _u64(header, 48)
            data_bytes = _u64(header, 56)
            record_count = _u64(header, 64)
            if file_bytes != disk_bytes:
                raise ArchiveError("header file size does not match the archive")
            if record_count == 0 or record_count > MAX_RECORDS:
                raise ArchiveError("record count is outside the supported bounds")
            if index_offset != HEADER_BYTES or index_bytes != record_count * ENTRY_BYTES:
                raise ArchiveError("index extent is not canonical")
            expected_data_offset = _align(index_offset + index_bytes)
            if data_offset != expected_data_offset or data_bytes != file_bytes - data_offset:
                raise ArchiveError("data extent is not canonical")
            if data_offset > file_bytes:
                raise ArchiveError("data offset is outside the archive")
            source_identity = header[72:104]
            generator_identity = header[104:136]
            if not any(source_identity):
                raise ArchiveError("archive identities must be non-zero")
            if generator_identity != hashlib.sha256(GENERATOR_CONTRACTS[minor_version]).digest():
                raise ArchiveError("generator contract identity is unsupported")
            if hashlib.sha256(header[:200]).digest() != header[200:232]:
                raise ArchiveError("header SHA-256 mismatch")
            if minor_version != SHARED_MINOR:
                _require_zero(header[232:256], "header reserved bytes")
            base = open_base(resolved)
            if base is not None:
                stack.callback(base.close)

            index = _read_exact(file, index_offset, index_bytes, "index")
            if hashlib.sha256(index).digest() != header[136:168]:
                raise ArchiveError("index SHA-256 mismatch")
            if _hash_range(file, data_offset, data_bytes) != header[168:200]:
                raise ArchiveError("data SHA-256 mismatch")
            _require_zero(
                _read_exact(file, index_offset + index_bytes,
                            data_offset - index_offset - index_bytes, "index padding"),
                "index padding",
            )

            entries: list[ArchiveEntry] = []
            previous_key: tuple[int, int, int] | None = None
            expected_offset = own_end = data_offset
            kind_counts: dict[str, int] = {}
            acan_clips: dict[int, _AcanClip] = {}
            acan_cycles: list[_AcanCycle] = []
            for entry_number in range(record_count):
                fields = ENTRY.unpack_from(index, entry_number * ENTRY_BYTES)
                (kind, flags, source_id, variant, codec, offset, stored_bytes,
                 raw_bytes, alignment, reserved, payload_hash, reserved_tail) = fields
                if kind not in KNOWN_KINDS:
                    raise ArchiveError(f"entry {entry_number} has unknown kind {kind}")
                packed = codec == CODEC_LZ4_BLOCK and minor_version >= 1
                in_base = flags == FLAG_IN_BASE and base is not None
                if (flags != 0 and not in_base) or not (packed or codec == CODEC_NONE):
                    raise ArchiveError(f"entry {entry_number} uses unsupported flags or codec")
                if alignment != ALIGNMENT or reserved != 0:
                    raise ArchiveError(f"entry {entry_number} has non-canonical alignment or reserved data")
                _require_zero(reserved_tail, f"entry {entry_number} reserved bytes")
                if (stored_bytes == 0 or raw_bytes > MAX_RECORD_BYTES
                        or (stored_bytes >= raw_bytes if packed else stored_bytes != raw_bytes)):
                    raise ArchiveError(f"entry {entry_number} has invalid payload sizes")
                key = (kind, source_id, variant)
                if previous_key is not None and key <= previous_key:
                    raise ArchiveError("archive keys are duplicated or not strictly sorted")
                previous_key = key
                holder = base if in_base else file
                if not in_base:
                    expected_offset = _align(expected_offset)
                if (not in_base and offset != expected_offset) or offset % ALIGNMENT:
                    raise ArchiveError(f"entry {entry_number} payload extent is not canonical")
                end = offset + stored_bytes
                if end > (os.fstat(base.fileno()).st_size if in_base else file_bytes):
                    raise ArchiveError(f"entry {entry_number} payload is outside the archive")
                if not in_base and offset > data_offset:
                    padding_start = own_end
                    _require_zero(
                        _read_exact(file, padding_start, offset - padding_start, "record padding"),
                        "record padding",
                    )
                if _hash_range(holder, offset, stored_bytes) != payload_hash:
                    raise ArchiveError(f"entry {entry_number} payload SHA-256 mismatch")
                payload_file, payload_offset = (
                    (io.BytesIO(read_payload(file, fields, base)), 0) if packed else (holder, offset))
                acan = _validate_payload(
                    payload_file, kind, source_id, variant, payload_offset, raw_bytes
                )
                if isinstance(acan, _AcanClip):
                    acan_clips[acan.animation_id] = acan
                elif isinstance(acan, _AcanCycle):
                    acan_cycles.append(acan)
                entry = ArchiveEntry(kind, source_id, variant, offset, stored_bytes,
                                     raw_bytes, payload_hash)
                entries.append(entry)
                if not in_base:
                    expected_offset = own_end = end
                name = KNOWN_KINDS[kind]
                kind_counts[name] = kind_counts.get(name, 0) + 1
            if expected_offset != file_bytes:
                raise ArchiveError("archive has unindexed trailing data")
            for cycle in acan_cycles:
                for animation_id, high_frame in cycle.dependencies:
                    clip = acan_clips.get(animation_id)
                    if clip is None:
                        raise ArchiveError(
                            "ACAN v2 cycle has a missing shared clip dependency"
                        )
                    if high_frame >= clip.frame_count:
                        raise ArchiveError(
                            "ACAN v2 cycle range exceeds its shared clip"
                        )

            return ArchiveReport(
                path=str(resolved),
                file_bytes=file_bytes,
                record_count=record_count,
                data_bytes=data_bytes,
                source_identity=source_identity.hex(),
                generator_identity=generator_identity.hex(),
                kinds=dict(sorted(kind_counts.items())),
            )
    except OSError as exc:
        raise ArchiveError(f"cannot read archive: {exc}") from exc


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    try:
        report = validate_archive(args.archive)
    except ArchiveError as exc:
        parser.error(str(exc))
    print(json.dumps(report.as_dict(), indent=2, sort_keys=True, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
