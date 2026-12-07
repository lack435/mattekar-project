"""Frozen binary layout for the ADR 0031 P0-B water contracts (contracts_v1).

Envelopes, record structs, enumerations, identities, and the class-disposition
policy. Pure declarations with no intra-package dependencies; every other
contracts_v1 module and the public facade import from here.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum
from pathlib import Path


SCHEMA = "mattekar.water-contracts.v1"
MAJOR = 1
MINOR = 0
SCHEMA_REVISION = 1
ALIGNMENT = 8
HEADER = struct.Struct("<IHHIIQHHIQ32s32s32s32s32sQ")
DIRECTORY = struct.Struct("<HHIQQII32s")
HEADER_BYTES = HEADER.size
DIRECTORY_BYTES = DIRECTORY.size
MAX_FILE_BYTES = 512 * 1024 * 1024
MAX_SECTION_COUNT = 32
MAX_SECTION_RECORDS = 16_777_216
MAX_SEMANTIC_KEY_BYTES = 255
MAX_IDENTITY_HISTORY_ENTRIES = 65536
IDENTITY_HISTORY_GENERATIONS = 16
SECTION_REQUIRED = 1
ZERO_HASH = bytes(32)

MAGICS = {
    "ACWR": int.from_bytes(b"ACWR", "little"),
    "ACWB": int.from_bytes(b"ACWB", "little"),
    "ACWT": int.from_bytes(b"ACWT", "little"),
    "ACWM": int.from_bytes(b"ACWM", "little"),
}

SOURCE_INVENTORY_PATH = Path("tests/water/p0/source_inventory_v1.json")
REFERENCE_PATH = Path(
    "tests/presentation/p0/references/water-beach-fort-reference.json"
)
EXPECTED_SOURCE_IDENTITY = (
    "088fd0ce1849294bb2e119b5d27f682230e1ccf38c69685bb4f40c4cb897a789"
)
EXPECTED_SOURCE_REPORT_IDENTITY = (
    "42f6f610bd6212b23a64c0dafe07c89efdcb813109feae83df1ae10665de240c"
)


class ContractError(ValueError):
    """A v1 water artifact or its contract manifest is invalid."""


class RegistryDisposition(IntEnum):
    UNKNOWN = 0
    ORDINARY_WATER = 1
    SPECIAL_FLUID = 2
    NOT_FLUID = 3


class SpecialFluid(IntEnum):
    NONE = 0
    SEA_SLIME = 1
    LAVA_LIKE = 2
    MAGICAL = 3


class RouteCapability(IntEnum):
    EXISTING_OWNER_ONLY = 0
    DEDICATED_ELIGIBLE = 1


class BodyClass(IntEnum):
    OCEAN_COASTAL = 1
    LAKE = 2
    RIVER_STREAM = 3
    POND_POOL = 4
    WETLAND_SHALLOW = 5
    INTERIOR = 6
    SPECIAL_FLUID = 7
    UNKNOWN = 255


class EvidenceClass(IntEnum):
    PROFILE_AND_BOUNDARY = 1
    GEOMETRY_AND_HEIGHT = 2
    REGISTRY_EXPLICIT = 3
    REVIEWED_OVERRIDE = 4
    INCOMPLETE = 255


class CurrentOwner(IntEnum):
    EXISTING_OWNER_UNSUPPORTED = 0
    TERRAIN_CLASSIC = 1


class OwnerPartition(IntEnum):
    TERRAIN_CLASSIC = 1


class SeamOutcome(IntEnum):
    SEAM_TO_SOURCE = 1
    SEAM_TO_DEDICATED = 2


class CardinalDirection(IntEnum):
    NORTH = 0
    EAST = 1
    SOUTH = 2
    WEST = 3


class CoverageDisposition(IntEnum):
    MANAGED_EXTERIOR = 1
    UNKNOWN = 255


class KeyKind(IntEnum):
    EXTERIOR_TERRAIN = 1
    ENVCELL_SURFACE = 2
    SYNTHETIC_NEGATIVE = 255


# ADR 0031 P4C accept-or-defer policy. A body class is dedicated-route eligible (a modern
# reconstructed surface may replace TerrainClassic) or deferred to its existing owner. Interior,
# special-fluid, and Unknown replacement are explicitly deferred in v1 (ADR 0031 s3); wetland is
# accepted with minimal displacement (s1). This is a class-level policy declaration; per-body
# special-fluid/interior identity is ACWR-registry-driven, and a body is only ever classified as an
# eligible class (reviewed overrides cannot target a deferred class -- see the ACWR validator).
DEDICATED_ELIGIBLE_CLASSES = frozenset((
    BodyClass.OCEAN_COASTAL,
    BodyClass.LAKE,
    BodyClass.RIVER_STREAM,
    BodyClass.POND_POOL,
    BodyClass.WETLAND_SHALLOW,
))
DEFERRED_CLASSES = frozenset((
    BodyClass.INTERIOR,
    BodyClass.SPECIAL_FLUID,
    BodyClass.UNKNOWN,
))
CLASS_DISPOSITION_REASONS = {
    BodyClass.OCEAN_COASTAL: "accept: directional swell + shore attenuation (ADR 0031 s1)",
    BodyClass.LAKE: "accept: fetch-limited waves, near-level base (ADR 0031 s1)",
    BodyClass.RIVER_STREAM: "accept: dedicated route, flow-aligned motion deferred (ADR 0031 s1)",
    BodyClass.POND_POOL: "accept: restrained capillary/normal motion (ADR 0031 s1)",
    BodyClass.WETLAND_SHALLOW: "accept: minimal displacement, bank dressing is ADR 0030 (ADR 0031 s1)",
    BodyClass.INTERIOR: "defer: EnvCell replacement deferred in v1 (ADR 0031 s3)",
    BodyClass.SPECIAL_FLUID: "defer: no blue-water default, keep existing owner (ADR 0031 s3)",
    BodyClass.UNKNOWN: "defer: insufficient evidence, keep existing owner (ADR 0031 s1)",
}


def is_dedicated_eligible(body_class) -> bool:
    """True iff a body of this class may take a dedicated (Restored/Remastered) water route."""
    return BodyClass(body_class) in DEDICATED_ELIGIBLE_CLASSES


def class_disposition(body_class) -> tuple[str, str]:
    """Return ("accept"|"defer", frozen ASCII reason) for a body class (ADR 0031 P4C)."""
    resolved = BodyClass(body_class)
    disposition = "accept" if resolved in DEDICATED_ELIGIBLE_CLASSES else "defer"
    return disposition, CLASS_DISPOSITION_REASONS[resolved]


REGISTRY_ENTRY = struct.Struct("<I32sBBBBI32s32s32s")
REGISTRY_OVERRIDE = struct.Struct("<32s32sBBBB32s32s32s")
BODY_RECORD = struct.Struct("<32s32s16sBBBBIQQQiiii32s32sII")
REGION_RECORD = struct.Struct("<32s32siiIIIIIIQQ32s32s")
TILE_INDEX_RECORD = struct.Struct("<32s32siiIIII32s32s")
ADJACENCY_RECORD = struct.Struct("<32s32sBBHI32s")
COVERAGE_RECORD = struct.Struct("<32sQQQQIIII")
TILE_META_RECORD = struct.Struct("<32s32siiiiiiIIIIIIII32s32s")
VERTEX_RECORD = struct.Struct("<QiiiihhI")
TRIANGLE_RECORD = struct.Struct("<IIIHH")
SEAM_RECORD = struct.Struct("<Qiii32s")
FLOW_RECORD = struct.Struct("<iiII")
MASK_META_RECORD = struct.Struct("<32s32s32sIIIIiiiiIIII32s")
MASK_SAMPLE_RECORD = struct.Struct("<QHHBBBBiIIIIiII")


SECTION_LAYOUTS = {
    "ACWR": {
        1: ("semantic_keys", 0),
        2: ("registry_entries", REGISTRY_ENTRY.size),
        3: ("reviewed_overrides", REGISTRY_OVERRIDE.size),
    },
    "ACWB": {
        1: ("bodies", BODY_RECORD.size),
        2: ("ownership_regions", REGION_RECORD.size),
        3: ("tile_index", TILE_INDEX_RECORD.size),
        4: ("adjacency", ADJACENCY_RECORD.size),
        5: ("coverage", COVERAGE_RECORD.size),
    },
    "ACWT": {
        1: ("tile_metadata", TILE_META_RECORD.size),
        2: ("vertices", VERTEX_RECORD.size),
        3: ("triangles", TRIANGLE_RECORD.size),
        4: ("seam_vertices", SEAM_RECORD.size),
        5: ("flow_vectors", FLOW_RECORD.size),
    },
    "ACWM": {
        1: ("mask_metadata", MASK_META_RECORD.size),
        2: ("samples", MASK_SAMPLE_RECORD.size),
    },
}

RECORD_FIELDS = {
    "registry_entry": (
        "semantic_key_index", "semantic_key_sha256", "key_kind",
        "disposition", "special_fluid", "route_capability", "source_id",
        "authority_sha256", "reason_sha256", "review_sha256",
    ),
    "registry_override": (
        "scope_sha256", "component_sha256", "source_class", "target_class",
        "evidence_class", "enabled", "authority_sha256",
        "reason_sha256", "review_sha256",
    ),
    "body": (
        "body_id", "component_sha256", "component_seed", "body_class",
        "evidence_class", "route_capability", "current_owner", "flags",
        "valid_sample_count", "weighted_area_cm2", "shoreline_length_cm",
        "minimum_source_z_cm", "maximum_source_z_cm", "maximum_error_cm",
        "shore_fade_cm", "source_surface_sha256", "base_contract_sha256",
        "first_region", "region_count",
    ),
    "ownership_region": (
        "region_id", "body_id", "region_x", "region_y",
        "source_landblock", "source_owner_partition", "first_tile", "tile_count",
        "mask_index", "coverage_disposition", "valid_sample_count",
        "weighted_area_cm2", "source_sha256", "mask_sha256",
    ),
    "tile_index": (
        "tile_id", "region_id", "tile_x", "tile_y", "metadata_index",
        "vertex_count", "triangle_count", "first_sample", "source_sha256",
        "mask_sha256",
    ),
    "adjacency": (
        "region_a", "region_b", "seam_outcome", "direction", "reserved16",
        "flags", "seam_sha256",
    ),
    "coverage": (
        "body_id", "valid_sample_count", "missing_sample_count",
        "weighted_area_cm2", "shoreline_length_cm", "managed_region_count",
        "reserved_existing_owner_region_count", "failed_region_count", "reserved",
    ),
    "tile_metadata": (
        "tile_id", "region_id", "minimum_x_cm", "minimum_y_cm",
        "minimum_z_cm", "maximum_x_cm", "maximum_y_cm", "maximum_z_cm",
        "first_vertex", "vertex_count", "first_triangle", "triangle_count",
        "first_seam", "seam_count", "first_flow", "flow_count",
        "vertices_sha256", "triangles_sha256",
    ),
    "vertex": (
        "seam_key", "x_cm", "y_cm", "source_z_cm", "base_z_cm",
        "normal_oct_x", "normal_oct_y", "flags",
    ),
    "triangle": ("vertex_a", "vertex_b", "vertex_c", "material", "flags"),
    "seam_vertex": ("seam_key", "x_cm", "y_cm", "z_cm", "tile_id"),
    "flow_vector": ("x_q16_16_cmps", "y_q16_16_cmps", "confidence_ppm", "flags"),
    "mask_metadata": (
        "region_id", "body_id", "tile_id", "source_landblock",
        "grid_side", "validity_revision", "first_sample", "minimum_x_cm",
        "minimum_y_cm", "maximum_x_cm", "maximum_y_cm", "sample_count",
        "iso_low", "iso_high", "bank_band_cm", "samples_sha256",
    ),
    "mask_sample": (
        "sample_key", "x", "y", "valid", "coverage", "bank",
        "route_boundary", "shore_distance_cm", "body_index", "region_index",
        "tile_index", "coverage_disposition", "base_z_cm", "reserved0",
        "reserved1",
    ),
}

RECORD_LAYOUTS = {
    "registry_entry": REGISTRY_ENTRY,
    "registry_override": REGISTRY_OVERRIDE,
    "body": BODY_RECORD,
    "ownership_region": REGION_RECORD,
    "tile_index": TILE_INDEX_RECORD,
    "adjacency": ADJACENCY_RECORD,
    "coverage": COVERAGE_RECORD,
    "tile_metadata": TILE_META_RECORD,
    "vertex": VERTEX_RECORD,
    "triangle": TRIANGLE_RECORD,
    "seam_vertex": SEAM_RECORD,
    "flow_vector": FLOW_RECORD,
    "mask_metadata": MASK_META_RECORD,
    "mask_sample": MASK_SAMPLE_RECORD,
}


@dataclass(frozen=True)
class Identities:
    source: bytes
    registry: bytes
    classifier: bytes
    mesher: bytes
    recipe: bytes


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
    offset: int
    byte_count: int
    count: int
    record_bytes: int
    digest: bytes
    payload: bytes


@dataclass(frozen=True)
class ParsedArtifact:
    name: str
    flags: int
    identities: Identities
    sections: tuple[ParsedSection, ...]
    data: bytes
