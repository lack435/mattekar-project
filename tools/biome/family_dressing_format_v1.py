"""ACBK family dressing format, strict readers, and shared record types."""

from __future__ import annotations

from dataclasses import dataclass
import hashlib
from pathlib import Path
import struct
from tools.biome import compact_coverage_v1 as compact
from tools.biome import contracts_v1 as contracts
from tools.biome import family_v1 as family
from tools.biome import production_v1 as production


MAGIC = b"ACBK"
VERSION = 1
FORMAT_REVISION = "mattekar-biome-family-dressing-v1"
WORLD_SIDE = compact.WORLD_SIDE
REGION_SIDE = compact.REGION_SIDE
LATTICE_SIDE = production.REMASTERED_FINE_MICRO_GRID_SIDE  # 32 candidates per axis, 6 m
BLOCK_CM = production.GRID_SIDE * production.CELL_CENTIMETERS
SURFACE_FRAME_BYTES = compact.SURFACE_FRAME_BYTES
HEADER = struct.Struct("<4sIIQIHIIIIQ32s32s32s32s32s32s")
ENTRY = struct.Struct("<IiIIII32sQ")
RECORD = struct.Struct("<BBHHHhH")
ENTRY_FLAG_COMPLETE = compact.ENTRY_FLAG_COMPLETE
ENTRY_FLAG_INCOMPLETE = compact.ENTRY_FLAG_INCOMPLETE
ENTRY_FLAGS = compact.ENTRY_FLAGS
SCALE_UNIT = 4096  # stored scale is scale * 4096, so 0.0002 .. 16.0
# Records one block may carry (12 MiB of records); the C++ reader bounds allocations by it.
MAX_RECORDS_PER_BLOCK = 1 << 20
# Kit and species table bytes; the C++ reader keeps the table resident and rejects more.
MAX_TABLE_BYTES = 64 * 1024
# base_z + any u16 delta must stay an int32 for the runtime's LocalZcm.
MAX_BASE_Z = 2 ** 31 - 1 - 0xFFFF
ALIGN_UPRIGHT = 0
ALIGN_SURFACE = 1
MAX_RAW_FILE_BYTES = compact.MAX_RAW_FILE_BYTES
MAX_COMPRESSED_FILE_BYTES = compact.MAX_COMPRESSED_FILE_BYTES
XZ_PROBE_LIMIT_BYTES = compact.XZ_PROBE_LIMIT_BYTES

class FamilyDressingError(RuntimeError):
    pass


def _fail(message: str) -> None:
    raise FamilyDressingError(message)


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


@dataclass(frozen=True)
class Species:
    key: str
    layer: int
    response: int
    alignment: int
    flags: int

def _printable(raw: bytes) -> bool:
    return bool(raw) and all(0x20 <= byte <= 0x7E for byte in raw)


def _ascii_field(value: str) -> bytes:
    raw = value.encode("ascii")
    if not _printable(raw) or len(raw) > 255:
        _fail("table string must be 1..255 printable ASCII bytes")
    return bytes((len(raw),)) + raw


def flags_valid(flags: int, layer: int) -> bool:
    """AcBiomePlacementContract::FlagsValid: fine clearance only on Remastered Micro, town
    clearance never with fine clearance, and Remastered-only never without one of them."""
    fine = bool(flags & contracts.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE)
    town = bool(flags & contracts.PLACEMENT_FLAG_FINE_TOWN_CLEARANCE)
    remastered = bool(flags & contracts.PLACEMENT_FLAG_REMASTERED_ONLY)
    micro = layer == contracts.Layer.MICRO
    return (
        not flags & ~contracts.KNOWN_PLACEMENT_FLAGS
        and (not fine or (micro and remastered))
        and (not town or (not fine and micro and remastered))
        and (not remastered or fine or town)
    )

def parse_table(data: bytes) -> tuple[tuple[tuple[str, str, int], ...], tuple[Species, ...]]:
    view = memoryview(data)
    cursor = 0

    def read_string() -> str:
        nonlocal cursor
        if cursor >= len(view):
            _fail("ACBK table is truncated")
        length = view[cursor]
        cursor += 1
        raw = bytes(view[cursor:cursor + length])
        cursor += length
        if len(raw) != length or not _printable(raw):
            _fail("ACBK table string is invalid")
        return raw.decode("ascii")

    def read(fmt: str):
        nonlocal cursor
        size = struct.calcsize(fmt)
        if cursor + size > len(view):
            _fail("ACBK table is truncated")
        values = struct.unpack_from(fmt, view, cursor)
        cursor += size
        return values

    (kit_count,) = read("<H")
    kits = []
    for _ in range(kit_count):
        key = read_string()
        family_key = read_string()
        (revision,) = read("<I")
        if family_key not in family.FAMILY_TERRAIN_TYPES:
            _fail("ACBK kit names an unknown dressing family")
        kits.append((key, family_key, revision))
    (species_count,) = read("<H")
    species = []
    for _ in range(species_count):
        key = read_string()
        layer, response, alignment, reserved, flags = read("<BBBBI")
        if (
            layer not in (contracts.Layer.MICRO, contracts.Layer.MESO)
            or response not in tuple(contracts.ResponseClass)
            or alignment not in (ALIGN_UPRIGHT, ALIGN_SURFACE) or reserved
            or not flags_valid(flags, layer)
        ):
            _fail("ACBK species row is invalid")
        species.append(Species(key, layer, response, alignment, flags))
    if cursor != len(view):
        _fail("ACBK table has trailing bytes")
    if len({k for k, _, _ in kits}) != len(kits) or len({s.key for s in species}) != len(species):
        _fail("ACBK table keys are duplicated")
    return tuple(kits), tuple(species)

@dataclass(frozen=True)
class Placement:
    kit: str
    species: str
    x_cm: int
    y_cm: int
    z_cm: int
    yaw_turn_i16: int
    scale: float


@dataclass(frozen=True)
class Block:
    word: int
    flags: int
    base_z: int
    frames: bytes
    placements: tuple[Placement, ...]


def parse(path: Path) -> tuple[dict[str, object], tuple[Block, ...]]:
    """Whole-artifact strict parse for tools and tests."""
    data = path.read_bytes()
    if len(data) < HEADER.size:
        _fail("ACBK is truncated")
    (
        magic, version, header_bytes, file_bytes, origin_word, side, block_count, entry_bytes,
        table_offset, table_len, payload_offset, source_hash, scenery_hash, terrain_hash,
        classifier, recipe, payload_hash,
    ) = HEADER.unpack_from(data)
    if (
        magic != MAGIC or version != VERSION or header_bytes != HEADER.size
        or file_bytes != len(data) or file_bytes > MAX_RAW_FILE_BYTES
        or side <= 0 or side > WORLD_SIDE or origin_word > 0xFEFE
        or (origin_word >> 8) + side > WORLD_SIDE or (origin_word & 0xFF) + side > WORLD_SIDE
        or block_count != side * side or entry_bytes != ENTRY.size
        or table_offset != HEADER.size or table_len == 0 or table_len > MAX_TABLE_BYTES
        or payload_offset != table_offset + table_len + block_count * ENTRY.size
        or payload_offset > len(data)
        or bytes(32) in (source_hash, scenery_hash, terrain_hash, classifier, recipe)
        or _sha(data[payload_offset:]) != payload_hash
    ):
        _fail("ACBK header or payload identity is invalid")
    kits, species = parse_table(data[table_offset:table_offset + table_len])
    blocks = []
    previous_word = -1
    expected_offset = 0
    entries_start = table_offset + table_len
    for index in range(block_count):
        word, base_z, count, offset, length, flags, digest, reserved = ENTRY.unpack_from(
            data, entries_start + index * ENTRY.size,
        )
        if (
            word <= previous_word or word > 0xFEFE
            or not (origin_word >> 8) <= (word >> 8) < (origin_word >> 8) + side
            or not (origin_word & 0xFF) <= (word & 0xFF) < (origin_word & 0xFF) + side
            or flags not in ENTRY_FLAGS or reserved
            or (flags == ENTRY_FLAG_INCOMPLETE and count)
            or count > MAX_RECORDS_PER_BLOCK or base_z > MAX_BASE_Z
            or offset != expected_offset
            or length != SURFACE_FRAME_BYTES + count * RECORD.size
            or payload_offset + offset + length > len(data)
        ):
            _fail("ACBK block directory is noncanonical")
        previous_word = word
        block_payload = data[payload_offset + offset:payload_offset + offset + length]
        if _sha(struct.pack("<IiI", word, base_z, count) + block_payload) != digest:
            _fail("ACBK block digest is invalid")
        frames = block_payload[:SURFACE_FRAME_BYTES]
        placements = []
        previous_key = None
        for record_index in range(count):
            kit, species_index, x_cm, y_cm, z_delta, yaw, scale = RECORD.unpack_from(
                block_payload, SURFACE_FRAME_BYTES + record_index * RECORD.size,
            )
            key = (x_cm, y_cm, kit, species_index)
            if (
                kit >= len(kits) or species_index >= len(species)
                or x_cm >= BLOCK_CM or y_cm >= BLOCK_CM or scale == 0
                or (previous_key is not None and key <= previous_key)
            ):
                _fail("ACBK placement record is invalid or out of order")
            previous_key = key
            placements.append(Placement(
                kits[kit][0], species[species_index].key, x_cm, y_cm, base_z + z_delta, yaw,
                scale / SCALE_UNIT,
            ))
        blocks.append(Block(word, flags, base_z, frames, tuple(placements)))
        expected_offset = offset + length
    if payload_offset + expected_offset != len(data):
        _fail("ACBK payload has trailing bytes")
    metadata = {
        "origin_word": origin_word,
        "side": side,
        "kits": kits,
        "species": species,
        "source_sha256": source_hash.hex(),
        "scenery_sha256": scenery_hash.hex(),
        "terrain_sha256": terrain_hash.hex(),
        "family_classifier_sha256": classifier.hex(),
        "recipe_sha256": recipe.hex(),
    }
    return metadata, tuple(blocks)
