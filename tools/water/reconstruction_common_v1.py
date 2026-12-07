"""Shared models, constants, and utilities for water reconstruction."""

from __future__ import annotations

import hashlib
import json
import math
import os
import struct
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from tools.water import contracts_v1


ROOT = Path(__file__).resolve().parents[2]


SOURCE_INVENTORY_PATH = Path("tests/water/p0/source_inventory_v1.json")
CONTRACT_PATH = Path("tests/water/p0/contracts_v1")
OVERRIDES_PATH = Path("tests/water/p1/classifier_overrides_v2.json")
SCHEMA = "mattekar.water-reconstruction-report.v1"
SOURCE_SCHEMA = "mattekar.water-reconstruction-source.v1"
# ADR 0031 P5A: whole-world classifier successor. Reviewed overrides became optional per-body
# ambiguity resolutions (the three-proof-role lock is gone -- design 2 / f10), so the schema and
# authority phrase are bumped to their whole-world successors.
OVERRIDE_SCHEMA = "mattekar.water-classifier-overrides.v2"
OVERRIDE_AUTHORITY_PHRASE = "P5A reviewed whole-world classifier override selection"

ACWS_HEADER = struct.Struct("<IHHIQIIII32s32s32s32sI")
ACWS_MAGIC = 0x53574341
ACWS_HEADER_BYTES = 168
ACWS_VERTEX = struct.Struct("<HiH")
ACWS_BLOCK_PREFIX = struct.Struct("<II")
CONTROL_SIDE = 128
VERTEX_SIDE = 9
CELL_SIDE = 8
CELL_CENTIMETERS = 2400
TEXEL_CENTIMETERS = CELL_CENTIMETERS // (CONTROL_SIDE // CELL_SIDE)
BAND_CENTIMETERS = 2400
BLOCK_RECORD_BYTES = 17040
MAX_SOURCE_BYTES = 512 * 1024 * 1024
MAX_OVERRIDE_BYTES = 256 * 1024
WATER_TYPE = 0x10
EXPECTED_EXTRACTOR_SHA256 = bytes.fromhex(
    "850ab034c89034011c5fa66ea92bd303a6a07ade5945e0de989f99255f353226"
)
EXPECTED_SOURCE_STREAM_SHA256 = bytes.fromhex(
    "11ceea3159e69b85551470068c8997c12464ed004032b7899184a7b36683ce2c"
)

CLASS_NAMES = {
    "OceanCoastal": contracts_v1.BodyClass.OCEAN_COASTAL,
    "Lake": contracts_v1.BodyClass.LAKE,
    "RiverStream": contracts_v1.BodyClass.RIVER_STREAM,
    "PondPool": contracts_v1.BodyClass.POND_POOL,
    "WetlandShallow": contracts_v1.BodyClass.WETLAND_SHALLOW,
}


class ReconstructionError(ValueError):
    pass


@dataclass(frozen=True)
class SourceVertex:
    terrain: int
    height_cm: int

    @property
    def is_water(self) -> bool:
        return ((self.terrain & 0x7F) >> 2) == WATER_TYPE


@dataclass(frozen=True)
class SourceBlock:
    word: int
    vertices: tuple[SourceVertex, ...]
    coverage: bytes
    source_sha256: bytes

    @property
    def block_x(self) -> int:
        return self.word >> 8

    @property
    def block_y(self) -> int:
        return self.word & 0xFF

    def vertex(self, x: int, y: int) -> SourceVertex:
        return self.vertices[VERTEX_SIDE * x + y]


@dataclass(frozen=True)
class SourceDocument:
    blocks: tuple[SourceBlock, ...]
    landblock_record_hash: bytes
    region_record_hash: bytes
    payload_hash: bytes
    extractor_hash: bytes
    file_sha256: bytes


@dataclass(frozen=True)
class Component:
    ordinal: int
    samples: tuple[tuple[int, int], ...]
    seed: tuple[int, int]
    digest: bytes
    minimum_x: int
    maximum_x: int
    minimum_y: int
    maximum_y: int
    minimum_z_cm: int
    maximum_z_cm: int
    maximum_adjacent_delta_cm: int


@dataclass(frozen=True)
class Classification:
    component: Component
    body_class: contracts_v1.BodyClass
    evidence: contracts_v1.EvidenceClass
    # ADR 0031 P5A: "auto" (geometric classifier) or "override" (reviewed ambiguity resolution).
    # Reviewed overrides carry nonzero authority/reason/review hashes and are the only rows emitted
    # into the ACWR reviewed-override section; auto classifications carry ZERO_HASH authority/review.
    evidence_source: str
    reason: str
    review: str
    authority_sha256: bytes
    reason_sha256: bytes
    review_sha256: bytes


def _fail(message: str) -> None:
    raise ReconstructionError(message)


def _sha(value: bytes) -> bytes:
    return hashlib.sha256(value).digest()


def _write_atomic(path: Path, value: bytes) -> None:
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(value)
    os.replace(temporary, path)


def _canonical(value: Any) -> bytes:
    return json.dumps(
        value, sort_keys=True, separators=(",", ":"), ensure_ascii=True,
    ).encode("ascii")


def _pretty(value: Any) -> bytes:
    return (json.dumps(
        value, sort_keys=True, indent=2, ensure_ascii=True,
    ) + "\n").encode("ascii")


def _round_half_away(value: float) -> int:
    return math.floor(value + 0.5) if value >= 0 else math.ceil(value - 0.5)


def _read_limited(path: Path, maximum: int) -> bytes:
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise ReconstructionError(f"cannot read {path}: {exc}") from exc
    if len(data) > maximum:
        _fail(f"{path} exceeds {maximum} bytes")
    return data
