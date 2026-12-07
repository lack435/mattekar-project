"""ACBF v1: per-landblock scene/scenery footprint masks from datpipe.

`datpipe export-biome-scenery-footprints` projects every retail static, building and
SceneryGen placement into four exclusion bitmasks per target landblock (8x8 / 24 m, 32x32 /
6 m, 64x64 / 3 m, 128x128 / 1.5 m). A SceneryGen trunk or rock stamps a bounded disc; a
static stamps its ground contact, every 1.5 m cell its opaque geometry touches within the
contact band of the terrain (#4469); a building stamps both. A coarser cell is set when the
shape touches it. The producers read this artifact instead of the former JSON report so one
whole-world run can serve every regional bake.

Layout (little-endian; mirrored from `BiomeSceneryFootprints.Serialize` in
`datpipe/BiomeSceneryFootprints.cs`):

- header (104 bytes): magic `ACBF`, u16 version, u16 header bytes, u32 target count,
  u32 complete count, u32 source block count, u32 placement count, u32 model count,
  32-byte input SHA-256, u32 directory offset, u32 payload offset, u32 payload bytes,
  32-byte payload SHA-256;
- directory: one 20-byte entry per target in ascending landblock order: u32 word,
  u8 status, u8 reserved, u16 reserved, u32 record offset within the payload, u32
  compressed bytes, u32 raw bytes;
- payload: for each complete target, the zlib stream of 337 u64 words: the 8x8 mask,
  then the 32x32, 64x64 and 128x128 masks row-major with bit `(y * side + x)` in word
  `bit // 64`.

Every target carries its own status. A nonzero status means the target failed closed:
one of the nine source blocks in its Moore closure could not be read, generated, or
validated, or referenced a model whose footprint is missing or wider than the closure
guarantees. Such a target has no record; consumers treat it as an incomplete block.
"""

from __future__ import annotations

from dataclasses import dataclass
import hashlib
from pathlib import Path
import struct
import zlib

MAGIC = b"ACBF"
VERSION = 1
HEADER = struct.Struct("<4sHH5I32s3I32s")
ENTRY = struct.Struct("<IBBHIII")
COARSE_GRID_SIDE = 8
FINE_GRID_SIDES = (32, 64, 128)
RECORD_WORDS = 1 + sum(side * side // 64 for side in FINE_GRID_SIDES)
RECORD_BYTES = RECORD_WORDS * 8
WORLD_SIDE = 0xFF
MAXIMUM_TARGETS = WORLD_SIDE * WORLD_SIDE
MAXIMUM_ARTIFACT_BYTES = 256 * 1024 * 1024
SCHEMA = "mattekar.biome-scenery-footprints.acbf.v1"
PRODUCER_REVISION = "adr-0030-scene-and-scenery-footprint-v6"
ARTIFACT_NAME = "biome_scenery_footprints_v1.acbf"

STATUS_COMPLETE = 0
STATUS_NAMES = {
    0: "complete",
    1: "source-missing",
    2: "source-generation-failed",
    3: "placement-cap-exceeded",
    4: "placement-invalid",
    5: "model-missing",
    6: "footprint-exceeds-closure",
}

assert HEADER.size == 104 and ENTRY.size == 20 and RECORD_BYTES == 2696


class FootprintError(ValueError):
    """The artifact is malformed or does not cover the requested targets."""


@dataclass(frozen=True)
class SceneryFootprints:
    """Masks for the requested complete targets plus the requested targets that failed."""

    masks: dict[int, int]
    fine_masks: dict[int, dict[int, int]]
    failed_words: frozenset[int]
    statuses: dict[int, int]
    input_sha256: bytes
    report_sha256: bytes
    target_count: int = 0
    complete_count: int = 0


def _fail(message: str):
    raise FootprintError(message)


def _valid_word(word: int) -> bool:
    return 0 <= word <= 0xFEFE and (word >> 8) <= 0xFE and (word & 0xFF) <= 0xFE


def _decompress_record(compressed: bytes) -> bytes:
    decompressor = zlib.decompressobj()
    try:
        raw = decompressor.decompress(compressed, RECORD_BYTES)
        raw += decompressor.flush()
    except zlib.error as error:
        raise FootprintError("ACBF record is not a valid zlib stream") from error
    if not decompressor.eof or decompressor.unused_data or len(raw) != RECORD_BYTES:
        _fail("ACBF record length or framing is invalid")
    return raw


def _unpack_record(raw: bytes) -> tuple[int, dict[int, int]]:
    words = struct.unpack(f"<{RECORD_WORDS}Q", raw)
    coarse = words[0]
    fine: dict[int, int] = {}
    cursor = 1
    for side in FINE_GRID_SIDES:
        count = side * side // 64
        fine[side] = int.from_bytes(
            struct.pack(f"<{count}Q", *words[cursor:cursor + count]), "little",
        )
        cursor += count
    return coarse, fine


def parse(data: bytes, *, required_targets: tuple[int, ...] | None = None) -> SceneryFootprints:
    """Validate the whole artifact and return masks for `required_targets`.

    With `required_targets` omitted every target is returned. A required target missing
    from the directory is an error; a required target with a nonzero status is reported in
    `failed_words` and has no masks.
    """
    if len(data) > MAXIMUM_ARTIFACT_BYTES:
        _fail("ACBF exceeds the artifact size cap")
    if len(data) < HEADER.size:
        _fail("ACBF is truncated")
    (
        magic, version, header_bytes, target_count, complete_count, source_block_count,
        placement_count, model_count, input_hash, directory_offset, payload_offset,
        payload_bytes, payload_hash,
    ) = HEADER.unpack_from(data)
    if (
        magic != MAGIC or version != VERSION or header_bytes != HEADER.size
        or target_count <= 0 or target_count > MAXIMUM_TARGETS
        or complete_count > target_count
        or directory_offset != HEADER.size
        or payload_offset != HEADER.size + target_count * ENTRY.size
        or payload_offset + payload_bytes != len(data)
        or hashlib.sha256(data[payload_offset:]).digest() != payload_hash
        or input_hash == bytes(32)
    ):
        _fail("ACBF header, layout, or payload identity is invalid")
    for name, value in (
        ("source block", source_block_count), ("placement", placement_count),
        ("model", model_count),
    ):
        if value > (1 << 24):
            _fail(f"ACBF {name} count is invalid")

    wanted = None if required_targets is None else set(required_targets)
    if wanted is not None and (
        not wanted or len(wanted) != len(required_targets)
        or any(not _valid_word(word) for word in wanted)
    ):
        _fail("requested footprint targets are empty, duplicate, or outside the world")

    statuses: dict[int, int] = {}
    masks: dict[int, int] = {}
    fine_masks: dict[int, dict[int, int]] = {side: {} for side in FINE_GRID_SIDES}
    failed: set[int] = set()
    previous_word = -1
    expected_offset = 0
    complete = 0
    for index in range(target_count):
        word, status, reserved_byte, reserved_half, record_offset, compressed_bytes, raw_bytes = (
            ENTRY.unpack_from(data, directory_offset + index * ENTRY.size)
        )
        if (
            word <= previous_word or not _valid_word(word) or reserved_byte or reserved_half
            or status not in STATUS_NAMES or record_offset != expected_offset
        ):
            _fail("ACBF directory is noncanonical")
        previous_word = word
        selected = wanted is None or word in wanted
        if status != STATUS_COMPLETE:
            if compressed_bytes or raw_bytes:
                _fail("ACBF failed target carries a record")
            if selected:
                statuses[word] = status
                failed.add(word)
            continue
        if (
            raw_bytes != RECORD_BYTES or compressed_bytes == 0
            or record_offset + compressed_bytes > payload_bytes
        ):
            _fail("ACBF record extents are invalid")
        if selected:
            start = payload_offset + record_offset
            coarse, fine = _unpack_record(
                _decompress_record(data[start:start + compressed_bytes]),
            )
            statuses[word] = STATUS_COMPLETE
            masks[word] = coarse
            for side in FINE_GRID_SIDES:
                fine_masks[side][word] = fine[side]
        expected_offset = record_offset + compressed_bytes
        complete += 1
    if complete != complete_count or expected_offset != payload_bytes:
        _fail("ACBF counts or payload length are inconsistent")
    if wanted is not None:
        missing = wanted - set(statuses)
        if missing:
            _fail(
                "ACBF does not cover requested targets: "
                + ", ".join(f"0x{word:04X}" for word in sorted(missing)[:8])
            )
    return SceneryFootprints(
        masks, fine_masks, frozenset(failed), statuses, input_hash,
        hashlib.sha256(data).digest(), target_count, complete,
    )


def read(path: Path, *, required_targets: tuple[int, ...] | None = None) -> SceneryFootprints:
    if path.stat().st_size > MAXIMUM_ARTIFACT_BYTES:
        _fail(f"{path} exceeds the ACBF artifact size cap")
    return parse(path.read_bytes(), required_targets=required_targets)


def serialize(
    blocks: dict[int, tuple[int, dict[int, int]]],
    *,
    failed: dict[int, int] | None = None,
    input_sha256: bytes,
    source_block_count: int = 0,
    placement_count: int = 0,
    model_count: int = 0,
) -> bytes:
    """Build an artifact for tests and fixtures; `blocks` maps word -> (coarse, {side: mask})."""
    failed = dict(failed or {})
    if set(blocks) & set(failed):
        _fail("a target cannot be both complete and failed")
    if any(status not in STATUS_NAMES or status == STATUS_COMPLETE for status in failed.values()):
        _fail("failed targets need a nonzero known status")
    if len(input_sha256) != 32:
        _fail("input identity must be 32 bytes")
    entries = bytearray()
    payload = bytearray()
    for word in sorted(set(blocks) | set(failed)):
        if not _valid_word(word):
            _fail("footprint target is outside the world")
        if word in failed:
            entries += ENTRY.pack(word, failed[word], 0, 0, len(payload), 0, 0)
            continue
        coarse, fine = blocks[word]
        words = [coarse]
        for side in FINE_GRID_SIDES:
            count = side * side // 64
            mask = fine.get(side, 0)
            if mask < 0 or mask >= (1 << (side * side)):
                _fail(f"{side}x{side} mask is out of range")
            words.extend(struct.unpack(f"<{count}Q", mask.to_bytes(count * 8, "little")))
        if coarse < 0 or coarse >= (1 << 64):
            _fail("coarse mask is out of range")
        raw = struct.pack(f"<{RECORD_WORDS}Q", *words)
        compressed = zlib.compress(raw, 9)
        entries += ENTRY.pack(word, STATUS_COMPLETE, 0, 0, len(payload), len(compressed), RECORD_BYTES)
        payload += compressed
    target_count = len(blocks) + len(failed)
    if target_count == 0:
        _fail("an artifact needs at least one target")
    header = HEADER.pack(
        MAGIC, VERSION, HEADER.size, target_count, len(blocks), source_block_count,
        placement_count, model_count, input_sha256, HEADER.size,
        HEADER.size + len(entries), len(payload), hashlib.sha256(payload).digest(),
    )
    return header + bytes(entries) + bytes(payload)


def write(path: Path, blocks, **kwargs) -> Path:
    path.write_bytes(serialize(blocks, **kwargs))
    return path
