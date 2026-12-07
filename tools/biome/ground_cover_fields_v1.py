"""Rasterize ground-cover regions into ACBG v1 field rasters (ADR 0049 section 3).

Per landblock, a vertex-centred 65x65 grid per channel: sample (i, j) lies at AC-local
(300 i, 300 j) cm, row-major with j outer. Every sample is evaluated at its world position,
so a block's i = 64 column equals its east neighbour's i = 0 column (likewise north/south),
and bilinear sampling (`Fields.sample`) is continuous across landblock edges by construction.

Little-endian layout:

- header `<4sIHHHHI32s32s>`: magic `ACBG`, version 1, grid side 65, spacing 300 cm, channel
  count, reserved 0, block count, inputs SHA-256 (channel table and the canonical region
  documents), payload SHA-256;
- channel table, names sorted bytewise: `<B` name length, ASCII name, `<ddd` minimum,
  maximum, neutral. A u16 code decodes to `minimum + code * (maximum - minimum) / 65536`,
  and every neutral is exactly representable;
- directory, ascending landblock word: `<IIQII32s` word, flags 0, present-channel mask over
  the table, payload offset (from the payload start), payload length, block SHA-256;
- payload: per block, its present channels' grids in table order, `<4225H` each, contiguous.

An absent block or channel is neutral. A channel whose every sample is neutral is not stored.
The block digest covers the word and, per present channel, its table entry and samples, so a
tier chunk that binds the digests of its blocks re-keys only when they change (ADR 0049
section 4).

`build_tier` writes the whole-world raster as the shipped Base tier's single chunk
(`biome_ground_fields_tier_v1`, `acbg_0000_255.acbg`).

CLI: `py -m tools.biome.ground_cover_fields_v1 (--output <file.acbg> | --tier <dir>)
[--regions <dir>]`.
"""
from __future__ import annotations

import argparse
import functools
from dataclasses import dataclass
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import ground_cover_regions_v1 as regions
from tools.biome.ground_cover_regions_v1 import BLOCK_CM, CHANNELS, Channel, WORLD_SIDE


MAGIC = b"ACBG"
VERSION = 1
# Bump when the rasterization or composition rules change the output for the same regions.
RASTER_REVISION = 1
GRID_SIDE = 65
SPACING_CM = BLOCK_CM // (GRID_SIDE - 1)
SAMPLES = GRID_SIDE * GRID_SIDE
HEADER = struct.Struct("<4sIHHHHI32s32s")
CHANNEL_RANGE = struct.Struct("<ddd")
ENTRY = struct.Struct("<IIQII32s")
GRID = struct.Struct(f"<{SAMPLES}H")
MAX_CHANNELS = 64
BLOCK_DOMAIN = b"MattekarGroundFieldBlockV1\0"
INPUTS_DOMAIN = b"MattekarGroundFieldInputsV1\0"


class FieldError(ValueError):
    pass


def _fail(message: str) -> None:
    raise FieldError(message)


def _channel_entry(channel: Channel) -> bytes:
    name = channel.name.encode("ascii")
    return bytes((len(name),)) + name + CHANNEL_RANGE.pack(
        channel.minimum, channel.maximum, channel.neutral)


def inputs_digest(channels, region_list) -> bytes:
    digest = hashlib.sha256(INPUTS_DOMAIN)
    for channel in channels:
        digest.update(_channel_entry(channel))
    for region in regions.order(region_list):
        digest.update(struct.pack("<I", len(region.canonical)) + region.canonical)
    return digest.digest()


def block_digest(word: int, channels, grids: dict[int, bytes]) -> bytes:
    digest = hashlib.sha256(BLOCK_DOMAIN + struct.pack("<I", word))
    for index in sorted(grids):
        digest.update(_channel_entry(channels[index]) + grids[index])
    return digest.digest()


def _blocks_touched(bounds: tuple[float, float, float, float]) -> list[tuple[int, int]]:
    """Landblock coordinates whose closed square meets the closed bounds (a shared edge
    belongs to both blocks)."""
    x0, y0, x1, y1 = bounds
    low_x = max(0, math.ceil(x0 / BLOCK_CM) - 1)
    low_y = max(0, math.ceil(y0 / BLOCK_CM) - 1)
    high_x = min(WORLD_SIDE - 1, math.floor(x1 / BLOCK_CM))
    high_y = min(WORLD_SIDE - 1, math.floor(y1 / BLOCK_CM))
    return [(bx, by) for bx in range(low_x, high_x + 1) for by in range(low_y, high_y + 1)]


@dataclass(frozen=True)
class Raster:
    """Rasterized fields: per landblock word, channel index -> packed u16 grid."""
    channels: tuple[Channel, ...]
    blocks: dict[int, dict[int, bytes]]
    inputs: bytes
    clamped_samples: int


def rasterize(region_list, channels: tuple[Channel, ...] = CHANNELS) -> Raster:
    layers = regions.ordered_layers(region_list)
    index_of = {channel.name: index for index, channel in enumerate(channels)}
    touching: dict[tuple[int, int], list[int]] = {}
    for layer_index, layer in enumerate(layers):
        for block in _blocks_touched(layer.bounds()):
            touching.setdefault(block, []).append(layer_index)
    blocks: dict[int, dict[int, bytes]] = {}
    clamped = 0
    for (bx, by), layer_indices in sorted(touching.items()):
        block_layers = [layers[index] for index in layer_indices]
        touched = sorted({index_of[operation.channel] for layer in block_layers
                          for operation in layer.operations})
        codes = {index: [channels[index].neutral_code] * SAMPLES for index in touched}
        for j in range(GRID_SIDE):
            y = by * BLOCK_CM + j * SPACING_CM
            for i in range(GRID_SIDE):
                x = bx * BLOCK_CM + i * SPACING_CM
                for name, value in regions.compose(block_layers, x, y).items():
                    channel = channels[index_of[name]]
                    limited = min(channel.maximum - channel.step, max(channel.minimum, value))
                    clamped += limited != value
                    codes[index_of[name]][j * GRID_SIDE + i] = channel.encode(limited)
        grids = {index: GRID.pack(*samples) for index, samples in codes.items()
                 if any(code != channels[index].neutral_code for code in samples)}
        if grids:
            blocks[(bx << 8) | by] = grids
    return Raster(channels, blocks, inputs_digest(channels, region_list), clamped)


def to_bytes(raster: Raster) -> bytes:
    channels = raster.channels
    if len(channels) > MAX_CHANNELS:
        _fail("ACBG holds at most 64 channels")
    table = b"".join(_channel_entry(channel) for channel in channels)
    directory = bytearray()
    payload = bytearray()
    for word in sorted(raster.blocks):
        grids = raster.blocks[word]
        mask = sum(1 << index for index in grids)
        body = b"".join(grids[index] for index in sorted(grids))
        directory += ENTRY.pack(word, 0, mask, len(payload), len(body),
                                block_digest(word, channels, grids))
        payload += body
    header = HEADER.pack(MAGIC, VERSION, GRID_SIDE, SPACING_CM, len(channels), 0,
                         len(raster.blocks), raster.inputs, hashlib.sha256(payload).digest())
    return header + table + bytes(directory) + bytes(payload)


class Fields:
    """A validated ACBG artifact. `sample` interpolates bilinearly at AC-absolute cm."""

    def __init__(self, data: bytes):
        self.data = bytes(data)
        if len(data) < HEADER.size:
            _fail("ACBG is truncated")
        (magic, version, grid, spacing, channel_count, reserved, block_count,
         self.inputs, payload_digest) = HEADER.unpack_from(data, 0)
        if (magic, version, grid, spacing, reserved) != (MAGIC, VERSION, GRID_SIDE, SPACING_CM, 0):
            _fail("ACBG header is not version 1 with a 65-sample 300 cm grid")
        if channel_count > MAX_CHANNELS:
            _fail("ACBG declares more than 64 channels")
        offset = HEADER.size
        channels = []
        for _ in range(channel_count):
            if offset >= len(data):
                _fail("ACBG channel table is truncated")
            length = data[offset]
            name_bytes = data[offset + 1:offset + 1 + length]
            offset += 1 + length
            if len(name_bytes) != length or not length or not name_bytes.isascii():
                _fail("ACBG channel name is invalid")
            if offset + CHANNEL_RANGE.size > len(data):
                _fail("ACBG channel table is truncated")
            minimum, maximum, neutral = CHANNEL_RANGE.unpack_from(data, offset)
            offset += CHANNEL_RANGE.size
            channel = Channel(name_bytes.decode("ascii"), neutral, minimum, maximum, "")
            if not (math.isfinite(minimum) and math.isfinite(maximum) and minimum < maximum
                    and channel.decode(channel.neutral_code) == neutral):
                _fail(f"ACBG channel {channel.name} has an invalid range")
            channels.append(channel)
        names = [channel.name.encode("ascii") for channel in channels]
        if names != sorted(set(names)) or len(set(names)) != len(names):
            _fail("ACBG channel names must be unique and sorted")
        self.channels = tuple(channels)
        self.channel_index = {channel.name: index for index, channel in enumerate(channels)}
        payload_start = offset + block_count * ENTRY.size
        if payload_start > len(data):
            _fail("ACBG directory is truncated")
        payload = data[payload_start:]
        if hashlib.sha256(payload).digest() != payload_digest:
            _fail("ACBG payload digest mismatch")
        self.blocks: dict[int, dict[int, tuple[int, ...]]] = {}
        self.block_digests: dict[int, bytes] = {}
        expected_offset = 0
        previous_word = -1
        for _ in range(block_count):
            word, flags, mask, block_offset, length, digest = ENTRY.unpack_from(data, offset)
            offset += ENTRY.size
            present = [index for index in range(channel_count) if mask >> index & 1]
            if (word <= previous_word or (word >> 8) >= WORLD_SIDE or (word & 0xFF) >= WORLD_SIDE
                    or flags or not present or mask >> channel_count
                    or block_offset != expected_offset or length != len(present) * GRID.size):
                _fail(f"ACBG directory entry 0x{word:04X} is invalid")
            body = payload[block_offset:block_offset + length]
            grids = {index: body[slot * GRID.size:(slot + 1) * GRID.size]
                     for slot, index in enumerate(present)}
            if block_digest(word, self.channels, grids) != digest:
                _fail(f"ACBG block 0x{word:04X} digest mismatch")
            self.blocks[word] = {index: GRID.unpack(grid) for index, grid in grids.items()}
            for index, samples in self.blocks[word].items():
                if all(code == self.channels[index].neutral_code for code in samples):
                    _fail(f"ACBG block 0x{word:04X} stores an all-neutral channel")
            self.block_digests[word] = digest
            previous_word, expected_offset = word, block_offset + length
        if expected_offset != len(payload):
            _fail("ACBG payload has trailing bytes")

    @classmethod
    def read(cls, path: Path) -> "Fields":
        return cls(Path(path).read_bytes())

    def stores_any(self, word: int, names) -> bool:
        """Whether this block stores any of `names` (elsewhere they are all neutral)."""
        grids = self.blocks.get(word)
        return bool(grids) and any(self.channel_index.get(name) in grids for name in names)

    def tag(self, names) -> int:
        """A nonzero 32-bit tag of everything stored for `names` (their table entries and
        every block's samples), or 0 when none is stored anywhere. A tier bake binds the tag of
        the bake channels it reads, so staging refuses a tier baked against other regions."""
        indices = sorted(self.channel_index[name] for name in names if name in self.channel_index)
        digest = hashlib.sha256(b"MattekarGroundFieldTagV1\0")
        stored = False
        for word in sorted(self.blocks):
            for index in indices:
                samples = self.blocks[word].get(index)
                if samples is not None:
                    stored = True
                    digest.update(struct.pack("<I", word) + _channel_entry(self.channels[index])
                                  + GRID.pack(*samples))
        return (int.from_bytes(digest.digest()[:4], "big") or 1) if stored else 0

    def sample(self, name: str, x_cm: float, y_cm: float) -> float:
        """The channel's value at an AC-absolute position; neutral where nothing is stored
        (including a channel this artifact does not carry)."""
        index = self.channel_index.get(name)
        if index is None:
            return regions.CHANNELS[regions.CHANNEL_INDEX[name]].neutral
        channel = self.channels[index]
        bx = min(WORLD_SIDE - 1, max(0, int(x_cm // BLOCK_CM)))
        by = min(WORLD_SIDE - 1, max(0, int(y_cm // BLOCK_CM)))
        grid = self.blocks.get((bx << 8) | by, {}).get(index)
        if grid is None:
            return channel.neutral
        u = min(GRID_SIDE - 1.0, max(0.0, (x_cm - bx * BLOCK_CM) / SPACING_CM))
        v = min(GRID_SIDE - 1.0, max(0.0, (y_cm - by * BLOCK_CM) / SPACING_CM))
        i, j = min(GRID_SIDE - 2, int(u)), min(GRID_SIDE - 2, int(v))
        fu, fv = u - i, v - j
        corners = [channel.decode(grid[(j + dj) * GRID_SIDE + i + di])
                   for dj in (0, 1) for di in (0, 1)]
        if corners[0] == corners[1] == corners[2] == corners[3]:
            return corners[0]
        lower = corners[0] + (corners[1] - corners[0]) * fu
        upper = corners[2] + (corners[3] - corners[2]) * fu
        return lower + (upper - lower) * fv


def load(region_directory: Path | None = None) -> Fields:
    """The fields the checked-out regions rasterize to, as the bake producers read them.

    Rasterizing the world takes seconds and every tier's `source_versions()` asks for it, so
    the artifact bytes are memoized by the region files' content: an edited region rasterizes
    afresh."""
    return Fields(_rasterized(regions.region_files(region_directory or regions.REGION_DIRECTORY)))


@functools.lru_cache(maxsize=2)
def _rasterized(files: tuple[tuple[str, bytes], ...]) -> bytes:
    return to_bytes(rasterize(regions.regions_from_files(files)))


def build(output: Path, region_directory: Path = regions.REGION_DIRECTORY) -> dict[str, object]:
    started = time.perf_counter()
    region_list = regions.load_regions(region_directory)
    raster = rasterize(region_list)
    data = to_bytes(raster)
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + ".tmp")
    temporary.write_bytes(data)
    temporary.replace(output)
    report = {
        "schema": "mattekar.biome-ground-fields-report.v1",
        "regions": [region.id for region in region_list],
        "blocks": [f"0x{word:04X}" for word in sorted(raster.blocks)],
        "clamped_samples": raster.clamped_samples,
        "bytes": len(data),
        "inputs_sha256": raster.inputs.hex(),
        "seconds": round(time.perf_counter() - started, 3),
    }
    return report


def build_tier(tier_directory: Path, region_directory: Path | None = None) -> dict[str, object]:
    """Bake the shipped Base tier: the whole-world raster as its one chunk
    (`acbg_0000_255.acbg`), then the version marker, written last. Foreign files in the
    directory are refused; stale chunk files and interrupted-write temporaries are removed."""
    from tools.rendition import biome_ground_fields_tier_v1 as tier

    started = time.perf_counter()
    region_list = regions.load_regions(region_directory or regions.REGION_DIRECTORY)
    raster = rasterize(region_list)
    data = to_bytes(raster)
    side = tier.WORLD_CHUNK_SIDE
    (origin,) = tier.world_chunk_origins(side)
    chunk_name = tier.chunk_file_name(origin, side)
    tier_directory = Path(tier_directory)
    tier_directory.mkdir(parents=True, exist_ok=True)
    tier.sweep_temporaries(tier_directory)
    (tier_directory / tier.VERSION_MARKER_NAME).unlink(missing_ok=True)
    for name in tier.list_tier_files(tier_directory):
        if name != chunk_name:
            (tier_directory / name).unlink()
    temporary = tier_directory / f".{chunk_name}.{uuid.uuid4().hex}.tmp"
    try:
        temporary.write_bytes(data)
        os.replace(temporary, tier_directory / chunk_name)
    finally:
        temporary.unlink(missing_ok=True)
    fields = Fields(data)
    tier.write_version_marker(tier_directory, tier.VersionMarker(
        VERSION, RASTER_REVISION, side, fields.tag(channel.name for channel in CHANNELS)))
    return {
        "schema": "mattekar.biome-ground-fields-tier-report.v1",
        "regions": [region.id for region in region_list],
        "blocks": len(raster.blocks),
        "clamped_samples": raster.clamped_samples,
        "bytes": len(data),
        "seconds": round(time.perf_counter() - started, 3),
        "tier_directory": str(tier_directory),
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--output", type=Path)
    target.add_argument("--tier", type=Path, metavar="DIR",
                        help="bake the shipped Base tier into DIR (the BiomeGroundFields directory)")
    parser.add_argument("--regions", type=Path, default=regions.REGION_DIRECTORY)
    args = parser.parse_args()
    from tools.rendition.biome_ground_fields_tier_v1 import BiomeGroundFieldsTierError
    try:
        if args.tier is not None:
            report = build_tier(args.tier, args.regions)
        else:
            report = build(args.output, args.regions)
    except (regions.RegionError, FieldError, BiomeGroundFieldsTierError) as error:
        print(f"ground-cover fields: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
