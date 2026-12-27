#!/usr/bin/env python3
"""ADR 0030 source-bound biome classification and placement producer."""

from __future__ import annotations

import argparse
import copy
from dataclasses import dataclass, replace
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import time
from typing import Any, Iterable, NoReturn
import zlib


ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import contracts_v1 as contracts
from tools.biome import scenery_footprints_v1 as scenery_footprints
from tools.biome import snow_corner_v1 as snow_corner
from tools.biome import volcanic_corner_v1 as volcanic_corner
from tools.biome import volcanic_wall_v1 as volcanic_wall
from tools.biome import holtburg_grass_study as holtburg


SCHEMA = "mattekar.biome-production-report.v1"
ARTIFACT_PATHS = {
    "ACBR": "semantic_clearance_registry.acbr",
    "ACBO": "dynamic_bounds.acbo",
    "ACBX": "biome_exclusions.acbx",
    "ACBD": "biome_dressing.acbd",
}
DATA_DIR = Path(__file__).resolve().parent / "data"
PROFILE_PATH = DATA_DIR / "profiles_v1.json"
CLEARANCE_PATH = DATA_DIR / "semantic_clearance_v1.json"
PROVIDER_CLEARANCE_PATH = DATA_DIR / "semantic_clearance_provider_v1.json"
SPECIES_BINDINGS_PATH = DATA_DIR / "species_bindings_v1.json"
SOURCE_BOUND_SPECIES_SETUPS = frozenset({
    0x020003E0, 0x020003E3, 0x02001292,
})
EXPECTED_SOURCE = bytes.fromhex(contracts.SOURCE_IDENTITY)
EXPECTED_SOURCE_REPORT = bytes.fromhex(contracts.SOURCE_REPORT_IDENTITY)
EXPECTED_RETAIL_SCENERY = bytes.fromhex(contracts.RETAIL_SCENERY_IDENTITY)
EXPECTED_STATIC_PLACEMENTS = bytes.fromhex(contracts.STATIC_PLACEMENT_IDENTITY)
EXPECTED_SOURCE_STREAM = bytes.fromhex(
    "70511893f90aff838c837e26a5450e1764e612f714acbf24d0d347bb8d3c1799"
)
EXPECTED_EXTRACTOR = bytes.fromhex(
    "3a9bbc508d699e7d79d7e4c780f39546906ee582412e547858d691e20a728945"
)
# The Local provider's bake targets: the Restored proof centres and the blocks that carry
# props. The temperate corner's 3x3 and the desert basin keep their Restored rows.
TEMPERATE_CORNER_LANDBLOCKS = tuple((x << 8) | y for x in range(0xAD, 0xB0) for y in range(0xAC, 0xAF))
DESERT_BASIN_LANDBLOCKS = tuple((x << 8) | y for x in range(0x20, 0x23) for y in range(0x1C, 0x1F))
PROOF_CENTERS = tuple(sorted({0x0F5A, 0x211D, 0x21C0, 0x26F0, 0xA9B3, holtburg.WORD, 0xC6A9,
                              *TEMPERATE_CORNER_LANDBLOCKS, *DESERT_BASIN_LANDBLOCKS,
                              *volcanic_corner.LANDBLOCKS, *volcanic_wall.LANDBLOCKS}))
MAX_SOURCE_BYTES = 64 * 1024 * 1024
MAX_PREVIOUS_REPORT_BYTES = 4 * 1024 * 1024
MAX_SCENERY_REPORT_BYTES = scenery_footprints.MAXIMUM_ARTIFACT_BYTES
MAGIC = int.from_bytes(b"ACBS", "little")
HEADER = struct.Struct("<IHHIQIIII" + "32s" * 7 + "IIIII")
BLOCK_PREFIX = struct.Struct("<II")
VERTEX = struct.Struct("<HiH")
BLOCK_SUFFIX = struct.Struct("<QQQQ32sQ")
BOUND = struct.Struct("<IIiiiiiiiiiII32sI")
BLOCK_RECORD_BYTES = 728
BOUND_RECORD_BYTES = 88
# ACBS block flag mirrored in datpipe/BiomeProductionSource.cs.
BLOCK_SOURCE_MISSING = 1 << 1
GRID_SIDE = 8
CELL_CENTIMETERS = 2400
PROFILE_REVISION = 1
RECIPE_REVISION = 10
LEGACY_RECIPE_REVISION = 5
FINE_FOREST_RECIPE_REVISION = 8
PRODUCER_REVISION = 1
SCHEMA_REVISION = 2
ADR0031_UNKNOWN_FLUID_OR_RESERVED_TERRAIN = frozenset(range(16, 32))
ROAD_DILATION_CELLS = 1
BUILDING_DILATION_CELLS = 1
STATIC_DILATION_CELLS = 0
SHORELINE_DILATION_CELLS = 1
MAX_WATER_BODY_COUNT = 256
SCENERY_REPORT_SCHEMA = scenery_footprints.SCHEMA
SCENERY_PRODUCER_REVISION = scenery_footprints.PRODUCER_REVISION
SCENERY_FINE_GRID_SIDES = (32, 64, 128)
REMASTERED_FINE_MICRO_GRID_SIDE = 32
REMASTERED_FINE_MIN_SCALE = 0.75
REMASTERED_FINE_MAX_SCALE = 1.10
REMASTERED_FINE_FOREST_BASE_MIN_SCALE = 1.08
REMASTERED_FINE_FOREST_BASE_MAX_SCALE = 1.10
REMASTERED_FINE_FERN_THRESHOLD = 72
REMASTERED_FINE_FOREST_VARIANT_THRESHOLD = 128
REMASTERED_FINE_FOREST_VARIANT_BY_BASE_SPECIES = {
    "species/fern-clump": "species/fern-clump-b",
    "species/grass-blade": "species/grass-blade-b",
}
TEMPERATE_COVERAGE_GRID_SIDE = 128
# Compact coverage evaluates terrain blends per candidate, not per 24m parent.
TEMPERATE_COVERAGE_RECIPE_REVISION = 24
TEMPERATE_COVERAGE_DENSITY_THRESHOLD = 0.36
TEMPERATE_COVERAGE_ROAD_THRESHOLD = 0.35
TEMPERATE_COVERAGE_WATER_THRESHOLD = 0.25
TEMPERATE_COVERAGE_BANK_WIDTH_CM = 600
TEMPERATE_COVERAGE_MAXIMUM_SLOPE_Q16 = 59009
TEMPERATE_COVERAGE_JITTER_MAX_CM = 58
TEMPERATE_COVERAGE_MIN_SCALE = 0.82
TEMPERATE_COVERAGE_MAX_SCALE = 1.16
TEMPERATE_COVERAGE_NOISE_ITERATIONS = 4
TEMPERATE_COVERAGE_NOISE_BRIGHTNESS = 0.08
TEMPERATE_COVERAGE_NOISE_CONTRAST = 1.35
TEMPERATE_COVERAGE_WATER_TERRAIN_TYPE = 0x10
TEMPERATE_COVERAGE_OBSIDIAN_TERRAIN_TYPE = 0x06
MAX_TERRAIN_CONTROL_BYTES = 64 * 1024 * 1024
TERRAIN_CONTROL_ENTRY = struct.Struct("<HBB4sIQ")
# Decoded control planes one TerrainControl keeps (16 MiB at resolution 128). A block's bake
# reads its own block and its neighbours; a tier worker sees a chunk's blocks in turn.
DECODED_PLANE_CACHE_LIMIT = 512
REMASTERED_FINE_DESERT_ADMISSION_THRESHOLD = 96
REMASTERED_FINE_DESERT_TUFT_THRESHOLD = 32
REMASTERED_FINE_DESERT_MICRO_VARIANTS = (
    (32, "species/desert-shrub"),
    (80, "species/sandstone-shard"),
    (128, "species/desert-story-scatter"),
)
REMASTERED_FINE_JITTER_MAX_CM = 225
REMASTERED_FINE_FOREST_JITTER_MAX_CM = 75
REMASTERED_FINE_CLEARANCE_RADIUS_CM = 300
DESERT_SLOPE_POLICIES = {
    "species/desert-pebble": ("surface", 20, 23853),
    "species/desert-shrub": ("upright", 36, 47615),
    "species/desert-story-scatter": ("surface", 16, 18792),
    "species/dry-tuft": ("upright", 42, 59009),
    "species/sandstone-shard": ("surface", 32, 40951),
}
DESERT_SURFACE_SUPPORT_POLICIES = {
    # Authored footprint radius before placement scale, maximum unsupported gap.
    "species/desert-pebble": (220, 12),
    "species/desert-story-scatter": (160, 12),
    "species/sandstone-shard": (160, 12),
}
SURFACE_SUPPORT_RING_Q16 = (
    (65536, 0), (60547, 25080), (46341, 46341), (25080, 60547),
    (0, 65536), (-25080, 60547), (-46341, 46341), (-60547, 25080),
    (-65536, 0), (-60547, -25080), (-46341, -46341), (-25080, -60547),
    (0, -65536), (25080, -60547), (46341, -46341), (60547, -25080),
)
PLACEMENT_FLAG_REQUIRED = contracts.PLACEMENT_FLAG_REQUIRED
PLACEMENT_FLAG_FINE_STATIC_CLEARANCE = contracts.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE
PLACEMENT_FLAG_REMASTERED_ONLY = contracts.PLACEMENT_FLAG_REMASTERED_ONLY



class ProductionError(RuntimeError):
    """The biome source, dependency, configuration, or output is invalid."""


@dataclass(frozen=True)
class SourceBlock:
    word: int
    flags: int
    terrain: tuple[int, ...]
    heights_cm: tuple[int, ...]
    road_mask: int
    raw_water_mask: int
    static_mask: int
    building_mask: int
    digest: bytes


@dataclass(frozen=True)
class BoundRow:
    model_id: int
    geometry: tuple[int, ...]
    source_hash: bytes


@dataclass(frozen=True)
class SourceDocument:
    data_sha256: bytes
    extractor_sha256: bytes
    mesh_catalog_sha256: bytes
    projection_revision: int
    blocks: dict[int, SourceBlock]
    bounds: tuple[BoundRow, ...]


# ACBF masks plus the requested targets that failed closed (see scenery_footprints_v1).
SceneryFootprints = scenery_footprints.SceneryFootprints


@dataclass(frozen=True)
class TerrainControlEntry:
    kind: int
    uniform: bytes
    compressed_length: int
    payload_offset: int


class TerrainControl:
    """Strict ACTC v3 input with lazy bounded landblock-plane decoding (DECODED_PLANE_CACHE_LIMIT
    blocks, then the decoded planes start over)."""

    def __init__(
        self,
        data: bytes,
        resolution: int,
        entries: dict[int, TerrainControlEntry],
        identity: bytes,
    ) -> None:
        self.data = data
        self.resolution = resolution
        self.entries = entries
        self.identity = identity
        self._decoded: dict[int, tuple[bytes, bytes]] = {}
        # (word, x, y) -> the four control bytes at that texel. The planes never change
        # after decoding, and the bank/road neighbourhood scans re-sample each texel
        # dozens of times, so the lookup replaces the wrap-and-index arithmetic.
        self._samples: dict[tuple[int, int, int], tuple[int, int, int, int]] = {}
        # (word, bank) -> the block's water-bank bit rows, or None when a neighbour block is
        # absent and the per-point scan must keep its own failure behaviour. Both caches
        # are bounded: a compact-coverage worker reuses one control across a region.
        self._water_bank_planes: dict[tuple[int, int], tuple[int, ...] | None] = {}
        # word -> the block's near-road bit rows (production_temperate_v1._road_near_rows).
        self._road_near_rows: dict[int, tuple[int, ...] | None] = {}

    def __getstate__(self) -> dict[str, Any]:
        # The caches are derived and bounded; a worker process refills what it samples.
        return dict(self.__dict__, _decoded={}, _samples={}, _water_bank_planes={},
                    _road_near_rows={})

    def decode(self, word: int) -> tuple[bytes, bytes]:
        cached = self._decoded.get(word)
        if cached is not None:
            return cached
        # A tier bake's worker keeps one control for the whole world, so the decoded planes
        # (32 KiB a block at resolution 128) are bounded like the other caches: a block's bake
        # reads only it and its neighbours, and a re-decode yields the same bytes.
        if len(self._decoded) >= DECODED_PLANE_CACHE_LIMIT:
            self._decoded.clear()
        entry = self.entries.get(word)
        if entry is None:
            _fail(f"ACTC omits required landblock 0x{word:04X}")
        pixels = self.resolution * self.resolution
        if entry.kind == 0:
            index_plane = entry.uniform[:2] * pixels
            weight_plane = entry.uniform[2:] * pixels
        else:
            payload = self.data[
                entry.payload_offset:entry.payload_offset + entry.compressed_length
            ]
            try:
                raw = zlib.decompress(payload)
            except zlib.error as error:
                raise ProductionError(
                    f"ACTC landblock 0x{word:04X} cannot be inflated"
                ) from error
            if len(raw) != pixels * 4:
                _fail(f"ACTC landblock 0x{word:04X} has an invalid plane size")
            plane_bytes = pixels * 2
            index_plane = raw[:plane_bytes]
            weight_plane = raw[plane_bytes:]
        self._decoded[word] = (index_plane, weight_plane)
        return index_plane, weight_plane


@dataclass
class CellState:
    x: int
    y: int
    profile: str
    exclusion_bits: int
    water_coverage: int
    dry_shoreline: bool = False
    flags: int = 0
    zone_index: int = -1
    zone_id: bytes = contracts.ZERO_HASH


class WaterCells(dict[tuple[int, int, int], tuple[int, bool]]):
    """Projected ACWM cells plus landblocks containing invalid source samples."""

    def __init__(self) -> None:
        super().__init__()
        self.invalid_words: set[int] = set()


def _fail(message: str) -> NoReturn:
    raise ProductionError(message)


def _read_limited(path: Path, maximum: int) -> bytes:
    data = path.read_bytes()
    if len(data) > maximum:
        _fail(f"{path} exceeds the {maximum}-byte input cap")
    return data


def _canonical(value: object) -> bytes:
    return json.dumps(
        value, ensure_ascii=True, sort_keys=True, separators=(",", ":"),
    ).encode("ascii")


def _pretty(value: object) -> bytes:
    return (
        json.dumps(value, ensure_ascii=True, sort_keys=True, indent=2) + "\n"
    ).encode("ascii")


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def _load_object(path: Path, maximum: int = 1024 * 1024) -> dict[str, Any]:
    from tools.rendition import strict_json

    try:
        value = strict_json.loads(_read_limited(path, maximum))
    except strict_json.StrictJsonError as exc:
        raise ProductionError(str(exc)) from exc
    if not isinstance(value, dict):
        _fail(f"{path} must contain one JSON object")
    return value


def _load_signed_object(path: Path, maximum: int = 1024 * 1024) -> dict[str, Any]:
    from tools.rendition import strict_json

    try:
        value = strict_json.loads_signed(_read_limited(path, maximum))
    except strict_json.StrictJsonError as exc:
        raise ProductionError(str(exc)) from exc
    if not isinstance(value, dict):
        _fail(f"{path} must contain one JSON object")
    return value


def _terrain_type(encoded: int) -> int:
    return (encoded & 0x7C) >> 2


def _cell_vertices(x: int, y: int) -> tuple[int, int, int, int]:
    return (
        x * 9 + y, (x + 1) * 9 + y,
        x * 9 + y + 1, (x + 1) * 9 + y + 1,
    )
