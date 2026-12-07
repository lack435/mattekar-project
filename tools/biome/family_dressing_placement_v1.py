"""Shared placement admission, surface fitting and spacing for the family baker."""
from __future__ import annotations

import math

from tools.biome import (
    compact_coverage_v1 as compact,
    family_v1 as family,
    production_v1 as production,
)
from tools.biome.family_dressing_format_v1 import (
    ALIGN_SURFACE,
    BLOCK_CM,
    LATTICE_SIDE,
    SCALE_UNIT,
    _fail,
)
from tools.biome.family_dressing_kits_v1 import (
    CLEARANCE_RADIUS_CM,
    Kit,
    MEADOW_BASE_RADII_CM,
    MEADOW_FIELD_SCALE,
    MEADOW_HILL_SLOPE_Q16,
    MEADOW_RADII_CM,
    MEADOW_TUFT_RADIUS_CM,
    SCENERY_MASK_SIDE,
    SPECIES,
    SPECIES_INDEX,
    TEMPERATE_SLOPE_MAX_Q16,
    VOLCANIC_WALL_TERRAIN_TYPES,
    _RESERVE_BUCKET_CM,
)


def _position_is_safe(
    block: production.SourceBlock, parent_admitted: compact.ParentAdmission, fine_mask: int,
    x_cm: int, y_cm: int,
) -> bool:
    """The Local fine-Micro safety rule with the family producer's parent predicate: every
    24 m parent the clearance disc touches is free of interaction keepouts and source
    statics, and no fine scenery cell inside the disc is occupied."""
    radius = CLEARANCE_RADIUS_CM
    if not radius <= x_cm <= BLOCK_CM - radius or not radius <= y_cm <= BLOCK_CM - radius:
        return False
    if not parent_admitted.admits(x_cm, y_cm):
        return False
    cell = production.CELL_CENTIMETERS
    grid = production.GRID_SIDE
    for parent_y in range(max(0, (y_cm - radius) // cell), min(grid - 1, (y_cm + radius) // cell) + 1):
        for parent_x in range(max(0, (x_cm - radius) // cell), min(grid - 1, (x_cm + radius) // cell) + 1):
            if not production._circle_intersects_cell(x_cm, y_cm, radius, parent_x, parent_y, cell):
                continue
            index = parent_y * grid + parent_x
            if not parent_admitted[index] or block.static_mask & (1 << index):
                return False
    fine_cell = BLOCK_CM // LATTICE_SIDE
    for fine_y in range(max(0, (y_cm - radius) // fine_cell), min(LATTICE_SIDE - 1, (y_cm + radius) // fine_cell) + 1):
        for fine_x in range(max(0, (x_cm - radius) // fine_cell), min(LATTICE_SIDE - 1, (x_cm + radius) // fine_cell) + 1):
            if fine_mask & (1 << (fine_y * LATTICE_SIDE + fine_x)) and production._circle_intersects_cell(
                x_cm, y_cm, radius, fine_x, fine_y, fine_cell,
            ):
                return False
    return True

def _admitted(seed_byte: int, kit: Kit, sample: family.FamilySample, density: float = 1.0) -> bool:
    """Density is an INTERPOLATED_PARAMETERS member: the kit's pure-texel share fades to zero
    by the secondary family's weight (the secondary family runs no kit of this family). A
    ground-cover `density` field scales the share, saturating at every candidate (ADR 0049)."""
    return seed_byte < family.interpolate(min(256.0, float(kit.density) * density), 0.0, sample)

def _scale_code(value: float) -> int:
    code = round(value * SCALE_UNIT)
    if not 1 <= code <= 0xFFFF:
        _fail("family dressing scale is outside the stored range")
    return code

def _meadow_field(word: int, x_cm: int, y_cm: int, offset: tuple[int, int]) -> float:
    """World-absolute cluster noise in [0, 1], continuous across landblock borders."""
    absolute_x = ((word >> 8) * BLOCK_CM + x_cm) * MEADOW_FIELD_SCALE + offset[0]
    absolute_y = ((word & 0xFF) * BLOCK_CM + y_cm) * MEADOW_FIELD_SCALE + offset[1]
    return min(1.0, max(0.0, production._temperate_coverage_noise(absolute_x, absolute_y)))

def _footprints_clear(scenery_mask: int, x_cm: int, y_cm: int, radius: int) -> bool:
    """No occupied 150 cm scenery footprint cell under the disc."""
    mask_cell = BLOCK_CM // SCENERY_MASK_SIDE
    for mask_y in range(max(0, (y_cm - radius) // mask_cell), min(SCENERY_MASK_SIDE - 1, (y_cm + radius) // mask_cell) + 1):
        for mask_x in range(max(0, (x_cm - radius) // mask_cell), min(SCENERY_MASK_SIDE - 1, (x_cm + radius) // mask_cell) + 1):
            if scenery_mask & (1 << (mask_y * SCENERY_MASK_SIDE + mask_x)) and production._circle_intersects_cell(
                x_cm, y_cm, radius, mask_x, mask_y, mask_cell,
            ):
                return False
    return True

def _paved_coverage(block, control, x_cm: int, y_cm: int) -> float:
    """Road coverage at a block-local point, filtered as the runtime paving reads it
    (AcRoadPaving::FNeighborhood::Coverage): the mean of four bilinear taps half a texel apart."""
    side = control.resolution

    def road(texel_x: int, texel_y: int) -> float:
        # A tap past the world's edge reads the block's own edge texel, as RoadTexel clamps.
        block_x, block_y = (block.word >> 8) + texel_x // side, (block.word & 0xFF) + texel_y // side
        if not (0 <= block_x <= 0xFE and 0 <= block_y <= 0xFE):
            texel_x, texel_y = min(max(texel_x, 0), side - 1), min(max(texel_y, 0), side - 1)
        return production._temperate_control_sample(control, block.word, texel_x, texel_y)[3] / 255.0

    def bilinear(px: float, py: float) -> float:
        gx, gy = px / BLOCK_CM * side - 0.5, py / BLOCK_CM * side - 0.5
        ix, iy = math.floor(gx), math.floor(gy)
        fx, fy = gx - ix, gy - iy
        lower = road(ix, iy) + (road(ix + 1, iy) - road(ix, iy)) * fx
        upper = road(ix, iy + 1) + (road(ix + 1, iy + 1) - road(ix, iy + 1)) * fx
        return lower + (upper - lower) * fy

    half = BLOCK_CM * 0.5 / side
    return sum(bilinear(x_cm + dx, y_cm + dy) for dx in (-half, half) for dy in (-half, half)) / 4

def _meadow_ground(block, control, x_cm: int, y_cm: int) -> tuple[bool, bool]:
    """(admitted, hillside): off the road feather and water-bank band, under the slope ceiling;
    hillside above MEADOW_HILL_SLOPE_Q16."""
    control_x = x_cm * control.resolution // BLOCK_CM
    control_y = y_cm * control.resolution // BLOCK_CM
    if (
        production._coverage_road_masked(control, block.word, control_x, control_y)
        or production._coverage_water_bank_masked(control, block.word, control_x, control_y)
    ):
        return False, False
    rise_x, rise_y = production._terrain_gradient(block, x_cm, y_cm)
    rise = (rise_x * rise_x + rise_y * rise_y) * 65536 * 65536
    run = production.CELL_CENTIMETERS * production.CELL_CENTIMETERS
    if rise > TEMPERATE_SLOPE_MAX_Q16 * TEMPERATE_SLOPE_MAX_Q16 * run:
        return False, False
    return True, rise > MEADOW_HILL_SLOPE_Q16 * MEADOW_HILL_SLOPE_Q16 * run

def _meadow_radius_cm(species: str) -> int:
    return MEADOW_RADII_CM.get(species, MEADOW_TUFT_RADIUS_CM)

def _meadow_root_z(neighbours, block, species: str, x_cm: int, y_cm: int, scale: float) -> int:
    """The terrain height at the root, sunk by the largest gap between the plant's plane and the
    AC terrain under its base disc (MEADOW_BASE_RADII_CM; issue #2707), in whole centimetres so
    the heights' own rounding never sinks a mat on a plain slope. A sample past the loaded
    neighbourhood (the world's edge) leaves the root on the terrain."""
    z_cm = production._position_height(block, x_cm, y_cm)
    rise_x, rise_y = (production._terrain_gradient(block, x_cm, y_cm)
                      if SPECIES[SPECIES_INDEX[species]].alignment == ALIGN_SURFACE else (0, 0))
    gap = production._footprint_maximum_gap_numerator(
        neighbours, block.word, x_cm, y_cm, math.ceil(MEADOW_BASE_RADII_CM[species] * scale), rise_x, rise_y)
    return z_cm - (gap or 0) // production.CELL_CENTIMETERS

class _Reserved:
    """Footprint discs already on the ground, bucketed so a candidate compares against its
    neighbourhood rather than every accepted row (the corner's greedy spacing, made linear)."""

    def __init__(self) -> None:
        self._buckets: dict[tuple[int, int], list[tuple[int, int, int]]] = {}

    def add(self, x_cm: int, y_cm: int, radius_cm: int) -> None:
        self._buckets.setdefault((x_cm // _RESERVE_BUCKET_CM, y_cm // _RESERVE_BUCKET_CM), []).append(
            (x_cm, y_cm, radius_cm),
        )

    def overlaps(self, x_cm: int, y_cm: int, radius_cm: int) -> bool:
        bucket_x, bucket_y = x_cm // _RESERVE_BUCKET_CM, y_cm // _RESERVE_BUCKET_CM
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for other_x, other_y, other_radius in self._buckets.get((bucket_x + dx, bucket_y + dy), ()):
                    reach = radius_cm + other_radius
                    if (x_cm - other_x) ** 2 + (y_cm - other_y) ** 2 <= reach * reach:
                        return True
        return False

def _block_may_hold(control, word: int, family_key: str) -> bool:
    """Whether any texel of the block names one of the family's terrain types in either blend
    slot. A cheap presence test over the raw type plane; the per-candidate classification
    decides admission, so a zero-weight mention only costs the stream pass, never a wrong
    record."""
    return _block_may_hold_types(control, word, family.FAMILY_TERRAIN_TYPES[family_key])

def _block_may_hold_types(control, word: int, types: frozenset) -> bool:
    index_plane, _weights = control.decode(word)
    return bool(set(index_plane) & types)

def _volcanic_wall_terrain_types(control, word: int) -> frozenset:
    """The wall's terrain set in this block: its contextual types (SemiBarrenRock) only where
    family_v1 reads them as volcanic, so the wall never shares a texel with temperate grass."""
    if family.volcanic_context(control, word):
        return VOLCANIC_WALL_TERRAIN_TYPES
    return VOLCANIC_WALL_TERRAIN_TYPES - set(family.VOLCANIC_CONTEXT_FAMILY)
