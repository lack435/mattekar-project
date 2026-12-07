"""Frozen binary layout for the ADR 0030 P0-B biome contracts (contracts_v1).

Envelopes, record structs, enumerations, identities, placement flags, and the
frozen source/water identity constants. Pure declarations with no intra-package
dependencies; every other contracts_v1 module and the public facade import here.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum, IntFlag
from pathlib import Path


SCHEMA = "mattekar.biome-contracts.v1"
MAJOR = 1
MINOR = 0
SCHEMA_REVISION = 1
ALIGNMENT = 8
SECTION_REQUIRED = 1
MAX_FILE_BYTES = 512 * 1024 * 1024
MAX_SECTION_COUNT = 32
MAX_SECTION_RECORDS = 16_777_216
MAX_KEY_BYTES = 255
MAX_CLEARANCE_POLYGON_POINTS = 64
ZERO_HASH = bytes(32)
WORLD_BOUNDARY_LANDBLOCK = 0xFFFFFFFF
FIXTURE_PROFILE_REVISION = 1

WATER_MANIFEST_PATH = Path("tests/water/p0/contracts_v1/contract_manifest_v1.json")
WATER_ACWM_PATH = Path("tests/water/p0/contracts_v1/water_masks.acwm")
# Frozen opaque values, never recomputed from DATs. They were the identities of the retired
# P0-A source inventory; SOURCE_IDENTITY now seeds placement keys, exclusion digests and the
# ACBC candidate seed (mirrored in AcBiomeCompactCoverageArtifact.cpp), the other three are
# ACBS header provenance and fixture seeds. Changing any of them re-keys baked output.
SOURCE_IDENTITY = "20e1b14b749dec23c147bf95815353f9638c20778d30da08dd32edb1d908db20"
SOURCE_REPORT_IDENTITY = (
    "f6520878161236909d060850a9c8674b4807355d81621b51c6f28aa5280d654c"
)
RETAIL_SCENERY_IDENTITY = (
    "63ea8a8936449824d356be4d207caf2091cd09d507335f9c32aa267c3f615796"
)
STATIC_PLACEMENT_IDENTITY = (
    "21d1baa256eadc6c8d043df4144ea60cea4fc6600afc2c1c05d9630355b68967"
)
ACWM_IDENTITY = "c1da4fc1d8fc5ee6e745fa83c98cf5426feecdb5daa5edc72350bf6af28a4565"
ACWM_PRODUCTION_IDENTITY = (
    "3aa2bd87aee9adc0edad08fdb525c832ce80de65eb3fe9c60f738cfd6f6f2659"
)
ACWM_RECIPE_IDENTITY = (
    "d357c4d54d923c65593975ad0431bacd58fa135036849a1c59db5798a314c077"
)

MAGICS = {
    "ACBR": int.from_bytes(b"ACBR", "little"),
    "ACBX": int.from_bytes(b"ACBX", "little"),
    "ACBD": int.from_bytes(b"ACBD", "little"),
}

# magic, version, header/file/directory shape, nine identities, reserved
COMMON_HEADER = struct.Struct("<IHHIIQHHIQ" + "32s" * 9 + "Q")
DIRECTORY = struct.Struct("<HHIQQII32s")
COMMON_HEADER_BYTES = COMMON_HEADER.size
DIRECTORY_BYTES = DIRECTORY.size

# ACBO's deliberately separate fixed header from ADR 0030 section 4.
ACBO_HEADER = struct.Struct("<IHHIQIIIQQ32s32sI32s32sIQ")
ACBO_MAGIC = int.from_bytes(b"ACBO", "little")
ACBO_RECORD = struct.Struct("<I32s32siiiiiiiiiII32sII")

CLEARANCE_ENTRY = struct.Struct("<I32sIIiiIIIII32s")
CLEARANCE_PRIMITIVE = struct.Struct("<IIiiiiiiII32s")
PRIMITIVE_POINT = struct.Struct("<IIii")

EXCLUSION_BLOCK = struct.Struct("<II32sIIII32s")
EXCLUSION_ZONE = struct.Struct("<I32sII32sIIII")
EXCLUSION_MASK = struct.Struct("<III32sII32s")
EXCLUSION_CELL = struct.Struct("<IHHIIII")
EXCLUSION_NEIGHBOR = struct.Struct("<III32s")

DRESSING_BLOCK = struct.Struct("<II32sIIII32s")
PLACEMENT_RECORD = struct.Struct(
    "<32s32sIIIIHHQIIiiiIhhhHIIIII32s32sII"
)
COVERAGE_RECORD = struct.Struct("<IIIIIIII")

SECTION_LAYOUTS: dict[str, dict[int, tuple[str, int]]] = {
    "ACBR": {
        1: ("semantic_keys", 0),
        2: ("clearance_entries", CLEARANCE_ENTRY.size),
        3: ("clearance_primitives", CLEARANCE_PRIMITIVE.size),
        4: ("convex_points", PRIMITIVE_POINT.size),
    },
    "ACBX": {
        1: ("blocks", EXCLUSION_BLOCK.size),
        2: ("zones", EXCLUSION_ZONE.size),
        3: ("masks", EXCLUSION_MASK.size),
        4: ("cells", EXCLUSION_CELL.size),
        5: ("neighbors", EXCLUSION_NEIGHBOR.size),
        6: ("semantic_keys", 0),
    },
    "ACBD": {
        1: ("blocks", DRESSING_BLOCK.size),
        2: ("placements", PLACEMENT_RECORD.size),
        3: ("semantic_keys", 0),
        4: ("coverage", COVERAGE_RECORD.size),
    },
}

RECORD_FIELDS = {
    "ACBO_RECORD": (
        "key_index", "key_digest", "bound_id", "center_x_cm", "center_y_cm",
        "center_z_cm", "endpoint_a_x_cm", "endpoint_a_y_cm", "endpoint_b_x_cm",
        "endpoint_b_y_cm", "minimum_z_cm", "maximum_z_cm", "radius_cm", "shape",
        "source_mesh_sha256", "producer_revision", "review_revision",
    ),
    "CLEARANCE_ENTRY": (
        "key_index", "key_digest", "disposition", "class_flags", "minimum_z_cm",
        "maximum_z_cm", "clearance_cm", "primitive_start", "primitive_count",
        "source_revision", "review_revision", "entry_digest",
    ),
    "CLEARANCE_PRIMITIVE": (
        "entry_index", "shape", "a_x_cm", "a_y_cm", "b_x_cm", "b_y_cm",
        "minimum_z_cm", "maximum_z_cm", "radius_cm", "point_count", "digest",
    ),
    "PRIMITIVE_POINT": ("primitive_index", "ordinal", "x_cm", "y_cm"),
    "EXCLUSION_BLOCK": (
        "landblock", "status", "block_id", "zone_start", "zone_count", "mask_start",
        "mask_count", "block_digest",
    ),
      "EXCLUSION_ZONE": (
          "landblock", "zone_id", "profile_key_index", "profile_revision",
          "cell_digest", "cell_start", "cell_count", "status", "flags",
    ),
    "EXCLUSION_MASK": (
        "landblock", "mask_class", "disposition", "source_digest", "cell_start",
        "cell_count", "mask_digest",
    ),
    "EXCLUSION_CELL": (
        "landblock", "x", "y", "zone_index", "exclusion_bits", "water_coverage",
        "flags",
    ),
    "EXCLUSION_NEIGHBOR": (
        "center_landblock", "neighbor_landblock", "status", "source_digest",
    ),
    "DRESSING_BLOCK": (
        "landblock", "status", "block_id", "placement_start", "placement_count",
        "coverage_index", "flags", "block_digest",
    ),
    "PLACEMENT_RECORD": (
        "source_digest", "zone_id", "landblock", "layer", "candidate_cell_x",
        "candidate_cell_y", "stratum", "reserved0", "local_salt", "profile_key_index",
        "species_key_index", "local_x_cm", "local_y_cm", "local_z_cm", "scale_q16_16",
        "yaw_turn_i16", "pitch_turn_i16", "roll_turn_i16", "reserved1",
        "profile_revision", "recipe_id", "recipe_revision", "source_producer_revision",
        "schema_revision", "placement_key", "quality_rank", "response_class", "flags",
    ),
    "COVERAGE_RECORD": (
        "landblock", "candidate_count", "exclusion_rejected_count", "accepted_micro_count",
        "accepted_meso_count", "deliberately_sparse_count", "failed_count", "reserved",
    ),
}

RECORD_LAYOUTS = {
    "ACBO_RECORD": ACBO_RECORD,
    "CLEARANCE_ENTRY": CLEARANCE_ENTRY,
    "CLEARANCE_PRIMITIVE": CLEARANCE_PRIMITIVE,
    "PRIMITIVE_POINT": PRIMITIVE_POINT,
    "EXCLUSION_BLOCK": EXCLUSION_BLOCK,
    "EXCLUSION_ZONE": EXCLUSION_ZONE,
    "EXCLUSION_MASK": EXCLUSION_MASK,
    "EXCLUSION_CELL": EXCLUSION_CELL,
    "EXCLUSION_NEIGHBOR": EXCLUSION_NEIGHBOR,
    "DRESSING_BLOCK": DRESSING_BLOCK,
    "PLACEMENT_RECORD": PLACEMENT_RECORD,
    "COVERAGE_RECORD": COVERAGE_RECORD,
}


class ContractError(ValueError):
    """A biome contract artifact or manifest is invalid."""


class Disposition(IntEnum):
    UNKNOWN = 0
    EXACT = 1


class ClearanceClass(IntFlag):
    DOOR = 1 << 0
    GATE = 1 << 1
    PORTAL_ARRIVAL = 1 << 2
    LIFESTONE = 1 << 3
    TRANSITION = 1 << 4
    USE_SELECT = 1 << 5
    LANDMARK = 1 << 6
    BRIDGE_BUILDING = 1 << 7


class PrimitiveShape(IntEnum):
    CIRCLE = 1
    CAPSULE = 2
    CONVEX_POLYGON = 3


class BoundShape(IntEnum):
    CIRCLE = 1
    CAPSULE = 2


class BlockStatus(IntEnum):
    COMPLETE = 1
    DELIBERATELY_SPARSE = 2
    EXCLUSION_INCOMPLETE = 3
    FAILED_EMPTY = 4


class MaskClass(IntEnum):
    ROAD = 1
    STATIC = 2
    WATER = 3
    BANK = 4
    SEMANTIC = 5
    WORLD_BOUNDARY = 6


class NeighborStatus(IntEnum):
    PRESENT = 1
    WORLD_BOUNDARY = 2
    MISSING = 3


class Layer(IntEnum):
    ORIGINAL = 0
    MICRO = 1
    MESO = 2


class ResponseClass(IntEnum):
    RIGID = 0
    MICRO_AGGREGATE = 1
    MESO_PLACEMENT = 2


PLACEMENT_FLAG_REQUIRED = 1 << 0
PLACEMENT_FLAG_FINE_STATIC_CLEARANCE = 1 << 1
PLACEMENT_FLAG_REMASTERED_ONLY = 1 << 2
PLACEMENT_FLAG_FINE_TOWN_CLEARANCE = 1 << 3
KNOWN_PLACEMENT_FLAGS = (
    PLACEMENT_FLAG_REQUIRED
    | PLACEMENT_FLAG_FINE_STATIC_CLEARANCE
    | PLACEMENT_FLAG_REMASTERED_ONLY
    | PLACEMENT_FLAG_FINE_TOWN_CLEARANCE
)


@dataclass(frozen=True)
class Identities:
    source: bytes
    input: bytes
    registry: bytes
    bounds: bytes
    water: bytes
    exclusion: bytes
    classifier: bytes
    recipe: bytes
    producer: bytes


@dataclass(frozen=True)
class Section:
    kind: int
    payload: bytes
    count: int
    record_bytes: int
    flags: int = SECTION_REQUIRED


@dataclass(frozen=True)
class ParsedSection:
    kind: int
    flags: int
    count: int
    offset: int
    byte_count: int
    record_bytes: int
    digest: bytes
    payload: bytes


@dataclass(frozen=True)
class ParsedArtifact:
    name: str
    identities: Identities
    sections: tuple[ParsedSection, ...]
