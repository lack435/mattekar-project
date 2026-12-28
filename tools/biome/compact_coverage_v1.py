"""Build the compact precomputed temperate-coverage artifact (ACBC v3).

ACBC stores one 128x128 admission bitset and exact centimeter height deltas per
landblock, plus the two baked surface frames for each terrain cell. Candidate
XY jitter, scale, yaw, quality rank, and placement identity
remain deterministic functions of the candidate index and the artifact identity.

A region is any canonical square up to the whole 255x255 exterior world (`--all`).
The runtime keeps only the 64-byte directory resident and reads block payloads by
offset, so a world artifact (641 MB raw as measured on 2026-09-09) is never held in memory; the producer
likewise streams block payloads to disk as workers finish them. Every block carries a
status flag: `ENTRY_FLAG_COMPLETE`, or `ENTRY_FLAG_INCOMPLETE` for a block whose scenery
footprint target the exporter failed closed (no admitted candidates, frames still baked),
so the runtime can tell "nothing admitted" from "no evidence".
"""

from __future__ import annotations

import argparse
import collections
import concurrent.futures
import contextlib
import copy
import functools
import hashlib
import json
import lzma
import math
import os
from pathlib import Path
import struct
import sys
import time
import zlib


ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import corner_accents_v1 as corner_accents
from tools.biome import family_v1 as family
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import production_v1 as production
from tools.biome import town_index_v1 as town_index


MAGIC = b"ACBC"
VERSION = 3
REGION_SIDE = 17
WORLD_SIDE = 255
GRID_SIDE = production.TEMPERATE_COVERAGE_GRID_SIDE
MASK_BYTES = GRID_SIDE * GRID_SIDE // 8
SPLIT_BYTES = 8
SURFACE_FRAME_BYTES = SPLIT_BYTES + 64 * 2 * 4
HEADER = struct.Struct("<4sIIQIHHIIIQ32s32s32s32s")
ENTRY = struct.Struct("<IiIIII32sII")
ENTRY_FLAG_COMPLETE = 1
ENTRY_FLAG_INCOMPLETE = 2
ENTRY_FLAGS = (ENTRY_FLAG_COMPLETE, ENTRY_FLAG_INCOMPLETE)
# The runtime reads block payloads by offset from disk, so the raw ceiling is not a memory
# budget; directory offsets are u32, which bounds a file at 4 GiB. The compressed ceiling
# still governs a download.
MAX_RAW_FILE_BYTES = 0xFFFF_FFFF
MAX_COMPRESSED_FILE_BYTES = 4_000_000_000
# Probe compressed sizes with xz only while it stays cheap; a world artifact reports zlib only.
XZ_PROBE_LIMIT_BYTES = 256 * 1024 * 1024
FORMAT_REVISION = "mattekar-biome-compact-coverage-v3-block-status"
# Dedicated compact-presentation palette, not a fluid/physics classification.
# Type 21 resolves to grassy SurfaceTexture 0x05001466 in the accepted DAT and
# belongs to the temperate class of family_v1.TERRAIN_CLASSES. Other reserved types stay out.
# Type 5 is the reviewed MudRichDirt soil (0x05001462) at the original shore tests;
# keep its vegetation transition, with actual water/bank exclusion taking priority.
# Water/obsidian are admitted only to reach the precise masks below.
FINE_TERRAIN_TYPES = frozenset((1, 3, 5, 9, 21, 6, 16))
# SemiBarrenRock (14) is grassy hillside except in a volcanic landblock, by the same rule the
# family dressing classifier applies (family_v1.VOLCANIC_CONTEXT_FAMILY): its short grass must
# continue across the hill the family grass mats dress.
CONTEXTUAL_FINE_TERRAIN_TYPES = frozenset(family.VOLCANIC_CONTEXT_FAMILY)
# tan(50 deg) in Q16: the tufts follow the baked surface frame, so only cliff faces stay bare,
# as for the family grass mats.
MAXIMUM_SLOPE_Q16 = 78103
# The world coverage recipe, mirrored by FAcBiomeCompactCoverageArtifact::RecipeRevision. It
# followed production.TEMPERATE_COVERAGE_RECIPE_REVISION (24) until the SemiBarrenRock and
# slope rules above split the world tier from the Local corner's recipe (26: the density
# threshold below). 30: the grass opens around a region's forest accents (ADR 0049 P4), not
# around the temperate corner's curated ones. 31: town destinations keep ground (#2620).
# 32: statics clear their ground contact, not a shrunken disc (ACBF footprint v5, #4469).
# 33: a door-less building (a fence side, a wall) clears its contact without a disc (ACBF v6).
# 34: SemiBarrenRock volcanic context is local to Aerlinthe or 48 m of active lava/ash (#7327).
RECIPE_REVISION = 34
# The world tier's share of ground the coverage noise leaves bare. With the remastered turf
# beneath, larger gaps read as smooth lawn patches beside textured ground, so few remain.
DENSITY_THRESHOLD = 0.20
# ADR 0049: the bake channels this producer reads from the ground-cover fields. `density`
# scales the share of lattice candidates the noise admits (density_threshold) and saturates
# once every candidate passes; it never adds candidates. A region's forest accents
# (kit/temperate-forest-accent.density, ADR 0049 P4) open the grass around them.
FIELD_CHANNELS = ("coverage.density", "settlement.clearance", "kit/temperate-forest-accent.density")
# The shared settlement keepout's relaxation (ParentAdmission.steered); both producers read it.
SETTLEMENT_CHANNEL = "settlement.clearance"
# Settlement clearance (revision 27). Grass keeps its distance from a building cell by the
# Euclidean distance to that 24 m cell, not by clearing every dilated 24 m cell whole, which
# left hard, grid-aligned squares of bare ground around towns. Admission ramps from none at
# INNER to full at OUTER, and a world-absolute noise shifts that band by up to WOBBLE, so a
# town's margin reads as an irregular, thinning edge. The family dressing shares this rule.
SETTLEMENT_CLEAR_INNER_CM = 1400
SETTLEMENT_CLEAR_OUTER_CM = 3000
SETTLEMENT_CLEAR_WOBBLE_CM = 600
SETTLEMENT_CLEAR_NOISE_SCALE = 3
SETTLEMENT_CLEAR_NOISE_OFFSET_CM = (3_300_017, 6_100_009)
_SETTLEMENT_REACH_CM = SETTLEMENT_CLEAR_OUTER_CM + SETTLEMENT_CLEAR_WOBBLE_CM
# Town care (revisions 28-29, ADR 0049). Townsfolk keep the ground around their buildings and
# along their roads short, by hand and so imperfectly. A building's care is 1 within CARE_INNER
# of its cell and fades to 0 at CARE_OUTER (shifted by the keepout's own wobble); buildings'
# care adds up, so the ground between them is kept best. A road is a town road where a building
# is within ROAD_TOWN_INNER, fading to a wild road at ROAD_TOWN_OUTER, and a town road's care
# is 1 within ROAD_CARE_INNER of it, fading to 0 at ROAD_CARE_OUTER. The town lawn
# (family_dressing_v1._lawn_rows) grows where the ground is cared for, and the long grass is
# cut there (ParentAdmission.admits(long_grass=True)). Uncut patches of world-absolute noise
# thin the care, and so leave some long grass, most where the care is weakest: full care
# keeps UNCUT_KEPT of a patch. Past the bands, in town or not, the world recipe is unchanged.
TOWN_CARE_INNER_CM = 1000
TOWN_CARE_OUTER_CM = 3000
TOWN_ROAD_TOWN_INNER_CM = 2400
TOWN_ROAD_TOWN_OUTER_CM = 4800
TOWN_ROAD_CARE_INNER_CM = 200
TOWN_ROAD_CARE_OUTER_CM = 700
TOWN_UNCUT_NOISE_SCALE = 2
TOWN_UNCUT_NOISE_OFFSET_CM = (-4_700_023, 2_900_041)
TOWN_UNCUT_LOW = 0.55
TOWN_UNCUT_HIGH = 0.80
TOWN_UNCUT_SHARE = 0.7
TOWN_UNCUT_KEPT = 0.2
# Town destinations (revision 31, issue #2620). The server-spawned lifestones, wells, portals,
# forges, signs and NPCs of the world town index (town_index_v1) keep the ground around them
# too: a destination's care is 1 within DESTINATION_CARE_INNER and fades to 0 at
# DESTINATION_CARE_OUTER (shifted by the keepout's wobble), and it adds up with the buildings'
# and roads' care. A destination counts as a town's by the town roads' band: fully with a
# building within ROAD_TOWN_INNER, not at all past ROAD_TOWN_OUTER, so a wilderness portal or
# a hermit keeps no lawn. One standing more than DESTINATION_ELEVATED off the terrain (a tower
# or an upper floor, as town_paths.ELEVATED_CM) keeps none either.
TOWN_DESTINATION_CARE_INNER_CM = 600
TOWN_DESTINATION_CARE_OUTER_CM = 1800
TOWN_DESTINATION_ELEVATED_CM = 300
BLOCK_CM = production.GRID_SIDE * production.CELL_CENTIMETERS
_DESTINATION_REACH_CM = TOWN_DESTINATION_CARE_OUTER_CM + SETTLEMENT_CLEAR_WOBBLE_CM
_TOWN_REACH_CM = max(_SETTLEMENT_REACH_CM, TOWN_CARE_OUTER_CM + SETTLEMENT_CLEAR_WOBBLE_CM,
                     TOWN_ROAD_TOWN_OUTER_CM + SETTLEMENT_CLEAR_WOBBLE_CM)


class CompactCoverageError(RuntimeError):
    pass


def _fail(message: str) -> None:
    raise CompactCoverageError(message)


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def _streamed_compressed_size(path: Path, compressor) -> int:
    """Compressed length of the whole file as one stream, without holding it in memory."""
    total = 0
    with path.open("rb") as handle:
        while chunk := handle.read(8 * 1024 * 1024):
            total += len(compressor.compress(chunk))
    return total + len(compressor.flush())


def _canonical(value: object) -> bytes:
    return (json.dumps(value, sort_keys=True, separators=(",", ":")) + "\n").encode("ascii")


def region_words(origin_word: int, side: int = REGION_SIDE) -> tuple[int, ...]:
    if side <= 0 or side > WORLD_SIDE or origin_word < 0 or origin_word > 0xFEFE:
        _fail("compact coverage region origin or side is invalid")
    origin_x, origin_y = origin_word >> 8, origin_word & 0xFF
    if origin_x + side > 255 or origin_y + side > 255:
        _fail("compact coverage region crosses the exterior world edge")
    return tuple(
        (x << 8) | y
        for x in range(origin_x, origin_x + side)
        for y in range(origin_y, origin_y + side)
    )


def _rect_distance(rect: tuple[int, int, int, int], x_cm: float, y_cm: float) -> float:
    left, bottom, right, top = rect
    return math.hypot(max(left - x_cm, 0, x_cm - right), max(bottom - y_cm, 0, y_cm - top))


def _rects_apart(a: tuple[int, int, int, int], b: tuple[int, int, int, int]) -> float:
    return math.hypot(max(b[0] - a[2], 0, a[0] - b[2]), max(b[1] - a[3], 0, a[1] - b[3]))


def _smoothstep(edge0: float, edge1: float, value: float) -> float:
    t = min(1.0, max(0.0, (value - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def _clearance_roll(absolute_x_cm: int, absolute_y_cm: int) -> float:
    value = (absolute_x_cm * 374761393 + absolute_y_cm * 668265263) & 0xFFFFFFFF
    value = ((value ^ (value >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((value ^ (value >> 16)) & 0xFFFF) / 65536


class ParentAdmission:
    """One landblock's settlement keepout and town care. Indexing a 24 m parent cell answers
    whether any point in it may hold a placement (never in an incomplete block); admits() is
    the exact test at one landblock-local point, which every placement in a cell near a
    building must also pass, and care() the town care there. Points past the block edge are
    answered too. Town roads count only once tended() has read the block's roads; town
    destinations (absolute x, y and town weight) are given with the buildings.

    A region relaxes the keepout through the `settlement.clearance` field (ADR 0049; see
    steered()): where it falls below 1, a point the keepout (or the town care) rejects is still
    admitted with probability 1 - clearance, so a town's lawn can reach its buildings. The
    fine 1.5 m footprints, roads, water and terrain still reject at the candidate."""

    def __init__(self, word: int, cells: tuple[bool, ...],
                 near: tuple[tuple[tuple[int, int, int, int], ...], ...],
                 buildings: tuple[tuple[int, int, int, int], ...], complete: bool = True,
                 near_destinations: tuple[tuple[tuple[int, int, float], ...], ...] | None = None,
                 destinations: tuple[tuple[int, int, float], ...] = ()):
        self._word = word
        self._origin = ((word >> 8) * BLOCK_CM, (word & 0xFF) * BLOCK_CM)
        self._cells = cells
        self._near = near
        self._buildings = buildings
        self._complete = complete
        self._near_destinations = near_destinations or ((),) * len(cells)
        self._destinations = destinations
        self._fields = None
        self._roads = None

    def steered(self, fields) -> "ParentAdmission":
        """This keepout relaxed by the block's `settlement.clearance` field; itself when the
        block is incomplete or no region stores the channel here (the recipe unchanged)."""
        if not self._complete or fields is None or not fields.stores_any(self._word, (SETTLEMENT_CHANNEL,)):
            return self
        relaxed = copy.copy(self)
        relaxed._fields = fields
        return relaxed

    def tended(self, control: production.TerrainControl) -> "ParentAdmission":
        """This admission with the block's roads read from `control`, so town roads add care;
        itself when the block is incomplete, no building is in reach or no road is near."""
        if not self._complete or not self._buildings:
            return self
        roads = _road_distances(control, self._word)
        if roads is None:
            return self
        tended = copy.copy(self)
        tended._roads = roads
        return tended

    def __getitem__(self, index):
        # Every cell of a complete block may hold something: a building cell keeps its uncut
        # patches and its lawn; admits() and care() are the exact tests.
        return self._complete

    def __len__(self) -> int:
        return len(self._cells)

    def __iter__(self):
        return (self[index] for index in range(len(self._cells)))

    def may_care(self, index: int) -> bool:
        """Whether any point of this 24 m parent cell may be cared for (a building or a town
        destination in reach)."""
        return self._complete and bool(self._near[index] or self._near_destinations[index])

    def care(self, x_cm: int, y_cm: int) -> float:
        """Town care at a landblock-local point: 1 by a building, a town road or a town
        destination, fading to 0 past the care bands, less inside an uncut patch; 0 in an
        incomplete block."""
        terms = self._care_terms(x_cm, y_cm) if self._complete else None
        if terms is None:
            return 0.0
        _shifted, base, uncut = terms
        return base * (1.0 - uncut)

    def admits(self, x_cm: int, y_cm: int, long_grass: bool = False) -> bool:
        """`long_grass` is the temperate long grass (the coverage tufts and the meadow), which
        the town care also cuts: it stays where a roll clears the care."""
        if self._complete and self._open(x_cm, y_cm, long_grass):
            return True
        if self._fields is None:
            return False
        absolute_x, absolute_y = self._origin[0] + x_cm, self._origin[1] + y_cm
        clearance = min(1.0, self._fields.sample(SETTLEMENT_CHANNEL, absolute_x, absolute_y))
        # A roll of its own, so the relaxed points do not trace the keepout ramp's grain.
        return _clearance_roll(absolute_x + 1_000_003, absolute_y + 2_000_029) < 1.0 - clearance

    def _open(self, x_cm: int, y_cm: int, long_grass: bool) -> bool:
        terms = self._care_terms(x_cm, y_cm)
        if terms is None:
            return True
        shifted, base, uncut = terms
        absolute_x, absolute_y = self._origin[0] + x_cm, self._origin[1] + y_cm
        ramp = (shifted - SETTLEMENT_CLEAR_INNER_CM) / (SETTLEMENT_CLEAR_OUTER_CM - SETTLEMENT_CLEAR_INNER_CM)
        if ramp < 1 and not (ramp > 0 and _clearance_roll(absolute_x, absolute_y) < ramp):
            # Imperfect care: an uncut patch keeps some long grass even by the buildings. Only the
            # temperate long grass; every other kit keeps the keepout exactly.
            if not (long_grass and uncut > 0.0
                    and _clearance_roll(absolute_x + 7_000_003, absolute_y + 5_000_011) < TOWN_UNCUT_SHARE * uncut):
                return False
        if not long_grass or base <= 0.0:
            return True
        return _clearance_roll(absolute_x + 3_000_017, absolute_y + 9_000_011) >= base * (1.0 - uncut)

    def _care_terms(self, x_cm: int, y_cm: int) -> tuple[float, float, float] | None:
        """(the wobbled distance to the nearest building cell, infinite with none in reach;
        the care before the uncut patches; the uncut patch's strength as the care leaves it),
        or None with no building or town destination in reach."""
        cell = production.CELL_CENTIMETERS
        inside = 0 <= x_cm < BLOCK_CM and 0 <= y_cm < BLOCK_CM
        index = (y_cm // cell) * production.GRID_SIDE + x_cm // cell
        near = self._near[index] if inside else self._buildings
        destinations = self._near_destinations[index] if inside else self._destinations
        if not near and not destinations:
            return None
        absolute_x, absolute_y = self._origin[0] + x_cm, self._origin[1] + y_cm
        distances = [_rect_distance(rect, absolute_x, absolute_y) for rect in near]
        nearest = min(distances, default=math.inf)
        if nearest >= _TOWN_REACH_CM and not destinations:
            return None
        noise = production._temperate_coverage_noise(
            absolute_x * SETTLEMENT_CLEAR_NOISE_SCALE + SETTLEMENT_CLEAR_NOISE_OFFSET_CM[0],
            absolute_y * SETTLEMENT_CLEAR_NOISE_SCALE + SETTLEMENT_CLEAR_NOISE_OFFSET_CM[1],
        )
        wobble = (2 * min(1.0, max(0.0, noise)) - 1) * SETTLEMENT_CLEAR_WOBBLE_CM
        # Each building's care adds to the others': the ground is left uncared for only where
        # every building leaves it so.
        left = 1.0
        for distance in distances:
            if distance + wobble < TOWN_CARE_OUTER_CM:
                left *= _smoothstep(TOWN_CARE_INNER_CM, TOWN_CARE_OUTER_CM, distance + wobble)
        for destination_x, destination_y, weight in destinations:
            distance = math.hypot(destination_x - absolute_x, destination_y - absolute_y) + wobble
            if distance < TOWN_DESTINATION_CARE_OUTER_CM:
                left *= 1.0 - weight * (1.0 - _smoothstep(
                    TOWN_DESTINATION_CARE_INNER_CM, TOWN_DESTINATION_CARE_OUTER_CM, distance))
        if self._roads is not None and nearest + wobble < TOWN_ROAD_TOWN_OUTER_CM:
            road = self._road_distance(x_cm, y_cm)
            if road < TOWN_ROAD_CARE_OUTER_CM:
                town = 1.0 - _smoothstep(TOWN_ROAD_TOWN_INNER_CM, TOWN_ROAD_TOWN_OUTER_CM, nearest + wobble)
                left *= 1.0 - town * (1.0 - _smoothstep(TOWN_ROAD_CARE_INNER_CM, TOWN_ROAD_CARE_OUTER_CM, road))
        base = 1.0 - left
        if base <= 0.0:
            # No care, so past the keepout too: nothing reads the uncut patches here.
            return nearest + wobble, 0.0, 0.0
        uncut = self._uncut(absolute_x, absolute_y) * (1.0 - (1.0 - TOWN_UNCUT_KEPT) * base)
        return nearest + wobble, base, uncut

    def _road_distance(self, x_cm: int, y_cm: int) -> float:
        margin, width, texel_cm, distances = self._roads
        texel_x = min(width - 1, max(0, int(x_cm // texel_cm) + margin))
        texel_y = min(width - 1, max(0, int(y_cm // texel_cm) + margin))
        return distances[texel_y * width + texel_x] * texel_cm

    @staticmethod
    def _uncut(absolute_x: int, absolute_y: int) -> float:
        noise = production._temperate_coverage_noise(
            absolute_x * TOWN_UNCUT_NOISE_SCALE + TOWN_UNCUT_NOISE_OFFSET_CM[0],
            absolute_y * TOWN_UNCUT_NOISE_SCALE + TOWN_UNCUT_NOISE_OFFSET_CM[1],
        )
        return _smoothstep(TOWN_UNCUT_LOW, TOWN_UNCUT_HIGH, noise)


def _road_distances(control: production.TerrainControl, word: int) -> tuple | None:
    """(margin, width, texel_cm, distances): each terrain-control texel's chamfer distance, in
    texels, to the nearest road texel, over the block and a margin past its edges; None when
    no road texel is in that span."""
    side = control.resolution
    texel_cm = BLOCK_CM / side
    margin = math.ceil(TOWN_ROAD_CARE_OUTER_CM / texel_cm) + 1
    width = side + 2 * margin
    far = float(2 * width)
    threshold = production.TEMPERATE_COVERAGE_ROAD_THRESHOLD * 255
    distances = [
        0.0 if production._temperate_control_sample(control, word, x - margin, y - margin)[3] >= threshold
        else far
        for y in range(width) for x in range(width)
    ]
    if 0.0 not in distances:
        return None
    diagonal = math.sqrt(2.0)
    for y in range(width):
        for x in range(width):
            index = y * width + x
            best = distances[index]
            if x > 0:
                best = min(best, distances[index - 1] + 1.0)
            if y > 0:
                best = min(best, distances[index - width] + 1.0)
                if x > 0:
                    best = min(best, distances[index - width - 1] + diagonal)
                if x < width - 1:
                    best = min(best, distances[index - width + 1] + diagonal)
            distances[index] = best
    for y in range(width - 1, -1, -1):
        for x in range(width - 1, -1, -1):
            index = y * width + x
            best = distances[index]
            if x < width - 1:
                best = min(best, distances[index + 1] + 1.0)
            if y < width - 1:
                best = min(best, distances[index + width] + 1.0)
                if x < width - 1:
                    best = min(best, distances[index + width + 1] + diagonal)
                if x > 0:
                    best = min(best, distances[index + width - 1] + diagonal)
            distances[index] = best
    return margin, width, texel_cm, distances


def care_destinations(
    source: production.SourceDocument,
    index: town_index.TownIndex,
    building_cells: set[tuple[int, int]],
) -> dict[tuple[int, int], tuple[tuple[int, int, float], ...]]:
    """The town destinations that keep ground, as (absolute x, y in cm, town weight) keyed by
    their global 24 m cell: outdoor rows on the terrain of a complete source block, weighted by
    the town roads' band from the nearest building cell (and left out where that is zero)."""
    cell = production.CELL_CENTIMETERS
    reach = -(-TOWN_ROAD_TOWN_OUTER_CM // cell) + 1
    result: dict[tuple[int, int], list[tuple[int, int, float]]] = {}
    for word, rows in index.blocks.items():
        block = source.blocks.get(word)
        if block is None or block.flags:
            continue
        for row in rows:
            if not row.outdoor or not (0 <= row.x_cm < BLOCK_CM and 0 <= row.y_cm < BLOCK_CM):
                continue
            if abs(row.z_cm - production._position_height(block, row.x_cm, row.y_cm)) > TOWN_DESTINATION_ELEVATED_CM:
                continue
            x, y = (word >> 8) * BLOCK_CM + row.x_cm, (word & 0xFF) * BLOCK_CM + row.y_cm
            home = (x // cell, y // cell)
            nearest = min((
                _rect_distance((cx * cell, cy * cell, (cx + 1) * cell, (cy + 1) * cell), x, y)
                for cx in range(home[0] - reach, home[0] + reach + 1)
                for cy in range(home[1] - reach, home[1] + reach + 1)
                if (cx, cy) in building_cells), default=math.inf)
            weight = 1.0 - _smoothstep(TOWN_ROAD_TOWN_INNER_CM, TOWN_ROAD_TOWN_OUTER_CM, nearest)
            if weight > 0.0:
                result.setdefault(home, []).append((x, y, weight))
    return {key: tuple(sorted(value)) for key, value in result.items()}


def _parent_admitted(
    block: production.SourceBlock,
    building_cells: set[tuple[int, int]],
    destinations: dict[tuple[int, int], tuple[tuple[int, int, float], ...]] | None = None,
) -> ParentAdmission:
    """``building_cells`` are the undilated global 24 m cells that hold a building and
    ``destinations`` the care_destinations() of the world (none by default)."""
    grid = production.GRID_SIDE
    cell = production.CELL_CENTIMETERS
    if block.flags:
        return ParentAdmission(block.word, (False,) * (grid * grid), ((),) * (grid * grid), (),
                               complete=False)
    # Only structural/interaction keepouts remain coarse. Terrain blends, road,
    # water/bank, obsidian and scenery are evaluated at the candidate below.
    block_x = (block.word >> 8) * grid
    block_y = (block.word & 0xff) * grid
    reach = -(-_TOWN_REACH_CM // cell) + 1
    buildings = tuple(
        (x * cell, y * cell, (x + 1) * cell, (y + 1) * cell)
        for x in range(block_x - reach, block_x + grid + reach)
        for y in range(block_y - reach, block_y + grid + reach)
        if (x, y) in building_cells
    )
    destination_reach = -(-_DESTINATION_REACH_CM // cell) + 1
    points = tuple(
        point
        for x in range(block_x - destination_reach, block_x + grid + destination_reach)
        for y in range(block_y - destination_reach, block_y + grid + destination_reach)
        for point in (destinations or {}).get((x, y), ())
    )
    cells, near, near_points = [], [], []
    for y in range(grid):
        for x in range(grid):
            rect = ((block_x + x) * cell, (block_y + y) * cell, (block_x + x + 1) * cell, (block_y + y + 1) * cell)
            near.append(tuple(b for b in buildings if _rects_apart(rect, b) < _TOWN_REACH_CM))
            near_points.append(tuple(p for p in points if _rect_distance(rect, p[0], p[1]) < _DESTINATION_REACH_CM))
            cells.append((block_x + x, block_y + y) not in building_cells)
    return ParentAdmission(block.word, tuple(cells), tuple(near), buildings,
                           near_destinations=tuple(near_points), destinations=points)


def _fine_terrain_admitted(
    sample: tuple[int, int, int, int], volcanic_context=lambda: False,
) -> bool:
    """``volcanic_context`` is asked only when a contextual type contributes, so a block with
    no SemiBarrenRock never pays for (or needs) its landblock scan."""
    primary, secondary, blend, _road = sample
    # A zero-weight secondary is not evidence of mixed terrain. Conversely, an
    # unsupported contributing surface rejects just this texel, never its 24m cell.
    for terrain_type, weight in ((primary, 255 - blend), (secondary, blend)):
        if weight == 0 or terrain_type in FINE_TERRAIN_TYPES:
            continue
        if terrain_type in CONTEXTUAL_FINE_TERRAIN_TYPES and not volcanic_context():
            continue
        return False
    return True


_WORKER_CONTROL: production.TerrainControl | None = None
_WORKER_FIELDS: ground_fields.Fields | None = None

_CANDIDATE_DOMAIN = "MattekarTemperateCoverageCandidateV1"


@functools.lru_cache(maxsize=None)
def _candidate_seed_prefix():
    """contracts._domain_hash's hasher for a candidate seed, fed all but the candidate's own
    part: copying it per candidate hashes exactly the same bytes."""
    source = production.EXPECTED_SOURCE
    return hashlib.sha256(
        _CANDIDATE_DOMAIN.encode("ascii") + b"\0" + struct.pack("<I", len(source)) + source
        + struct.pack("<I", struct.calcsize("<IHH")))


def _candidate_seed(word: int, fine_x: int, fine_y: int) -> bytes:
    hasher = _candidate_seed_prefix().copy()
    hasher.update(struct.pack("<IHH", word, fine_x, fine_y))
    return hasher.digest()


@functools.lru_cache(maxsize=None)
def _candidate_texel_span(resolution: int) -> tuple[int, int]:
    """The lowest and highest terrain-control texel any jittered candidate of a block samples."""
    fine_cell_cm = production.GRID_SIDE * production.CELL_CENTIMETERS // GRID_SIDE
    block_cm = production.GRID_SIDE * production.CELL_CENTIMETERS
    jitter = production.TEMPERATE_COVERAGE_JITTER_MAX_CM
    lowest = fine_cell_cm // 2 - jitter
    highest = (GRID_SIDE - 1) * fine_cell_cm + fine_cell_cm // 2 + jitter
    return lowest * resolution // block_cm, highest * resolution // block_cm


def _no_candidate_terrain(control: production.TerrainControl, word: int) -> bool:
    """Whether the fine terrain test rejects every candidate of the block whatever the
    volcanic context (it admits a superset without the context): every texel a candidate can
    sample lies in the block, and no texel of the block holds admitted terrain. Such a block
    (open water, unsupported ground) places nothing, and each of its candidates counts as a
    profile rejection, so the candidate loop can be skipped without changing a byte."""
    lowest, highest = _candidate_texel_span(control.resolution)
    if lowest < 0 or highest >= control.resolution:
        return False
    index_plane, weight_plane = control.decode(word)
    kinds = set(zip(index_plane[0::2], index_plane[1::2], weight_plane[0::2]))
    return not any(_fine_terrain_admitted((primary, secondary, blend, 0), lambda: False)
                   for primary, secondary, blend in kinds)


def density_threshold(density: float) -> float:
    """The coverage noise threshold at a field density: DENSITY_THRESHOLD exactly at the
    neutral 1, rising to admit nothing at 0 and falling to admit every candidate at 1.25. The
    noise can saturate at exactly 1.0, so zero density is an explicit cutoff."""
    if density == 1.0:
        return DENSITY_THRESHOLD
    if density <= 0.0:
        return math.inf
    return 1.0 - (1.0 - DENSITY_THRESHOLD) * density


def _surface_frames(block: production.SourceBlock) -> bytes:
    """Row-major cell split bits followed by two signed pitch/roll pairs per cell.

    Storing the 128 triangle frames avoids four additional bytes per placement.
    Runtime selects the same triangle as the baked exact-height sample.
    """
    splits = 0
    frames = bytearray()
    edge = production.CELL_CENTIMETERS
    for y in range(production.GRID_SIDE):
        for x in range(production.GRID_SIDE):
            split = production._terrain_split(block.word, x, y)
            splits |= int(split) << (y * production.GRID_SIDE + x)
            samples = ((1, 1), (edge - 1, edge - 1)) if split else (
                (edge - 1, 1), (1, edge - 1),
            )
            for local_x, local_y in samples:
                gradient = production._terrain_gradient(
                    block, x * edge + local_x, y * edge + local_y,
                )
                frames.extend(struct.pack("<hh", *production._surface_orientation(*gradient)))
    return splits.to_bytes(SPLIT_BYTES, "little") + frames


# A tier bake worker's committed memory with headroom (the terrain control, the fields and its
# bounded caches: a coverage bake at 31 workers committed about 29 GiB, #7956), and what the
# parent and the rest of the machine keep while the workers run.
WORKER_MEMORY_BYTES = 1 << 30
RESERVED_MEMORY_BYTES = 4 << 30


def default_worker_count() -> int:
    """Both world tier bakes are CPU-bound in their workers (~0.1-0.2 s per landblock), so they
    use every hardware thread but the one the parent needs to stream results to disk, and no
    more workers than the available memory holds past RESERVED_MEMORY_BYTES (at least one)."""
    return max(1, min(full_worker_count(), worker_room()))


def full_worker_count() -> int:
    """The workers a tier bake runs when memory does not limit it."""
    return max(1, (os.cpu_count() or 2) - 1)


def worker_room() -> int:
    """How many more workers the memory available now holds past RESERVED_MEMORY_BYTES; zero
    when there is no room."""
    available = available_memory_bytes()
    if available is None:
        return full_worker_count()
    return max(0, (available - RESERVED_MEMORY_BYTES) // WORKER_MEMORY_BYTES)


def available_memory_bytes() -> int | None:
    """The physical memory available now, or None where it cannot be read."""
    if sys.platform == "win32":
        import ctypes

        class MemoryStatus(ctypes.Structure):
            _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong)] + [
                (name, ctypes.c_ulonglong) for name in (
                    "ullTotalPhys", "ullAvailPhys", "ullTotalPageFile", "ullAvailPageFile",
                    "ullTotalVirtual", "ullAvailVirtual", "ullAvailExtendedVirtual")]

        status = MemoryStatus(dwLength=ctypes.sizeof(MemoryStatus))
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            return None
        return int(status.ullAvailPhys)
    try:
        return os.sysconf("SC_AVPHYS_PAGES") * os.sysconf("SC_PAGE_SIZE")
    except (AttributeError, OSError, ValueError):
        return None


def block_pool(inputs: "_Inputs", workers: int, initializer) -> concurrent.futures.ProcessPoolExecutor:
    """A process pool whose workers load the terrain control and fields once. A tier bake keeps
    one for every chunk: a pool started per chunk paid 225 worker start-ups (about 0.7 s for 31
    workers each), with every worker idle while they ran. Workers keep only pure caches between
    blocks, so a block's result is the same in a shared pool as in a fresh one."""
    from tools.biome import pool_lifeline
    return pool_lifeline.pool(workers, initializer,
                              (str(inputs.control_path.resolve()), inputs.fields_bytes))


def _worker_init(control_path: str, fields_bytes: bytes = b"") -> None:
    global _WORKER_CONTROL, _WORKER_FIELDS
    _WORKER_CONTROL = production.read_terrain_control(Path(control_path))
    _WORKER_FIELDS = ground_fields.Fields(fields_bytes) if fields_bytes else None


def _build_block(
    task: tuple[int, production.SourceBlock, "ParentAdmission", int],
) -> tuple[int, int, bytes, bytes, int, int, int, int, bytes]:
    word, block, parent_admitted, scenery_mask = task
    control = _WORKER_CONTROL
    if control is None:
        _fail("compact coverage worker lacks terrain control")
    mask = 0
    heights: list[int] = []
    candidates = GRID_SIDE * GRID_SIDE
    profile_rejected = 0
    scenery_rejected = 0
    control_rejected = 0
    fine_cell_cm = production.GRID_SIDE * production.CELL_CENTIMETERS // GRID_SIDE
    subcells_per_parent = GRID_SIDE // production.GRID_SIDE
    if _no_candidate_terrain(control, word):
        return (word, 0, bytes(MASK_BYTES), b"", candidates, 0, candidates, 0, _surface_frames(block))
    side = control.resolution
    index_plane, weight_plane = control.decode(word)
    fields = _WORKER_FIELDS if _WORKER_FIELDS and _WORKER_FIELDS.stores_any(word, FIELD_CHANNELS) else None
    parent_admitted = parent_admitted.steered(fields).tended(control)
    # The grass opens around a region's forest accents: the same colonies the family tier
    # plants, from the same fields, keepout and footprint mask.
    from tools.biome import family_dressing_compositions_v1 as compositions
    _accents, clearings, _candidates = compositions.forest_accent_rows(
        block, parent_admitted, scenery_mask, control, fields)
    for fine_y in range(GRID_SIDE):
        for fine_x in range(GRID_SIDE):
            candidate = fine_y * GRID_SIDE + fine_x
            parent_x = fine_x // subcells_per_parent
            parent_y = fine_y // subcells_per_parent
            if not parent_admitted[parent_y * production.GRID_SIDE + parent_x]:
                profile_rejected += 1
                continue
            seed = _candidate_seed(word, fine_x, fine_y)
            jitter_span = production.TEMPERATE_COVERAGE_JITTER_MAX_CM * 2 + 1
            jitter_x = (
                int.from_bytes(seed[0:2], "little") * jitter_span // 65536
                - production.TEMPERATE_COVERAGE_JITTER_MAX_CM
            )
            jitter_y = (
                int.from_bytes(seed[2:4], "little") * jitter_span // 65536
                - production.TEMPERATE_COVERAGE_JITTER_MAX_CM
            )
            x_cm = fine_x * fine_cell_cm + fine_cell_cm // 2 + jitter_x
            y_cm = fine_y * fine_cell_cm + fine_cell_cm // 2 + jitter_y
            if not parent_admitted.admits(x_cm, y_cm, long_grass=True):
                profile_rejected += 1
                continue
            mask_x = min(GRID_SIDE - 1, max(0, x_cm // fine_cell_cm))
            mask_y = min(GRID_SIDE - 1, max(0, y_cm // fine_cell_cm))
            block_cm = production.GRID_SIDE * production.CELL_CENTIMETERS
            control_x = x_cm * control.resolution // block_cm
            control_y = y_cm * control.resolution // block_cm
            if 0 <= control_x < side and 0 <= control_y < side:
                # The block's own texel, read from its decoded planes as the sampler reads it.
                offset = (control_y * side + control_x) * 2
                sample = (index_plane[offset], index_plane[offset + 1],
                          weight_plane[offset], weight_plane[offset + 1])
            else:
                sample = production._temperate_control_sample(control, word, control_x, control_y)
            if not _fine_terrain_admitted(
                sample,
                lambda: family.volcanic_texel_context(control, word, control_x, control_y),
            ):
                profile_rejected += 1
                continue
            absolute_x_cm = (word >> 8) * production.GRID_SIDE * production.CELL_CENTIMETERS + x_cm
            absolute_y_cm = (word & 0xFF) * production.GRID_SIDE * production.CELL_CENTIMETERS + y_cm
            threshold = DENSITY_THRESHOLD if fields is None else density_threshold(
                fields.sample("coverage.density", absolute_x_cm, absolute_y_cm))
            if (
                production._temperate_coverage_noise(
                    absolute_x_cm, absolute_y_cm,
                ) < threshold
                or (clearings and corner_accents.in_clearing(x_cm, y_cm, clearings))
            ):
                control_rejected += 1
                continue
            if scenery_mask & (1 << (mask_y * GRID_SIDE + mask_x)):
                scenery_rejected += 1
                continue
            if production._temperate_coverage_masked(control, word, control_x, control_y):
                control_rejected += 1
                continue
            gradient_x, gradient_y = production._terrain_gradient(block, x_cm, y_cm)
            if (
                (gradient_x * gradient_x + gradient_y * gradient_y) * 65536 * 65536
                > MAXIMUM_SLOPE_Q16 * MAXIMUM_SLOPE_Q16
                * production.CELL_CENTIMETERS * production.CELL_CENTIMETERS
            ):
                control_rejected += 1
                continue
            mask |= 1 << candidate
            heights.append(production._position_height(block, x_cm, y_cm))
    if not heights:
        return (word, 0, mask.to_bytes(MASK_BYTES, "little"), b"", candidates, 0,
                profile_rejected, scenery_rejected + control_rejected, _surface_frames(block))
    base_z = min(heights)
    deltas = [height - base_z for height in heights]
    if min(deltas) < 0 or max(deltas) > 0xFFFF:
        _fail(f"compact coverage height range exceeds uint16 in 0x{word:04X}")
    height_bytes = struct.pack(f"<{len(deltas)}H", *deltas)
    return (
        word, base_z, mask.to_bytes(MASK_BYTES, "little"), height_bytes,
        candidates, len(heights), profile_rejected, scenery_rejected + control_rejected,
        _surface_frames(block),
    )


class _Inputs:
    """Source, footprint, and terrain-control inputs loaded once for one or many regions,
    with the whole-source classification masks and profiles computed once as well."""

    def __init__(self, source_path: Path, footprint_path: Path, control_path: Path,
                 required_centers: tuple[int, ...], region_directory: Path | None = None,
                 town_index_path: Path | None = None):
        self.source = production.read_source(
            source_path, expected_stream=None, required_centers=required_centers,
        )
        self.scenery = production.read_scenery_footprints(
            footprint_path, required_targets=required_centers,
        )
        self.control = production.read_terrain_control(control_path)
        self.control_path = control_path
        self.terrain_map, self.profiles, self.profile_identity = production.load_profiles(
            production.ROOT / production.PROFILE_PATH,
        )
        # Road/static/semantic cells are global scans over every source block; one pass
        # serves every chunk of a tier bake instead of 225 whole-world rescans.
        self.road_cells, self.static_cells, self.semantic_cells = (
            production.coarse_classification_cells(self.source, self.scenery.masks)
        )
        # The settlement keepout measures from the building cells themselves (ParentAdmission).
        self.building_cells = production._global_mask_cells(self.source, "building_mask", 0)
        # Town care also measures from the world town index's destinations (issue #2620); the
        # tier markers bind the index read here.
        self.town_index = town_index.load(town_index_path)
        self.care_destinations = care_destinations(self.source, self.town_index, self.building_cells)
        # ADR 0049: the ground-cover regions the bake reads, rasterized once for every chunk.
        self.fields = ground_fields.load(region_directory)
        # Workers rebuild the fields from these bytes; none means every channel is neutral.
        self.fields_bytes = self.fields.data if self.fields.blocks else b""


# The family dressing producer (family_dressing_v1) shares these inputs and masks.
Inputs = _Inputs


def load_tier_inputs(source_path: Path, footprint_path: Path, control_path: Path, *,
                     region_directory: Path | None = None, town_index_path: Path | None = None) -> Inputs:
    return Inputs(source_path, footprint_path, control_path, region_words(0x0000, WORLD_SIDE),
                  region_directory, town_index_path)


def build(
    source_path: Path,
    footprint_path: Path,
    control_path: Path,
    output: Path,
    *,
    origin_word: int,
    side: int = REGION_SIDE,
    workers: int | None = None,
    region_directory: Path | None = None,
) -> dict[str, object]:
    targets = region_words(origin_word, side)
    inputs = _Inputs(source_path, footprint_path, control_path, targets, region_directory)
    return _build_region(inputs, output, origin_word=origin_word, side=side, workers=workers)


def build_tier(
    source_path: Path,
    footprint_path: Path,
    control_path: Path,
    tier_directory: Path,
    *,
    chunk_side: int | None = None,
    workers: int | None = None,
    region_directory: Path | None = None,
    town_index_path: Path | None = None,
) -> dict[str, object]:
    """Bake the whole exterior world as the shipped Base tier: one chunk file per canonical
    `chunk_side` region tiling the 255x255 world, plus the tier version marker.

    Inputs are loaded once; each chunk is a complete ACBC v3 artifact named by its region
    (`biome_coverage_tier_v1.chunk_file_name`), so a recipe change re-ships only the chunks it
    touched. Foreign files in the directory are refused; stale chunk files from another chunk
    side are removed. The marker is written last, only after every chunk succeeded."""
    inputs = load_tier_inputs(source_path, footprint_path, control_path,
                              region_directory=region_directory, town_index_path=town_index_path)
    from tools.biome import tier_chunks_v1 as tier_chunks
    from tools.rendition import biome_coverage_tier_v1 as tier
    return tier_chunks.resumable_tier(write_tier, inputs, tier, tier_directory,
                                      chunk_side=chunk_side, workers=workers)


def write_tier(inputs: Inputs, tier_directory: Path, *, chunk_side: int | None = None,
               workers: int | None = None, reuse=None,
               placed=None, blocks=None) -> dict[str, object]:
    """`reuse`, `placed` and `blocks` are tier_chunks_v1.write_chunks's: a chunk whose inputs an earlier bake also read
    may be copied from it. The summary counts the chunks this bake built; its `chunk_keys`
    are what a later bake passes `reuse`."""
    from tools.biome import tier_chunks_v1 as tier_chunks
    from tools.rendition import biome_coverage_tier_v1 as tier

    chunk_side = chunk_side or tier.WORLD_CHUNK_SIDE
    started = time.perf_counter()
    tier_directory = Path(tier_directory)
    reports, keys, reused = tier_chunks.write_chunks(
        tier_chunks.Producer("coverage tier", tier, "biome_compact_coverage.acbc", _worker_init,
                             _build_region, region_tasks, chunk_recipe),
        inputs, tier_directory, chunk_side=chunk_side,
        pool_size=max(workers or default_worker_count(), 1), workers=workers, reuse=reuse,
        placed=placed, blocks=blocks)
    # Marker last: a directory without it is an incomplete bake and never stages.
    tier.write_version_marker(tier_directory, tier.VersionMarker(
        VERSION, RECIPE_REVISION, chunk_side, inputs.fields.tag(FIELD_CHANNELS),
        inputs.town_index.tag()))
    summary = {
        "schema": "mattekar.biome-coverage-tier-report.v1",
        "chunk_side": chunk_side,
        "chunk_count": len(keys),
        "chunk_keys": keys,
        "reused_chunks": len(reused),
        # The totals below cover the built chunks only; a reused chunk was measured when built.
        "built_chunks": len(reports),
        "accepted_placements": sum(r["accepted_placements"] for r in reports),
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


def chunk_digests(entries: bytes, payload_digest: bytes) -> tuple[bytes, bytes, bytes]:
    """Use the realized chunk as its provenance; the set manifest binds whole-world inputs."""
    basis = _sha(entries + payload_digest)
    return tuple(_sha(domain + basis) for domain in
                 (b"WorldSetChunkSourceV1\0", b"WorldSetChunkSceneryV1\0", b"WorldSetChunkTerrainV1\0"))


def region_tasks(inputs: "_Inputs", targets) -> tuple[list, frozenset[int]]:
    """The block tasks a region sends its workers, and the targets whose footprints failed."""
    source = inputs.source
    scenery = inputs.scenery
    if set(targets) - set(source.blocks):
        _fail("compact coverage source does not cover the region")
    fine_masks = scenery.fine_masks.get(GRID_SIDE)
    # Every target is either a complete footprint target or one the producer failed
    # closed; the latter bakes as an empty block below instead of failing the region.
    failed_words = frozenset(scenery.failed_words) & set(targets)
    if fine_masks is None or not set(targets) <= (set(fine_masks) | failed_words):
        _fail("compact coverage footprint artifact does not cover the region")
    tasks = [
        (word, source.blocks[word], _parent_admitted(
            source.blocks[word], inputs.building_cells, inputs.care_destinations,
        ), fine_masks[word])
        for word in targets if word not in failed_words
    ]
    return tasks, failed_words


def chunk_recipe(inputs: "_Inputs") -> bytes:
    """Everything a coverage chunk is built from besides its block tasks and terrain control:
    the format and recipe, the ground-cover fields, and the rules of the family dressing's forest
    accents, which open the grass. Not the whole dressing recipe: a change to its other kits
    leaves the coverage as it was (#10011)."""
    from tools.biome import family_dressing_v1 as dressing
    return _canonical({
        "format": FORMAT_REVISION, "version": VERSION, "recipe": RECIPE_REVISION,
        "grid": GRID_SIDE, "fields": _sha(inputs.fields_bytes).hex(),
        "forest_accents": dressing.forest_accent_recipe(),
    })


def stored_rows(data: bytes) -> dict[int, tuple]:
    """The rows _build_block returned for the complete, intact blocks of a chunk file. The rejection
    counts, which only the bake report used, are not stored and read as zero."""
    header = HEADER.unpack_from(data)
    count, payload_offset = header[7], header[10]
    rows = {}
    for index in range(count):
        word, base_z, accepted, mask_offset, height_offset, height_bytes, digest, flags, _ = ENTRY.unpack_from(
            data, HEADER.size + index * ENTRY.size)
        payload = data[payload_offset + mask_offset:payload_offset + height_offset + height_bytes]
        if flags == ENTRY_FLAG_COMPLETE and _sha(struct.pack("<IiI", word, base_z, accepted) + payload) == digest:
            frames_end = height_offset - mask_offset
            rows[word] = (word, base_z, payload[:MASK_BYTES], payload[frames_end:], GRID_SIDE * GRID_SIDE,
                          accepted, 0, 0, payload[MASK_BYTES:frames_end])
    return rows


def _build_region(
    inputs: "_Inputs",
    output: Path,
    *,
    origin_word: int,
    side: int,
    workers: int | None,
    write_report: bool = True,
    pool: tuple[concurrent.futures.ProcessPoolExecutor, int] | None = None,
    tier_chunk: bool = False,
    earlier_rows: dict[int, tuple] | None = None,
) -> dict[str, object]:
    """`pool` is a shared (executor, size) from block_pool; without one the region starts its own."""
    from tools.biome import tier_chunks_v1 as tier_chunks
    started = time.perf_counter()
    targets = region_words(origin_word, side)
    source = inputs.source
    scenery = inputs.scenery
    profile_identity = getattr(inputs, "profile_identity", bytes(32))
    tasks, failed_words = region_tasks(inputs, targets)
    worker_count = pool[1] if pool else min(max(workers or default_worker_count(), 1), max(len(tasks), 1))

    def rows():
        """Every target in ascending word order: worker results merged with the
        incomplete rows for failed footprint targets, without collecting the region."""
        failed_iter = iter(sorted(failed_words))
        next_failed = next(failed_iter, None)

        def incomplete_row(word):
            return (word, 0, bytes(MASK_BYTES), b"", GRID_SIDE * GRID_SIDE, 0, 0, 0,
                    _surface_frames(source.blocks[word]), ENTRY_FLAG_INCOMPLETE)

        if tasks:
            # Bounded submission: executor.map would submit every task up front and keep
            # finished payloads queued in input order, so a slow early block could hold
            # much of a world artifact in memory. A small window of in-flight futures,
            # consumed strictly in task order, keeps residency at a few blocks per worker.
            window = max(worker_count * 4, 1)
            with (contextlib.nullcontext(pool[0]) if pool
                  else block_pool(inputs, worker_count, _worker_init)) as executor:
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
    artifact_path = output / "biome_compact_coverage.acbc"
    payload_temporary = artifact_path.with_suffix(".payload.tmp")
    entries: list[bytes] = []
    payload_bytes = 0
    payload_hasher = hashlib.sha256()
    total_candidates = 0
    total_accepted = 0
    profile_rejected = 0
    masked_rejected = 0
    height_bytes_total = 0
    with payload_temporary.open("wb") as payload_file:
        for word, base_z, mask_bytes, height_bytes, candidates, accepted, profile_skip, masked_skip, frames, flags in rows():
            block_payload = mask_bytes + frames + height_bytes
            mask_offset = payload_bytes
            height_offset = mask_offset + len(mask_bytes) + len(frames)
            block_hash = _sha(struct.pack("<IiI", word, base_z, accepted) + block_payload)
            entries.append(ENTRY.pack(
                word, base_z, accepted, mask_offset, height_offset, len(height_bytes),
                block_hash, flags, 0,
            ))
            payload_file.write(block_payload)
            payload_hasher.update(block_payload)
            payload_bytes += len(block_payload)
            total_candidates += candidates
            total_accepted += accepted
            profile_rejected += profile_skip
            masked_rejected += masked_skip
            height_bytes_total += len(height_bytes)
    if len(entries) != len(targets):
        payload_temporary.unlink(missing_ok=True)
        _fail("compact coverage did not produce every target")
    entry_bytes = b"".join(entries)
    payload_offset = HEADER.size + len(entry_bytes)
    payload_hash = payload_hasher.digest()
    source_hash, scenery_hash, terrain_hash = (
        chunk_digests(entry_bytes, payload_hash) if tier_chunk else
        (source.data_sha256, scenery.report_sha256, inputs.control.identity))
    artifact_identity = _sha(
        b"MattekarBiomeCompactCoverageArtifactV1\0"
        + source_hash + scenery_hash + terrain_hash
        + _sha(FORMAT_REVISION.encode("ascii")),
    )
    file_bytes = payload_offset + payload_bytes
    if file_bytes > MAX_RAW_FILE_BYTES:
        payload_temporary.unlink(missing_ok=True)
        _fail("compact coverage artifact exceeds the raw-byte limit")
    header = HEADER.pack(
        MAGIC, VERSION, HEADER.size, file_bytes, origin_word, side, GRID_SIDE,
        len(entries), RECIPE_REVISION, ENTRY.size,
        payload_offset, source_hash, scenery_hash, terrain_hash, payload_hash,
    )
    temporary = artifact_path.with_suffix(".tmp")
    artifact_hasher = hashlib.sha256()
    with temporary.open("wb") as artifact_file, payload_temporary.open("rb") as payload_file:
        for chunk in (header, entry_bytes):
            artifact_file.write(chunk)
            artifact_hasher.update(chunk)
        while block := payload_file.read(8 * 1024 * 1024):
            artifact_file.write(block)
            artifact_hasher.update(block)
    payload_temporary.unlink()
    if temporary.stat().st_size != file_bytes:
        temporary.unlink()
        _fail("compact coverage file length is inconsistent")
    temporary.replace(artifact_path)
    # Compressed-size probes run over the complete artifact as one stream. zlib always;
    # xz only while the artifact is small enough for it to be a cheap measurement.
    zlib_bytes = _streamed_compressed_size(artifact_path, zlib.compressobj(6))
    # A tier chunk skips the xz probe: at a few seconds a chunk it was a large share of a world
    # bake's serial time, and the 4 GB limit cannot bind a chunk of a few megabytes.
    lzma_bytes = (
        _streamed_compressed_size(artifact_path, lzma.LZMACompressor(preset=6))
        if file_bytes <= XZ_PROBE_LIMIT_BYTES and not tier_chunk else None
    )
    if max(zlib_bytes, lzma_bytes or 0) > MAX_COMPRESSED_FILE_BYTES:
        _fail("compact coverage artifact exceeds the compressed download limit")
    elapsed = time.perf_counter() - started
    report: dict[str, object] = {
        "accepted_placements": total_accepted,
        "artifact_identity_sha256": artifact_identity.hex(),
        "artifact_sha256": artifact_hasher.hexdigest(),
        "block_count": len(entries),
        "candidate_count": total_candidates,
        "footprint_failed_blocks": [f"0x{word:04X}" for word in sorted(failed_words)],
        "format_revision": FORMAT_REVISION,
        "generation_seconds": round(elapsed, 6),
        "grid_side": GRID_SIDE,
        "hard_compressed_budget_bytes": MAX_COMPRESSED_FILE_BYTES,
        "hard_raw_budget_bytes": MAX_RAW_FILE_BYTES,
        "height_bytes": height_bytes_total,
        "mask_bytes": MASK_BYTES * len(entries),
        "surface_frame_bytes": SURFACE_FRAME_BYTES * len(entries),
        "masked_or_sparse_rejected": masked_rejected,
        "origin_landblock": f"0x{origin_word:04X}",
        "profile_identity_sha256": profile_identity.hex(),
        "profile_rejected": profile_rejected,
        "raw_bytes": file_bytes,
        "region_side": side,
        "schema": "mattekar.biome-compact-coverage-report.v1",
        "source_stream_sha256": source_hash.hex(),
        "workers": worker_count,
        "xz_bytes": lzma_bytes,
        "zlib_6_bytes": zlib_bytes,
    }
    report["report_identity_sha256"] = _sha(_canonical(report)).hex()
    if write_report:
        report_path = output / "biome_compact_coverage_report_v1.json"
        report_path.write_bytes(_canonical(report))
        print(json.dumps(report, indent=2, sort_keys=True))
    return report


def parse(path: Path) -> tuple[dict[str, object], tuple[tuple[int, int, int, bytes, tuple[int, ...], bytes, int], ...]]:
    """Whole-artifact strict parse for tools and tests; block tuples end with the status flag."""
    data = path.read_bytes()
    if len(data) < HEADER.size:
        _fail("ACBC is truncated")
    values = HEADER.unpack_from(data)
    (
        magic, version, header_bytes, file_bytes, origin_word, side, grid_side,
        block_count, recipe_revision, entry_bytes, payload_offset,
        source_hash, scenery_hash, terrain_hash, payload_hash,
    ) = values
    if (
        magic != MAGIC or version != VERSION or header_bytes != HEADER.size
        or file_bytes != len(data) or file_bytes > MAX_RAW_FILE_BYTES
        or side <= 0 or side > WORLD_SIDE or origin_word > 0xFEFE
        or (origin_word >> 8) + side > WORLD_SIDE or (origin_word & 0xFF) + side > WORLD_SIDE
        or grid_side != GRID_SIDE
        or block_count != side * side
        or recipe_revision != RECIPE_REVISION
        or entry_bytes != ENTRY.size
        or source_hash == bytes(32) or scenery_hash == bytes(32) or terrain_hash == bytes(32)
        or payload_offset != HEADER.size + block_count * ENTRY.size
        or _sha(data[payload_offset:]) != payload_hash
    ):
        _fail("ACBC header or payload identity is invalid")
    blocks = []
    previous_word = -1
    expected_mask_offset = 0
    for index in range(block_count):
        offset = HEADER.size + index * ENTRY.size
        word, base_z, accepted, mask_offset, height_offset, height_bytes, block_hash, flags, reserved = ENTRY.unpack_from(data, offset)
        if (
            word <= previous_word or word > 0xFEFE
            or not (origin_word >> 8) <= (word >> 8) < (origin_word >> 8) + side
            or not (origin_word & 0xFF) <= (word & 0xFF) < (origin_word & 0xFF) + side
            or flags not in ENTRY_FLAGS or reserved
            or (flags == ENTRY_FLAG_INCOMPLETE and (accepted or int.from_bytes(
                data[payload_offset + mask_offset:payload_offset + mask_offset + MASK_BYTES],
                "little")))
            or mask_offset != expected_mask_offset
            or mask_offset + MASK_BYTES > len(data) - payload_offset
            or height_offset != mask_offset + MASK_BYTES + SURFACE_FRAME_BYTES
            or height_bytes != accepted * 2
            or height_offset + height_bytes > len(data) - payload_offset
        ):
            _fail("ACBC block directory is noncanonical")
        previous_word = word
        mask = data[payload_offset + mask_offset:payload_offset + mask_offset + MASK_BYTES]
        frames = data[payload_offset + mask_offset + MASK_BYTES:payload_offset + height_offset]
        heights_raw = data[payload_offset + height_offset:payload_offset + height_offset + height_bytes]
        if int.from_bytes(mask, "little").bit_count() != accepted:
            _fail("ACBC admission mask count is invalid")
        if _sha(struct.pack("<IiI", word, base_z, accepted) + mask + frames + heights_raw) != block_hash:
            _fail("ACBC block digest is invalid")
        heights = struct.unpack(f"<{accepted}H", heights_raw) if accepted else ()
        blocks.append((word, base_z, accepted, mask, heights, frames, flags))
        expected_mask_offset = height_offset + height_bytes
    if payload_offset + expected_mask_offset != len(data):
        _fail("ACBC payload has trailing bytes")
    metadata = {
        "origin_word": origin_word,
        "side": side,
        "source_sha256": source_hash.hex(),
        "scenery_sha256": scenery_hash.hex(),
        "terrain_sha256": terrain_hash.hex(),
    }
    return metadata, tuple(blocks)


def _main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("footprints", type=Path)
    parser.add_argument("terrain_control", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--origin", type=lambda value: int(value, 0), default=0xA0A0)
    parser.add_argument("--side", type=int, default=REGION_SIDE)
    parser.add_argument("--all", action="store_true",
                        help="bake every exterior landblock as ONE artifact (origin 0x0000, side 255)")
    parser.add_argument("--tier", action="store_true",
                        help="bake the whole world as the shipped Base tier of chunk files into "
                             "OUTPUT (the BiomeCoverage directory), plus its version marker")
    parser.add_argument("--chunk-side", type=int, default=None,
                        help="chunk side for --tier (default: the tier's world chunk side)")
    parser.add_argument("--workers", type=int)
    parser.add_argument("--ground-cover-regions", type=Path, default=None,
                        help="ground-cover region directory (default: tools/biome/data/ground_cover)")
    args = parser.parse_args()
    if args.tier:
        build_tier(
            args.source, args.footprints, args.terrain_control, args.output,
            chunk_side=args.chunk_side, workers=args.workers,
            region_directory=args.ground_cover_regions,
        )
        return 0
    origin, side = (0x0000, WORLD_SIDE) if args.all else (args.origin, args.side)
    build(
        args.source, args.footprints, args.terrain_control, args.output,
        origin_word=origin, side=side, workers=args.workers,
        region_directory=args.ground_cover_regions,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
