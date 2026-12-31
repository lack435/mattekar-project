"""Build the compact world-wide family dressing artifact (ACBK v1; ADR 0030
section 14).

ACBK is the sibling of ACBC for the sparse producer's family kits. Where ACBC stores one
admission bit per lattice candidate and reconstructs the rest from a seed, ACBK stores a
fully resolved record per admitted placement: kit, species, exact landblock-local position,
height delta, yaw and scale. The runtime decodes; it derives only pitch/roll from the baked
per-cell surface frames (surface-following species) and the placement identity from the
artifact identity plus the record's index. Nothing about a kit's rules is compiled into the
client, so a kit whose candidates are not lattice-shaped (cluster or dart-thrown corner
kits) can be added later without a format change.

Family selection is per texel through ``family_v1`` (dominant family owns the kit; density
interpolates toward zero across a family boundary). Parent-cell keepouts, road thinning,
the water-bank band and scenery clearance follow the compact producer. Every block carries
``ENTRY_FLAG_COMPLETE`` or, when its scenery footprint target failed closed,
``ENTRY_FLAG_INCOMPLETE`` with no records.

The Local sparse producer is untouched by this module and its identities do not move.
"""

from __future__ import annotations

import argparse
import collections
import concurrent.futures
import contextlib
from dataclasses import dataclass
import hashlib
import json
import lzma
import math
from pathlib import Path
import struct
import sys
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import compact_coverage_v1 as compact
from tools.biome import contracts_v1 as contracts
from tools.biome import family_dressing_compositions_v1 as compositions
from tools.biome import desert_corner_v1 as desert_corner
from tools.biome import snow_corner_v1 as snow_corner
from tools.biome import temperate_outcrop_v1 as temperate_outcrop
from tools.biome import volcanic_corner_v1 as volcanic_corner
from tools.biome import volcanic_wall_clusters
from tools.biome import volcanic_wall_v1 as volcanic_wall
from tools.biome import family_v1 as family
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import production_v1 as production
from tools.biome import town_index_v1 as town_index

from tools.biome.family_dressing_format_v1 import (
    MAGIC,
    VERSION,
    FORMAT_REVISION,
    WORLD_SIDE,
    REGION_SIDE,
    LATTICE_SIDE,
    BLOCK_CM,
    SURFACE_FRAME_BYTES,
    HEADER,
    ENTRY,
    RECORD,
    ENTRY_FLAG_COMPLETE,
    ENTRY_FLAG_INCOMPLETE,
    ENTRY_FLAGS,
    SCALE_UNIT,
    MAX_RECORDS_PER_BLOCK,
    MAX_TABLE_BYTES,
    MAX_BASE_Z,
    ALIGN_UPRIGHT,
    ALIGN_SURFACE,
    MAX_RAW_FILE_BYTES,
    MAX_COMPRESSED_FILE_BYTES,
    XZ_PROBE_LIMIT_BYTES,
    FamilyDressingError,
    _fail,
    _sha,
    Species,
    _printable,
    _ascii_field,
    flags_valid,
    parse_table,
    Placement,
    Block,
    parse,
)

CANDIDATE_DOMAIN = "MattekarBiomeFamilyCandidateV1"
# ADR 0049: the bake channels this producer reads from the ground-cover fields. Each is
# neutral where no region touches it, which reproduces the recipe exactly.
FIELD_CHANNELS = (
    "kit/temperate-meadow-accent.clover_share", "kit/temperate-meadow-accent.density",
    "kit/temperate-meadow-accent.dry_grass_share", "kit/temperate-meadow-accent.scrub_share",
    "kit/temperate-lawn.density", "kit/temperate-lawn.clutter_share",
    "kit/temperate-meadow.density", "kit/temperate-meadow.olive_share",
    compact.SETTLEMENT_CHANNEL,
    # P4: the stream kits' density and the region-only composition kits.
    "kit/tundra-shelves.density", "kit/tundra-herbs.density", "kit/tundra-grass.density",
    "kit/tundra-stones.density", "kit/volcanic-wall.density", "kit/volcanic-relief.density",
    compositions.FOREST_ACCENT_CHANNEL, *compositions.TUNDRA_COMPOSITION_CHANNELS,
    compositions.OUTCROP_FIELD_CHANNEL,
)
from tools.biome.family_dressing_kits_v1 import *  # noqa: F401,F403
from tools.biome.family_dressing_kits_v1 import (  # noqa: F401
    _AGGREGATE, _FINE_FLAGS, _MAX_RESERVE_REACH_CM, _MAX_STREAM_RADIUS_CM, _MICRO,
    _RESERVE_BUCKET_CM,
)


from tools.biome.family_dressing_placement_v1 import (
    _position_is_safe,
    _admitted,
    _scale_code,
    _meadow_field,
    _footprints_clear,
    _paved_coverage,
    _meadow_ground,
    _meadow_radius_cm,
    _meadow_root_z,
    _Reserved,
    _block_may_hold,
    _block_may_hold_types,
    _volcanic_wall_terrain_types,
)

from tools.biome import desert_ground_v1 as desert_ground
from tools.biome.family_dressing_desert_v1 import (
    desert_rows as _desert_rows_impl,
    desert_stream_rows as _desert_stream_rows_impl,
)

from tools.biome.family_dressing_tundra_v1 import (
    tundra_stream_rows as _tundra_stream_rows_impl,
    tundra_open_ground as _tundra_open_ground_impl,
    tundra_place as _tundra_place_impl,
)

from tools.biome.family_dressing_volcanic_v1 import volcanic_rows as _volcanic_rows_impl

def _seed(seed: bytes, field: str) -> int:
    start, stop = SEED_LAYOUT[field]
    return int.from_bytes(seed[start:stop], "little")


def recipe_document() -> dict[str, object]:
    """Everything that decides which records a bake emits, so recipe_hash() moves when any of
    it does: kits, species rows, seed domains and byte layout, species-selection thresholds
    and variant tables, slope and support policies, and the format revision."""
    return {
        "format_revision": FORMAT_REVISION,
        "lattice_side": LATTICE_SIDE,
        "clearance_radius_cm": CLEARANCE_RADIUS_CM,
        "candidate_domain": CANDIDATE_DOMAIN,
        "temperate_base_domain": TEMPERATE_BASE_DOMAIN,
        "temperate_accent_domain": TEMPERATE_ACCENT_DOMAIN,
        "seed_layout": SEED_LAYOUT,
        "forest_variant_threshold": FOREST_VARIANT_THRESHOLD,
        "forest_variants": dict(sorted(FOREST_VARIANTS.items())),
        "desert_tuft_threshold": DESERT_TUFT_THRESHOLD,
        "desert_variants": [list(row) for row in DESERT_VARIANTS],
        "desert_ground": desert_ground.recipe(),
        "temperate_slope_max_q16": TEMPERATE_SLOPE_MAX_Q16,
        # The ACBF footprint rule the scenery mask was projected with (statics: contact, #4469).
        "scenery_footprints": production.SCENERY_PRODUCER_REVISION,
        # The shared settlement keepout (compact.ParentAdmission) decides which ground is open.
        "settlement_clearance": {
            "inner_cm": compact.SETTLEMENT_CLEAR_INNER_CM, "outer_cm": compact.SETTLEMENT_CLEAR_OUTER_CM,
            "wobble_cm": compact.SETTLEMENT_CLEAR_WOBBLE_CM,
            "noise_scale": compact.SETTLEMENT_CLEAR_NOISE_SCALE,
            "noise_offset_cm": list(compact.SETTLEMENT_CLEAR_NOISE_OFFSET_CM),
        },
        # Town care (compact.ParentAdmission.care) grows the lawn and leaves uncut patches.
        "town_care": {
            "inner_cm": compact.TOWN_CARE_INNER_CM, "outer_cm": compact.TOWN_CARE_OUTER_CM,
            "road_town_cm": [compact.TOWN_ROAD_TOWN_INNER_CM, compact.TOWN_ROAD_TOWN_OUTER_CM],
            "road_care_cm": [compact.TOWN_ROAD_CARE_INNER_CM, compact.TOWN_ROAD_CARE_OUTER_CM],
            "road_threshold": production.TEMPERATE_COVERAGE_ROAD_THRESHOLD,
            "uncut_noise_scale": compact.TOWN_UNCUT_NOISE_SCALE,
            "uncut_noise_offset_cm": list(compact.TOWN_UNCUT_NOISE_OFFSET_CM),
            "uncut": [compact.TOWN_UNCUT_LOW, compact.TOWN_UNCUT_HIGH, compact.TOWN_UNCUT_SHARE,
                      compact.TOWN_UNCUT_KEPT],
            "lawn_density": TOWN_LAWN_DENSITY,
            # Issue #2620: the world town index's destinations keep ground too; the index
            # itself is bound by the tier marker's towns tag, not by this recipe.
            "destination_care_cm": [compact.TOWN_DESTINATION_CARE_INNER_CM,
                                    compact.TOWN_DESTINATION_CARE_OUTER_CM],
            "destination_elevated_cm": compact.TOWN_DESTINATION_ELEVATED_CM,
            "destination_kinds": list(town_index.DESTINATION_KINDS),
            "cuts_long_grass": True,
            "uncut_long_grass_only": True,
        },
        "meadow": {
            "tufts": [MEADOW_TUFTS_MIN, MEADOW_TUFTS_MAX], "tuft_capacity": MEADOW_TUFTS_CAPACITY,
            "field_scale": MEADOW_FIELD_SCALE,
            "field_offset_cm": list(MEADOW_FIELD_OFFSET_CM),
            "flower_field_offset_cm": list(MEADOW_FLOWER_FIELD_OFFSET_CM),
            "flower_threshold": MEADOW_FLOWER_THRESHOLD, "hill_slope_q16": MEADOW_HILL_SLOPE_Q16,
            "flat_olive_share": MEADOW_FLAT_OLIVE_SHARE, "tuft_radius_cm": MEADOW_TUFT_RADIUS_CM,
            "radii_cm": dict(sorted(MEADOW_RADII_CM.items())), "accent_jitter_cm": MEADOW_ACCENT_JITTER_CM,
            "base_radii_cm": dict(sorted(MEADOW_BASE_RADII_CM.items())),
            "root_sink": "max-plane-gap-over-base-disc-ring-and-vertices",
            "accent_clover_share": MEADOW_ACCENT_CLOVER_SHARE,
            "accent_region_shares": [MEADOW_ACCENT_DRY_GRASS_SHARE, MEADOW_ACCENT_SCRUB_SHARE],
            "accent_scales": {key: list(value) for key, value in sorted(MEADOW_ACCENT_SCALES.items())},
            "tuft_domain": MEADOW_TUFT_DOMAIN, "accent_domain": MEADOW_ACCENT_DOMAIN,
            "coverage_noise": "production-temperate-coverage-noise",
        },
        "lawn": {"side": LAWN_SIDE, "jitter_cm": LAWN_JITTER_CM, "domain": LAWN_DOMAIN,
                 "clutter_share": LAWN_CLUTTER_SHARE,
                 "paved_coverage": LAWN_PAVED_COVERAGE, "paved_weed_share": LAWN_PAVED_WEED_SHARE,
                 "clutter_species": [[key, share, list(scales)] for key, share, scales in LAWN_CLUTTER_SPECIES]},
        # The taxonomy decides which kit owns a texel, so a family change re-tags the tier.
        "family_classifier_sha256": family.classifier_hash().hex(),
        "desert_slope_policies": {
            key: list(value) for key, value in sorted(production.DESERT_SLOPE_POLICIES.items())
        },
        "desert_support_policies": {
            key: list(value)
            for key, value in sorted(production.DESERT_SURFACE_SUPPORT_POLICIES.items())
        },
        "kits": [kit.__dict__ for kit in KITS],
        "species": [row.__dict__ for row in SPECIES],
        "desert_streams": [
            {
                "kit": kit.key, "domain": domain, "patch_salt": salt, "patch_threshold": cutoff,
                "stream": stream,
            }
            for kit, stream, domain, salt, cutoff in DESERT_STREAMS
        ],
        # The corner module's candidate rules, verbatim: lattices, ordinals, jitter, RNG
        # salts and species rolls all decide which records a stream emits.
        "desert_stream_rules": {
            name: {key: (list(map(list, value)) if key == "species_ladder" else value)
                   for key, value in sorted(rules.items())}
            for name, rules in sorted(desert_corner.STREAM_RULES.items())
        },
        "reserve_bucket_cm": _RESERVE_BUCKET_CM,
        "desert_stream_species": list(DESERT_STREAM_SPECIES),
        "desert_stream_radii_cm": list(DESERT_STREAM_RADII_CM),
        "desert_stream_sheltered": sorted(desert_corner.SHELTERED_INDICES),
        "desert_stream_wind_grass": [
            desert_corner.WIND_GRASS_INDEX, desert_corner.WIND_GRASS_PATCH_SALT,
            desert_corner.WIND_GRASS_PATCH_THRESHOLD,
        ],
        "desert_stream_near_scenery_cells": desert_corner.NEAR_SCENERY_CELLS,
        "desert_colonies": {
            "salt": desert_corner.COLONY_SALT,
            "octaves": [list(octave) for octave in desert_corner.COLONY_OCTAVES],
            "ramp_salt": desert_corner.COLONY_RAMP_SALT, "ramp": desert_corner.COLONY_RAMP,
            "cutoffs": dict(sorted(desert_corner.COLONY_CUTOFFS.items())),
            "fine_cutoff": desert_corner.COLONY_FINE_CUTOFF,
            "floor_salt": desert_corner.COLONY_FLOOR_SALT,
            "floors": dict(sorted(desert_corner.COLONY_FLOORS.items())),
            "fine_floor": desert_corner.COLONY_FINE_FLOOR,
            "core_indices": sorted(desert_corner.COLONY_CORE_INDICES),
            "core_cutoff": desert_corner.COLONY_CORE_CUTOFF,
        },
        "desert_patch_lattices": [list(lattice) for lattice in desert_corner.PATCH_LATTICES],
        "desert_stream_max_slope_degrees": DESERT_STREAM_MAX_SLOPE_DEGREES,
        "desert_stream_max_support_gap_cm": DESERT_STREAM_MAX_SUPPORT_GAP_CM,
        "scenery_mask_side": SCENERY_MASK_SIDE,
        "tundra_streams": [
            {"kit": kit.key, "stream": stream, "domain": domain}
            for kit, _function, stream, domain in TUNDRA_STREAMS
        ],
        # The snow corner's candidate rules verbatim, plus the open-ground admission constants
        # the world rows share with the corner. The cluster geometry and surface_variant
        # curves are literal in the corner module and ride on its REVISION (the kit revision).
        "tundra_stream_rules": {
            name: {key: (list(map(list, value)) if key == "species_ladder" else
                         list(value) if isinstance(value, tuple) else value)
                   for key, value in sorted(rules.items())}
            for name, rules in sorted(snow_corner.STREAM_RULES.items())
        },
        "tundra_species": list(TUNDRA_SPECIES),
        "tundra_radii_cm": list(TUNDRA_RADII_CM),
        "tundra_admission_radii_cm": list(TUNDRA_ADMISSION_RADII_CM),
        "tundra_slope_degrees": list(TUNDRA_SLOPE_DEGREES),
        "tundra_upright": sorted(snow_corner.UPRIGHT_INDICES),
        "tundra_rock_terrain_types": sorted(TUNDRA_ROCK_TERRAIN_TYPES),
        "tundra_max_spacing_radius_cm": TUNDRA_MAX_SPACING_RADIUS_CM,
        "tundra_open_ground": {
            "support_tolerance_cm": {
                str(index): value
                for index, value in sorted(snow_corner.OPEN_GROUND_SUPPORT_TOLERANCE_CM.items())
            },
            "support_tolerance_default_cm": snow_corner.OPEN_GROUND_SUPPORT_TOLERANCE_DEFAULT_CM,
            "burial_cm": {
                str(index): value for index, value in sorted(snow_corner.OPEN_GROUND_BURIAL_CM.items())
            },
            "shelf_contour_wobble_turns": snow_corner.SHELF_CONTOUR_WOBBLE_TURNS,
        },
        "volcanic_wall": {
            "kit": KIT_VOLCANIC_WALL.key, "domain": VOLCANIC_WALL_DOMAIN,
            "terrain_types": sorted(VOLCANIC_WALL_TERRAIN_TYPES),
            "species": [SPECIES_INDEX[key] for key in VOLCANIC_WALL_SPECIES],
            "caldera_rules": {
                key: (list(value) if isinstance(value, tuple) else value)
                for key, value in sorted(volcanic_wall.CALDERA_RULES.items())
            },
            "import_scale": list(volcanic_wall.IMPORT_SCALE),
            "projection_cm": [volcanic_wall.MIN_PROJECTION_CM, volcanic_wall.TARGET_PROJECTION_CM,
                              volcanic_wall.MAX_PROJECTION_CM],
        },
        "volcanic_relief": {
            "kit": KIT_VOLCANIC_RELIEF.key, "domain": VOLCANIC_RELIEF_DOMAIN,
            "terrain_types": sorted(VOLCANIC_RELIEF_TERRAIN_TYPES),
            "species": list(VOLCANIC_RELIEF_SPECIES),
            "formation_rules": dict(sorted(volcanic_corner.FORMATION_RULES.items())),
            "max_slope_degrees": volcanic_corner.MAX_SLOPE_DEGREES,
            "scale_trials": list(volcanic_corner.SCALE_TRIALS),
            "max_plane_gap_cm": volcanic_corner.MAX_PLANE_GAP_CM,
        },
        "compositions": compositions.recipe_section(),
        "temperate_hillside_outcrop": temperate_outcrop.recipe_section(),
    }


def forest_accent_recipe() -> dict[str, object]:
    """The parts of recipe_document() that compositions.forest_accent_rows reads, and the shared
    settlement and town rules: what compact coverage takes from this recipe. A new input of the
    forest accents belongs here too, or the coverage bake reuses stale chunks."""
    document = recipe_document()
    return {
        **{key: document[key] for key in (
            "seed_layout", "scenery_footprints", "settlement_clearance", "town_care",
            "family_classifier_sha256")},
        "kit": KIT_TEMPERATE_FOREST_ACCENT.__dict__,
        **{key: document["compositions"][key] for key in ("field_roll_domain", "forest_accent")},
    }


def recipe_hash() -> bytes:
    return contracts._config_hash("MattekarBiomeFamilyDressingRecipeV1", recipe_document())


def table_bytes() -> bytes:
    out = bytearray(struct.pack("<H", len(KITS)))
    for kit in KITS:
        out += _ascii_field(kit.key) + _ascii_field(kit.family)
        out += struct.pack("<I", kit.recipe_revision)
    out += struct.pack("<H", len(SPECIES))
    for row in SPECIES:
        out += _ascii_field(row.key)
        out += struct.pack("<BBBBI", row.layer, row.response, row.alignment, 0, row.flags)
    if len(out) > MAX_TABLE_BYTES:
        _fail("ACBK kit and species table exceeds the resident table limit")
    return bytes(out)


def region_words(origin_word: int, side: int = REGION_SIDE) -> tuple[int, ...]:
    try:
        return compact.region_words(origin_word, side)
    except compact.CompactCoverageError as error:
        raise FamilyDressingError(str(error)) from error


# ---------------------------------------------------------------------------------------
# Per-block bake
# ---------------------------------------------------------------------------------------

_WORKER_CONTROL: production.TerrainControl | None = None


_WORKER_FIELDS: ground_fields.Fields | None = None


def _worker_init(control_path: str, fields_bytes: bytes = b"") -> None:
    global _WORKER_CONTROL, _WORKER_FIELDS
    _WORKER_CONTROL = production.read_terrain_control(Path(control_path))
    _WORKER_FIELDS = ground_fields.Fields(fields_bytes) if fields_bytes else None


def _candidate_position(
    block: production.SourceBlock, parent_admitted: compact.ParentAdmission, fine_mask: int,
    fine_x: int, fine_y: int, seed: bytes, jitter_max_cm: int,
) -> tuple[int, int] | None:
    """Clearance-aware deterministic offset from the lattice cell centre, as the Local fine
    recipe does (seed bytes 11..14, the same fallback sequence); None when no candidate
    offset is safe, which rejects the candidate instead of failing the bake."""
    fine_cell = BLOCK_CM // LATTICE_SIDE
    center_x = fine_x * fine_cell + fine_cell // 2
    center_y = fine_y * fine_cell + fine_cell // 2
    span = jitter_max_cm * 2 + 1
    jitter_x = _seed(seed, "jitter_x") * span // 65536 - jitter_max_cm
    jitter_y = _seed(seed, "jitter_y") * span // 65536 - jitter_max_cm
    for offset_x, offset_y in (
        (jitter_x, jitter_y), (-jitter_y, jitter_x), (jitter_y, -jitter_x),
        (-jitter_x, -jitter_y), (jitter_x // 2, jitter_y // 2), (0, 0),
    ):
        x_cm, y_cm = center_x + offset_x, center_y + offset_y
        if _position_is_safe(block, parent_admitted, fine_mask, x_cm, y_cm):
            return x_cm, y_cm
    return None


def _yaw(seed: bytes) -> int:
    return contracts._turn_i16(_seed(seed, "yaw") / 65536.0 - 0.5)


def _scale_from(seed: bytes, kit: Kit) -> float:
    return kit.min_scale + _seed(seed, "scale") / 255.0 * (kit.max_scale - kit.min_scale)


def _meadow_position_is_safe(
    parent_admitted: compact.ParentAdmission, scenery_mask: int, x_cm: int, y_cm: int, radius: int,
) -> bool:
    """Inside the block, clear of the settlement keepout and not cut by the town care at the
    centre, and no occupied 150 cm scenery footprint cell under the disc. The disc may reach past
    the block edge (a tuft overhangs its neighbour as any small plant does), so the edge leaves
    no bare seam."""
    if not (0 <= x_cm < BLOCK_CM and 0 <= y_cm < BLOCK_CM):
        return False
    if not parent_admitted.admits(x_cm, y_cm, long_grass=True):
        return False
    return _footprints_clear(scenery_mask, x_cm, y_cm, radius)


_MEADOW_KITS = frozenset((KIT_INDEX[KIT_TEMPERATE_MEADOW.key], KIT_INDEX[KIT_TEMPERATE_MEADOW_ACCENT.key],
                          KIT_INDEX[KIT_TEMPERATE_LAWN.key], KIT_INDEX[KIT_TEMPERATE_LAWN_CLUTTER.key]))
LAWN_CHANNEL = "kit/temperate-lawn.density"
LAWN_CLUTTER_CHANNEL = "kit/temperate-lawn.clutter_share"


def _reserve_radius_cm(row: tuple) -> int:
    """What a fine-kit row withholds from the streams: a meadow plant its own small footprint
    (thousands per block; a 3 m disc each would leave a mixed block no stream ground), every
    other fine row the fine kit's clearance envelope."""
    if row[0] in _MEADOW_KITS:
        return -(-_meadow_radius_cm(SPECIES[row[1]].key) * row[6] // SCALE_UNIT)
    return CLEARANCE_RADIUS_CM


def _offset_in_cell(seed: bytes, span_cm: int) -> tuple[int, int]:
    span = span_cm * 2 + 1
    return (_seed(seed, "jitter_x") * span // 65536 - span_cm,
            _seed(seed, "jitter_y") * span // 65536 - span_cm)


def _temperate_rows(
    block, neighbours, parent_admitted, scenery_mask, control, fine_x, fine_y, seed, sample, fields=None,
) -> list[tuple]:
    """The meadow kits over one 6 m lattice cell: a noise-sized cluster of tufts spread over
    the whole cell, then at most one accent near its centre. `fields` (ADR 0049) scales the
    tuft count and the accent share within the cell's fixed slots and moves the species shares."""
    rows = []
    fine_cell = BLOCK_CM // LATTICE_SIDE
    center_x = fine_x * fine_cell + fine_cell // 2
    center_y = fine_y * fine_cell + fine_cell // 2
    origin_x, origin_y = (block.word >> 8) * BLOCK_CM, (block.word & 0xFF) * BLOCK_CM

    def steer(channel: str, x_cm: int, y_cm: int, neutral: float) -> float:
        return neutral if fields is None else fields.sample(channel, origin_x + x_cm, origin_y + y_cm)

    field = _meadow_field(block.word, center_x, center_y, MEADOW_FIELD_OFFSET_CM)
    # At density <= 1 this is (MIN + (MAX - MIN) * field) * density, rounded, as before the
    # fields; only a raised density reaches the slots past MAX.
    tufts = round(min(MEADOW_TUFTS_CAPACITY, (MEADOW_TUFTS_MIN + (MEADOW_TUFTS_MAX - MEADOW_TUFTS_MIN) * field)
                      * steer("kit/temperate-meadow.density", center_x, center_y, 1.0)))
    tuft_kit = KIT_INDEX[KIT_TEMPERATE_MEADOW.key]
    for index in range(tufts):
        tuft_seed = contracts._domain_hash(MEADOW_TUFT_DOMAIN, seed, struct.pack("<I", index))
        if not _admitted(_seed(tuft_seed, "admission"), KIT_TEMPERATE_MEADOW, sample):
            continue
        offset_x, offset_y = _offset_in_cell(tuft_seed, fine_cell // 2)
        x_cm, y_cm = center_x + offset_x, center_y + offset_y
        scale = _scale_from(tuft_seed, KIT_TEMPERATE_MEADOW)
        if not _meadow_position_is_safe(
            parent_admitted, scenery_mask, x_cm, y_cm, round(MEADOW_TUFT_RADIUS_CM * scale),
        ):
            continue
        admitted, hillside = _meadow_ground(block, control, x_cm, y_cm)
        if not admitted:
            continue
        olive = not hillside and _seed(tuft_seed, "variant") < steer(
            "kit/temperate-meadow.olive_share", x_cm, y_cm, MEADOW_FLAT_OLIVE_SHARE)
        species = MEADOW_TUFT_SPECIES[0 if olive else 1]
        rows.append((tuft_kit, SPECIES_INDEX[species], x_cm, y_cm,
                     _meadow_root_z(neighbours, block, species, x_cm, y_cm, scale), _yaw(tuft_seed),
                     _scale_code(scale)))
    accent_seed = contracts._domain_hash(MEADOW_ACCENT_DOMAIN, seed)
    if not _admitted(_seed(accent_seed, "admission"), KIT_TEMPERATE_MEADOW_ACCENT, sample,
                     steer("kit/temperate-meadow-accent.density", center_x, center_y, 1.0)):
        return rows
    offset_x, offset_y = _offset_in_cell(accent_seed, MEADOW_ACCENT_JITTER_CM)
    x_cm, y_cm = center_x + offset_x, center_y + offset_y
    region_roll = _seed(accent_seed, "region_accent")
    dry_grass_share = steer("kit/temperate-meadow-accent.dry_grass_share", x_cm, y_cm,
                            MEADOW_ACCENT_DRY_GRASS_SHARE)
    scrub_share = steer("kit/temperate-meadow-accent.scrub_share", x_cm, y_cm, MEADOW_ACCENT_SCRUB_SHARE)
    if region_roll < dry_grass_share:
        species = "species/holtburg-dry-grass"
    elif region_roll < dry_grass_share + scrub_share:
        species = "species/holtburg-hillside-scrub"
    elif _seed(accent_seed, "variant") >= steer(
        "kit/temperate-meadow-accent.clover_share", x_cm, y_cm, MEADOW_ACCENT_CLOVER_SHARE,
    ):
        species = "species/holtburg-hill-fern"
    elif _meadow_field(block.word, x_cm, y_cm, MEADOW_FLOWER_FIELD_OFFSET_CM) >= MEADOW_FLOWER_THRESHOLD:
        species = "species/holtburg-white-flowers"
    else:
        species = "species/holtburg-creeping-weed"
    low, high = MEADOW_ACCENT_SCALES[species]
    scale = low + _seed(accent_seed, "scale") / 255.0 * (high - low)
    if not _meadow_position_is_safe(
        parent_admitted, scenery_mask, x_cm, y_cm, round(_meadow_radius_cm(species) * scale),
    ) or not _meadow_ground(block, control, x_cm, y_cm)[0]:
        return rows
    rows.append((KIT_INDEX[KIT_TEMPERATE_MEADOW_ACCENT.key], SPECIES_INDEX[species], x_cm, y_cm,
                 _meadow_root_z(neighbours, block, species, x_cm, y_cm, scale), _yaw(accent_seed),
                 _scale_code(scale)))
    return rows


def _lawn_rows(
    block, neighbours, parent_admitted, scenery_mask, control, fine_x, fine_y, seed, sample, fields,
) -> list[tuple]:
    """The lawn's roots in one 6 m lattice cell (ADR 0049): each LAWN_SIDE sub-lattice square holds
    one candidate, admitted with probability max(the `kit/temperate-lawn.density` field, the
    town care's TOWN_LAWN_DENSITY * care), faded by the secondary family as the meadow is. The
    recipe places none away from buildings and regions. The lawn is what the keepout clears
    for, so it ignores the keepout; footprints, roads, water and slope still reject, and paving
    keeps only a LAWN_PAVED_WEED_SHARE of its roots. Fine grass on the flats, the hill tint on
    slopes, as the meadow tufts. A LAWN_CLUTTER_SHARE of the roots
    (the clutter field where a region steers it) draws low clutter instead, under its own kit."""
    fine_cell = BLOCK_CM // LATTICE_SIDE
    pitch = fine_cell // LAWN_SIDE
    origin_x, origin_y = (block.word >> 8) * BLOCK_CM, (block.word & 0xFF) * BLOCK_CM
    kit = KIT_INDEX[KIT_TEMPERATE_LAWN.key]
    clutter_kit = KIT_INDEX[KIT_TEMPERATE_LAWN_CLUTTER.key]
    steered = fields is not None and fields.stores_any(block.word, (LAWN_CHANNEL,))
    clutter_steered = fields is not None and fields.stores_any(block.word, (LAWN_CLUTTER_CHANNEL,))
    rows = []
    for index in range(LAWN_SIDE * LAWN_SIDE):
        sub_x, sub_y = index % LAWN_SIDE, index // LAWN_SIDE
        centre_x = fine_x * fine_cell + sub_x * pitch + pitch // 2
        centre_y = fine_y * fine_cell + sub_y * pitch + pitch // 2
        density = TOWN_LAWN_DENSITY * parent_admitted.care(centre_x, centre_y)
        if steered:
            density = max(density, fields.sample(LAWN_CHANNEL, origin_x + centre_x, origin_y + centre_y))
        if density <= 0.0:
            continue
        root_seed = contracts._domain_hash(LAWN_DOMAIN, seed, struct.pack("<I", index))
        if _seed(root_seed, "admission") >= family.interpolate(min(256.0, 256.0 * density), 0.0, sample):
            continue
        offset_x, offset_y = _offset_in_cell(root_seed, LAWN_JITTER_CM)
        x_cm, y_cm = centre_x + offset_x, centre_y + offset_y
        admitted, hillside = _meadow_ground(block, control, x_cm, y_cm)
        if not admitted or (_paved_coverage(block, control, x_cm, y_cm) >= LAWN_PAVED_COVERAGE
                            and _seed(root_seed, "lawn_paved_weed") >= 256.0 * LAWN_PAVED_WEED_SHARE):
            continue
        clutter_share = (fields.sample(LAWN_CLUTTER_CHANNEL, origin_x + x_cm, origin_y + y_cm)
                         if clutter_steered else LAWN_CLUTTER_SHARE)
        row_kit, species, scale = kit, MEADOW_TUFT_SPECIES[1 if hillside else 0], _scale_from(root_seed, KIT_TEMPERATE_LAWN)
        if _seed(root_seed, "lawn_clutter") < min(256.0, 256.0 * clutter_share):
            roll = _seed(root_seed, "lawn_clutter_species")
            species, (low, high) = next((key, scales) for key, share, scales in LAWN_CLUTTER_SPECIES if roll < share)
            row_kit, scale = clutter_kit, low + _seed(root_seed, "scale") / 255.0 * (high - low)
        if not (0 <= x_cm < BLOCK_CM and 0 <= y_cm < BLOCK_CM) or not _footprints_clear(
            scenery_mask, x_cm, y_cm, round(_meadow_radius_cm(species) * scale),
        ):
            continue
        rows.append((row_kit, SPECIES_INDEX[species], x_cm, y_cm,
                     _meadow_root_z(neighbours, block, species, x_cm, y_cm, scale),
                     _yaw(root_seed), _scale_code(scale)))
    return rows


def _desert_rows(
    block, neighbours, parent_admitted, fine_mask, control, fine_x, fine_y, seed, sample,
) -> list[tuple]:
    return _desert_rows_impl(
        block, neighbours, parent_admitted, fine_mask, control, fine_x, fine_y, seed, sample,
        _seed=_seed, _candidate_position=_candidate_position, _scale_from=_scale_from, _yaw=_yaw,
        KIT_DESERT_FINE=KIT_DESERT_FINE, DESERT_TUFT_THRESHOLD=DESERT_TUFT_THRESHOLD,
        DESERT_VARIANTS=DESERT_VARIANTS,
    )


def _desert_stream_rows(
    block, parent_admitted, scenery_mask, control, reserved: _Reserved,
) -> tuple[list[tuple], int]:
    """The corner kit's four streams as family rules over one landblock: the same lattices,
    jitter, species ladders, patch noise, slope ceiling, support fit, scenery proximity and
    greedy spacing, with the curated ellipse and negative space replaced by per-texel family
    classification and the shared road and water-bank masks. Returns (rows, candidates)."""
    return _desert_stream_rows_impl(
        block, parent_admitted, scenery_mask, control, reserved,
        _seed=_seed, _scale_from=_scale_from, _yaw=_yaw,
        DESERT_STREAMS=DESERT_STREAMS, DESERT_STREAM_SPECIES=DESERT_STREAM_SPECIES,
        DESERT_STREAM_RADII_CM=DESERT_STREAM_RADII_CM,
        DESERT_STREAM_MAX_SLOPE_DEGREES=DESERT_STREAM_MAX_SLOPE_DEGREES,
        DESERT_STREAM_MAX_SUPPORT_GAP_CM=DESERT_STREAM_MAX_SUPPORT_GAP_CM,
        SCENERY_MASK_SIDE=SCENERY_MASK_SIDE,
    )


def _tundra_stream_rows(
    block, parent_admitted, scenery_mask, control, reserved: _Reserved, fields=None,
) -> tuple[list[tuple], int]:
    """The snow corner's four open-ground streams as family rules over one landblock: the
    same cluster lattices, RNG salts, species ladders, patch noise, melt-seam and rock-ceiling
    admission, surface_variant species and scale rewrites, per-species slope ceilings, support
    fit, shelf burial, contour yaw and greedy spacing, with the curated study feather replaced
    by per-texel family classification and the shared road and water-bank masks. A region's
    `density` thins a stream (ADR 0049 P4). Returns (rows, candidates)."""
    return _tundra_stream_rows_impl(
        block, parent_admitted, scenery_mask, control, reserved, fields,
        _seed=_seed, _tundra_open_ground=_tundra_open_ground,
        TUNDRA_ROCK_TERRAIN_TYPES=TUNDRA_ROCK_TERRAIN_TYPES, TUNDRA_STREAMS=TUNDRA_STREAMS,
    )


def _tundra_open_ground(block, parent_admitted, scenery_mask, texel, reserved, seed, corner_species, rock,
                        x_cm, y_cm) -> tuple | None:
    """The corner's open-ground rules for one tundra candidate: its surface admission, the
    surface_variant species and size, the full admission-radius spacing, the open-ground support
    tolerance and burial, and contour yaw for a shelf. (species, z, yaw, scale code) or None."""
    return _tundra_open_ground_impl(
        block, parent_admitted, scenery_mask, texel, reserved, seed, corner_species, rock, x_cm, y_cm,
        _tundra_place=_tundra_place, TUNDRA_ADMISSION_RADII_CM=TUNDRA_ADMISSION_RADII_CM,
    )


def _tundra_place(block, parent_admitted, scenery_mask, texel, reserved, seed, index, size, x_cm, y_cm,
                  spacing_radius, tolerance, burial, wobble) -> tuple | None:
    """Every tundra piece's placement after its species and size are chosen: the clearance
    envelope inside the block and off scenery, the spacing reserve, the species' slope ceiling,
    the keepout, the support fit, burial and yaw (contour-following with ``wobble`` turns on a
    slope, else seeded). Reserves the spacing disc; (species, z, yaw, scale code) or None."""
    return _tundra_place_impl(
        block, parent_admitted, scenery_mask, texel, reserved, seed, index, size, x_cm, y_cm, spacing_radius,
        tolerance, burial, wobble,
        _yaw=_yaw, TUNDRA_RADII_CM=TUNDRA_RADII_CM, TUNDRA_ADMISSION_RADII_CM=TUNDRA_ADMISSION_RADII_CM,
        SCENERY_MASK_SIDE=SCENERY_MASK_SIDE, TUNDRA_SLOPE_DEGREES=TUNDRA_SLOPE_DEGREES,
        TUNDRA_SPECIES=TUNDRA_SPECIES,
    )


def _volcanic_rows(
    block, neighbours, parent_admitted, scenery_mask, control, fields=None,
) -> tuple[list[tuple], int]:
    """The volcanic corners' two kits over one landblock. Wall: the caldera study's seeded dart
    throws, each member gated at its texel (obsidian or dry ash, off the road feather and the
    water-bank band, semantic keepouts and retained scenery clear at the centre) before its
    draws exactly as the study gates by terrain, fitted per vertex with visible relief, then
    thinned by footprint within the block. Relief: the accepted formation re-rolled per anchor,
    each piece on exposed obsidian, slope-limited and fitted with the corner's ladder. Cluster
    members that land in a neighbouring block are dropped (records are per block; the study
    kept them within its own 25 blocks). A region's `density` keeps a whole wall cluster or relief
    formation with that probability at its centre, and its north-wall outcrop field (ADR 0049 P4)
    is thinned with the wall by fitted footprint. Returns (rows, candidates)."""
    return _volcanic_rows_impl(
        block, neighbours, parent_admitted, scenery_mask, control, fields, _seed=_seed,
    )


def _build_block(task) -> tuple[int, int, bytes, bytes, int, dict[int, int]]:
    """One landblock: (word, base_z, frames, record_bytes, candidate_count, per-kit counts)."""
    word, block, neighbours, parent_admitted, fine_mask, scenery_mask = task[:6]
    destinations = task[6] if len(task) > 6 else ()
    control = _WORKER_CONTROL
    if control is None:
        _fail("family dressing worker lacks terrain control")
    frames = compact._surface_frames(block)
    rows: list[tuple] = []
    candidates = 0
    fields = _WORKER_FIELDS if _WORKER_FIELDS and _WORKER_FIELDS.stores_any(word, FIELD_CHANNELS) else None
    parent_admitted = parent_admitted.steered(fields).tended(control)
    if not block.flags:
        # A region's forest accents (ADR 0049 P4) open the meadow around them.
        forest_rows, clearings, candidates = compositions.forest_accent_rows(
            block, parent_admitted, scenery_mask, control, fields)
        subcells = LATTICE_SIDE // production.GRID_SIDE
        texels_per_cell = control.resolution // LATTICE_SIDE
        for fine_y in range(LATTICE_SIDE):
            for fine_x in range(LATTICE_SIDE):
                candidates += 1
                if not parent_admitted[(fine_y // subcells) * production.GRID_SIDE + fine_x // subcells]:
                    continue
                sample = family.classify(
                    control, word,
                    fine_x * texels_per_cell + texels_per_cell // 2,
                    fine_y * texels_per_cell + texels_per_cell // 2,
                )
                if not sample.classified:
                    continue
                seed = contracts._domain_hash(
                    CANDIDATE_DOMAIN, production.EXPECTED_SOURCE,
                    struct.pack("<IHH", word, fine_x, fine_y),
                )
                if sample.dominant == family.TEMPERATE:
                    rows.extend(_temperate_rows(
                        block, neighbours, parent_admitted, scenery_mask, control, fine_x, fine_y,
                        seed, sample, fields,
                    ))
                    if parent_admitted.may_care((fine_y // subcells) * production.GRID_SIDE + fine_x // subcells) or (
                            fields is not None and fields.stores_any(word, (LAWN_CHANNEL,))):
                        rows.extend(_lawn_rows(
                            block, neighbours, parent_admitted, scenery_mask, control, fine_x, fine_y,
                            seed, sample, fields,
                        ))
                elif sample.dominant == family.DESERT:
                    rows.extend(_desert_rows(
                        block, neighbours, parent_admitted, fine_mask, control, fine_x, fine_y,
                        seed, sample,
                    ))
        rows = compositions.clear_meadow(rows, clearings, _MEADOW_KITS) + forest_rows
        stream_families = [
            key for key in (family.DESERT, family.SNOW) if _block_may_hold(control, word, key)
        ]
        if stream_families:
            # The streams run after the fine kits and keep their rows' 3 m clearance envelope,
            # as the corners keep the Local coarse/fine dressing's. Presence is read from the
            # whole type plane: a desert sliver between two 6 m lattice centres still gets its
            # 2 m candidates classified. One reserve spans both families, so a stone on a
            # snow texel never lands on a shrub the desert stream placed across the boundary.
            reserved = _Reserved()
            for row in rows:
                reserved.add(row[2], row[3], _reserve_radius_cm(row))
            for key, stream_rows_of in (
                (family.DESERT, _desert_stream_rows),
                (family.SNOW, lambda *args: _tundra_stream_rows(*args, fields)),
            ):
                if key not in stream_families:
                    continue
                stream_rows, stream_candidates = stream_rows_of(
                    block, parent_admitted, scenery_mask, control, reserved,
                )
                rows.extend(stream_rows)
                candidates += stream_candidates
        if _block_may_hold_types(
            control, word, _volcanic_wall_terrain_types(control, word) | VOLCANIC_RELIEF_TERRAIN_TYPES,
        ):
            # The volcanic kits share no texel with the other families' kits, so they need no
            # place in the reserve; the wall thins itself by footprint.
            volcanic_rows, volcanic_candidates = _volcanic_rows(
                block, neighbours, parent_admitted, scenery_mask, control, fields,
            )
            rows.extend(volcanic_rows)
            candidates += volcanic_candidates
        outcrop_rows, outcrop_candidates = temperate_outcrop.block_rows(
            block, neighbours, parent_admitted, scenery_mask, control,
            KIT_INDEX[KIT_TEMPERATE_HILLSIDE_OUTCROP.key], SPECIES_INDEX,
            destinations=destinations,
        )
        rows.extend(outcrop_rows)
        candidates += outcrop_candidates
        if family.DESERT in stream_families:
            rows, attempts = desert_ground.ground_rows(
                block, parent_admitted, scenery_mask, control, destinations,
                task[7] if len(task) > 7 else (), rows)
            candidates += attempts
    rows.sort(key=lambda row: (row[2], row[3], row[0], row[1]))
    # The reader requires (x, y, kit, species) strictly increasing and fails the whole block
    # otherwise; two meadow tufts may land on one centimetre, so keep the first of a tie.
    rows = [row for index, row in enumerate(rows)
            if index == 0 or row[:4] != rows[index - 1][:4]]
    per_kit: dict[int, int] = collections.Counter(row[0] for row in rows)
    if not rows:
        return word, 0, frames, b"", candidates, per_kit
    base_z = min(row[4] for row in rows)
    if max(row[4] for row in rows) - base_z > 0xFFFF or base_z > MAX_BASE_Z:
        _fail(f"family dressing height range exceeds uint16 in 0x{word:04X}")
    if len(rows) > MAX_RECORDS_PER_BLOCK:
        _fail(f"family dressing block 0x{word:04X} exceeds the per-block record cap")
    records = b"".join(
        RECORD.pack(kit, species, x_cm, y_cm, z_cm - base_z, yaw, scale)
        for kit, species, x_cm, y_cm, z_cm, yaw, scale in rows
    )
    return word, base_z, frames, records, candidates, per_kit


# ---------------------------------------------------------------------------------------
# Region bake and file layout
# ---------------------------------------------------------------------------------------

def build(
    source_path: Path, footprint_path: Path, control_path: Path, output: Path, *,
    origin_word: int, side: int = REGION_SIDE, workers: int | None = None,
    region_directory: Path | None = None,
) -> dict[str, object]:
    targets = region_words(origin_word, side)
    inputs = compact.Inputs(source_path, footprint_path, control_path, targets, region_directory)
    return _build_region(inputs, output, origin_word=origin_word, side=side, workers=workers)


def build_tier(
    source_path: Path, footprint_path: Path, control_path: Path, tier_directory: Path, *,
    chunk_side: int | None = None, workers: int | None = None, region_directory: Path | None = None,
    town_index_path: Path | None = None,
) -> dict[str, object]:
    """Bake the whole exterior world as the shipped Base tier: one ACBK chunk file per canonical
    `chunk_side` region tiling the 255x255 world, plus the tier version marker, exactly as
    compact_coverage_v1.build_tier does for ACBC (see biome_family_dressing_tier_v1)."""
    inputs = compact.load_tier_inputs(source_path, footprint_path, control_path,
                                      region_directory=region_directory, town_index_path=town_index_path)
    from tools.biome import tier_chunks_v1 as tier_chunks
    from tools.rendition import biome_family_dressing_tier_v1 as tier
    return tier_chunks.resumable_tier(write_tier, inputs, tier, tier_directory,
                                      chunk_side=chunk_side, workers=workers)


def write_tier(inputs: compact.Inputs, tier_directory: Path, *, chunk_side: int | None = None,
               workers: int | None = None, reuse=None,
               placed=None, blocks=None) -> dict[str, object]:
    """As compact_coverage_v1.write_tier, for ACBK."""
    from tools.biome import tier_chunks_v1 as tier_chunks
    from tools.rendition import biome_family_dressing_tier_v1 as tier

    chunk_side = chunk_side or tier.WORLD_CHUNK_SIDE
    started = time.perf_counter()
    tier_directory = Path(tier_directory)
    desert_blocks = {word for word in inputs.source.blocks if _block_may_hold(inputs.control, word, family.DESERT)}
    inputs.desert_canopy = desert_ground.canopy_index(
        Path(inputs.control_path).parent, desert_blocks, required=bool(desert_blocks))
    reports, keys, reused = tier_chunks.write_chunks(
        tier_chunks.Producer("family dressing tier", tier, "biome_family_dressing.acbk", _worker_init,
                             _build_region, region_tasks, chunk_recipe),
        inputs, tier_directory, chunk_side=chunk_side,
        pool_size=max(workers or compact.default_worker_count(), 1), workers=workers, reuse=reuse,
        placed=placed, blocks=blocks)
    # Marker last: a directory without it is an incomplete bake and never stages. It names the
    # side the chunks were actually cut at; stage() then refuses anything but the world side.
    tier.write_version_marker(tier_directory, tier.VersionMarker(
        VERSION, tier.recipe_tag(), chunk_side, inputs.fields.tag(FIELD_CHANNELS),
        inputs.town_index.tag()))
    kits: collections.Counter = collections.Counter()
    for report in reports:
        kits.update(report["accepted_by_kit"])
    summary = {
        "schema": "mattekar.biome-family-dressing-tier-report.v1",
        "chunk_side": chunk_side,
        "chunk_count": len(keys),
        "chunk_keys": keys,
        "reused_chunks": len(reused),
        # The totals below cover the built chunks only; a reused chunk was measured when built.
        "built_chunks": len(reports),
        "accepted_placements": sum(r["accepted_placements"] for r in reports),
        "accepted_by_kit": dict(sorted(kits.items())),
        "raw_bytes": sum(r["raw_bytes"] for r in reports),
        "zlib_6_bytes": sum(r["zlib_6_bytes"] for r in reports),
        "footprint_failed_blocks": sorted(
            word for r in reports for word in r["footprint_failed_blocks"]),
        "generation_seconds": round(time.perf_counter() - started, 6),
        "tier_directory": str(tier_directory),
    }
    print(json.dumps({key: value for key, value in summary.items() if key != "chunk_keys"},
                     indent=2, sort_keys=True))
    return summary


def _neighbourhood(source: production.SourceDocument, word: int) -> dict[int, production.SourceBlock]:
    block_x, block_y = word >> 8, word & 0xFF
    result = {}
    for dx in (-1, 0, 1):
        for dy in (-1, 0, 1):
            x, y = block_x + dx, block_y + dy
            if 0 <= x <= 0xFE and 0 <= y <= 0xFE:
                block = source.blocks.get((x << 8) | y)
                if block is not None:
                    result[(x << 8) | y] = block
    return result


def _block_outdoor_destinations(town_idx, word: int, margin_cm: int = 1200) -> tuple[tuple[int, int], ...]:
    """Outdoor town_index destinations (portals, lifestones, signs, NPCs, wells, forges)
    in or within `margin_cm` of landblock `word`, returned in `word`-local centimetres."""
    if town_idx is None:
        return ()
    bx, by = word >> 8, word & 0xFF
    out: list[tuple[int, int]] = []
    for dx in (-1, 0, 1):
        for dy in (-1, 0, 1):
            nx, ny = bx + dx, by + dy
            if not (0 <= nx <= 0xFE and 0 <= ny <= 0xFE):
                continue
            nw = (nx << 8) | ny
            for inst in town_idx.blocks.get(nw, ()):
                if not inst.outdoor:
                    continue
                lx = dx * BLOCK_CM + inst.x_cm
                ly = dy * BLOCK_CM + inst.y_cm
                if -margin_cm <= lx < BLOCK_CM + margin_cm and -margin_cm <= ly < BLOCK_CM + margin_cm:
                    out.append((lx, ly))
    return tuple(out)


def region_tasks(inputs, targets) -> tuple[list, frozenset[int]]:
    """The block tasks a region sends its workers, and the targets whose footprints failed."""
    source, scenery = inputs.source, inputs.scenery
    if not hasattr(inputs, "desert_canopy"):
        inputs.desert_canopy = desert_ground.canopy_index(
            Path(inputs.control_path).parent, inputs.source.blocks, required=False)
    if set(targets) - set(source.blocks):
        _fail("family dressing source does not cover the region")
    fine_masks = scenery.fine_masks.get(LATTICE_SIDE)
    scenery_masks = scenery.fine_masks.get(SCENERY_MASK_SIDE)
    failed_words = frozenset(scenery.failed_words) & set(targets)
    if (
        fine_masks is None or scenery_masks is None
        or not set(targets) <= (set(fine_masks) & set(scenery_masks) | failed_words)
    ):
        _fail("family dressing footprint artifact does not cover the region")
    tasks = [
        (word, source.blocks[word], _neighbourhood(source, word),
         compact._parent_admitted(source.blocks[word], inputs.building_cells,
                                  inputs.care_destinations), fine_masks[word],
         scenery_masks[word], _block_outdoor_destinations(getattr(inputs, "town_index", None), word),
         inputs.desert_canopy.get(word, ()))
        for word in targets if word not in failed_words
    ]
    return tasks, failed_words


def chunk_recipe(inputs) -> bytes:
    """Everything a family dressing chunk is built from besides its block tasks and terrain
    control: the format, recipe, classifier, kit table and the ground-cover fields."""
    return compact._canonical({
        "format": FORMAT_REVISION, "version": VERSION, "recipe": recipe_hash().hex(),
        "classifier": family.classifier_hash().hex(), "table": _sha(table_bytes()).hex(),
        "fields": _sha(inputs.fields_bytes).hex(),
    })


def stored_rows(data: bytes) -> dict[int, tuple]:
    """The rows _build_block returned for the complete, intact blocks of a chunk file. The candidate
    count, which only the bake report used, is not stored and reads as zero."""
    header = HEADER.unpack_from(data)
    count, table_offset, table_bytes_, payload_offset = header[6], header[8], header[9], header[10]
    rows = {}
    for index in range(count):
        word, base_z, records, offset, size, flags, digest, _ = ENTRY.unpack_from(
            data, table_offset + table_bytes_ + index * ENTRY.size)
        payload = data[payload_offset + offset:payload_offset + offset + size]
        if flags == ENTRY_FLAG_COMPLETE and _sha(struct.pack("<IiI", word, base_z, records) + payload) == digest:
            placed = payload[SURFACE_FRAME_BYTES:]
            rows[word] = (word, base_z, payload[:SURFACE_FRAME_BYTES], placed, 0,
                          collections.Counter(row[0] for row in RECORD.iter_unpack(placed)))
    return rows


def _build_region(
    inputs, output: Path, *, origin_word: int, side: int, workers: int | None,
    write_report: bool = True,
    pool: tuple[concurrent.futures.ProcessPoolExecutor, int] | None = None,
    tier_chunk: bool = False,
    earlier_rows: dict[int, tuple] | None = None,
) -> dict[str, object]:
    """`pool` is a shared (executor, size) from compact.block_pool; without one the region
    starts its own."""
    from tools.biome import tier_chunks_v1 as tier_chunks
    started = time.perf_counter()
    targets = region_words(origin_word, side)
    source, scenery, control = inputs.source, inputs.scenery, inputs.control
    tasks, failed_words = region_tasks(inputs, targets)
    worker_count = pool[1] if pool else min(
        max(workers or compact.default_worker_count(), 1), max(len(tasks), 1))

    def rows():
        failed_iter = iter(sorted(failed_words))
        next_failed = next(failed_iter, None)

        def incomplete_row(word):
            return (word, 0, compact._surface_frames(source.blocks[word]), b"", LATTICE_SIDE ** 2,
                    {}, ENTRY_FLAG_INCOMPLETE)

        if tasks:
            window = max(worker_count * 4, 1)
            with (contextlib.nullcontext(pool[0]) if pool
                  else compact.block_pool(inputs, worker_count, _worker_init)) as executor:
                pending: collections.deque = collections.deque()
                task_iter = iter(tasks)
                while True:
                    while len(pending) < window:
                        task = next(task_iter, None)
                        if task is None:
                            break
                        pending.append(tier_chunks.submit_block(executor, _build_block, task, earlier_rows))
                    if not pending:
                        break
                    row = pending.popleft().result()
                    while next_failed is not None and next_failed < row[0]:
                        yield incomplete_row(next_failed)
                        next_failed = next(failed_iter, None)
                    yield (*row, ENTRY_FLAG_COMPLETE)
        while next_failed is not None:
            yield incomplete_row(next_failed)
            next_failed = next(failed_iter, None)

    output.mkdir(parents=True, exist_ok=True)
    artifact_path = output / "biome_family_dressing.acbk"
    payload_temporary = artifact_path.with_suffix(".payload.tmp")
    table = table_bytes()
    entries: list[bytes] = []
    payload_bytes = 0
    payload_hasher = hashlib.sha256()
    total_candidates = 0
    total_records = 0
    kit_counts: collections.Counter = collections.Counter()
    with payload_temporary.open("wb") as payload_file:
        for word, base_z, frames, records, candidates, per_kit, flags in rows():
            count = len(records) // RECORD.size
            block_payload = frames + records
            entries.append(ENTRY.pack(
                word, base_z, count, payload_bytes, len(block_payload), flags,
                _sha(struct.pack("<IiI", word, base_z, count) + block_payload), 0,
            ))
            payload_file.write(block_payload)
            payload_hasher.update(block_payload)
            payload_bytes += len(block_payload)
            total_candidates += candidates
            total_records += count
            kit_counts.update(per_kit)
    if len(entries) != len(targets):
        payload_temporary.unlink(missing_ok=True)
        _fail("family dressing did not produce every target")
    entry_bytes = b"".join(entries)
    table_offset = HEADER.size
    payload_offset = table_offset + len(table) + len(entry_bytes)
    file_bytes = payload_offset + payload_bytes
    if file_bytes > MAX_RAW_FILE_BYTES:
        payload_temporary.unlink(missing_ok=True)
        _fail("family dressing artifact exceeds the raw-byte limit")
    recipe = recipe_hash()
    classifier = family.classifier_hash()
    payload_hash = payload_hasher.digest()
    source_hash, scenery_hash, terrain_hash = (
        compact.chunk_digests(entry_bytes, payload_hash) if tier_chunk else
        (source.data_sha256, scenery.report_sha256, control.identity))
    artifact_identity = _sha(
        b"MattekarBiomeFamilyDressingArtifactV1\0" + source_hash + scenery_hash
        + terrain_hash + classifier + recipe,
    )
    header = HEADER.pack(
        MAGIC, VERSION, HEADER.size, file_bytes, origin_word, side, len(entries), ENTRY.size,
        table_offset, len(table), payload_offset, source_hash, scenery_hash,
        terrain_hash, classifier, recipe, payload_hash,
    )
    temporary = artifact_path.with_suffix(".tmp")
    artifact_hasher = hashlib.sha256()
    with temporary.open("wb") as artifact_file, payload_temporary.open("rb") as payload_file:
        for chunk in (header, table, entry_bytes):
            artifact_file.write(chunk)
            artifact_hasher.update(chunk)
        while block := payload_file.read(8 * 1024 * 1024):
            artifact_file.write(block)
            artifact_hasher.update(block)
    payload_temporary.unlink()
    if temporary.stat().st_size != file_bytes:
        temporary.unlink()
        _fail("family dressing file length is inconsistent")
    temporary.replace(artifact_path)
    zlib_bytes = compact._streamed_compressed_size(artifact_path, zlib.compressobj(6))
    lzma_bytes = (
        compact._streamed_compressed_size(artifact_path, lzma.LZMACompressor(preset=6))
        if file_bytes <= XZ_PROBE_LIMIT_BYTES and not tier_chunk else None
    )
    if max(zlib_bytes, lzma_bytes or 0) > MAX_COMPRESSED_FILE_BYTES:
        _fail("family dressing artifact exceeds the compressed download limit")
    report: dict[str, object] = {
        "schema": "mattekar.biome-family-dressing-report.v1",
        "format_revision": FORMAT_REVISION,
        "origin_landblock": f"0x{origin_word:04X}",
        "region_side": side,
        "block_count": len(entries),
        "candidate_count": total_candidates,
        "accepted_placements": total_records,
        "accepted_by_kit": {KITS[index].key: count for index, count in sorted(kit_counts.items())},
        "footprint_failed_blocks": [f"0x{word:04X}" for word in sorted(failed_words)],
        "artifact_identity_sha256": artifact_identity.hex(),
        "artifact_sha256": artifact_hasher.hexdigest(),
        "family_classifier_sha256": classifier.hex(),
        "recipe_sha256": recipe.hex(),
        "source_stream_sha256": source.data_sha256.hex(),
        "raw_bytes": file_bytes,
        "record_bytes": total_records * RECORD.size,
        "surface_frame_bytes": SURFACE_FRAME_BYTES * len(entries),
        "zlib_6_bytes": zlib_bytes,
        "xz_bytes": lzma_bytes,
        "hard_raw_budget_bytes": MAX_RAW_FILE_BYTES,
        "hard_compressed_budget_bytes": MAX_COMPRESSED_FILE_BYTES,
        "generation_seconds": round(time.perf_counter() - started, 6),
        "workers": worker_count,
    }
    report["report_identity_sha256"] = _sha(compact._canonical(report)).hex()
    if write_report:
        (output / "biome_family_dressing_report_v1.json").write_bytes(compact._canonical(report))
        print(json.dumps(report, indent=2, sort_keys=True))
    return report


def _main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("footprints", type=Path)
    parser.add_argument("terrain_control", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--origin", type=lambda value: int(value, 0), default=0xA0A0)
    parser.add_argument("--side", type=int, default=REGION_SIDE)
    parser.add_argument("--all", action="store_true",
                        help="bake every exterior landblock as one artifact (origin 0x0000, side 255)")
    parser.add_argument("--tier", action="store_true",
                        help="bake the whole world as the shipped Base tier of chunk files into "
                             "OUTPUT (the BiomeFamilyDressing directory), plus its version marker")
    parser.add_argument("--chunk-side", type=int, default=None,
                        help="chunk side for --tier (default: the tier's world chunk side)")
    parser.add_argument("--workers", type=int)
    parser.add_argument("--ground-cover-regions", type=Path, default=None,
                        help="ground-cover region directory (default: tools/biome/data/ground_cover)")
    args = parser.parse_args()
    if args.tier:
        build_tier(args.source, args.footprints, args.terrain_control, args.output,
                   chunk_side=args.chunk_side, workers=args.workers,
                   region_directory=args.ground_cover_regions)
        return 0
    origin, side = (0x0000, WORLD_SIDE) if args.all else (args.origin, args.side)
    build(args.source, args.footprints, args.terrain_control, args.output,
          origin_word=origin, side=side, workers=args.workers,
          region_directory=args.ground_cover_regions)
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
