"""Tundra streams, surface admission and support fitting for family dressing.

The facade supplies recipe values and its placement entry points at call time.
This keeps composition and open-ground placement on the same current recipe.
"""
from __future__ import annotations

import math
import struct

from tools.biome import (
    family_dressing_compositions_v1 as compositions,
    contracts_v1 as contracts,
    family_v1 as family,
    production_v1 as production,
    snow_corner_v1 as snow_corner,
)
from tools.biome.family_dressing_format_v1 import (
    BLOCK_CM,
)
from tools.biome.family_dressing_kits_v1 import (
    KIT_INDEX,
)
from tools.biome.family_dressing_placement_v1 import (
    _Reserved,
    _admitted,
    _scale_code,
)


def tundra_stream_rows(
    block, parent_admitted, scenery_mask, control, reserved: _Reserved, fields=None,
    *, _seed, _tundra_open_ground, TUNDRA_ROCK_TERRAIN_TYPES, TUNDRA_STREAMS,
) -> tuple[list[tuple], int]:
    """The snow corner's four open-ground streams as family rules over one landblock: the
    same cluster lattices, RNG salts, species ladders, patch noise, melt-seam and rock-ceiling
    admission, surface_variant species and scale rewrites, per-species slope ceilings, support
    fit, shelf burial, contour yaw and greedy spacing, with the curated study feather replaced
    by per-texel family classification and the shared road and water-bank masks. A region's
    `density` thins a stream (ADR 0049 P4). Returns (rows, candidates)."""
    word = block.word
    texels_per_block = control.resolution
    texel_state: dict[tuple[int, int], tuple[bool, float, family.FamilySample]] = {}

    def texel(x_cm: int, y_cm: int) -> tuple[bool, float, family.FamilySample]:
        """(snow-dominant off the road feather and water-bank band, exposed-rock weight, sample)."""
        key = (x_cm * texels_per_block // BLOCK_CM, y_cm * texels_per_block // BLOCK_CM)
        state = texel_state.get(key)
        if state is None:
            raw = production._temperate_control_sample(control, word, *key)
            sample = family.classify(control, word, *key)
            admitted = (
                sample.dominant == family.SNOW
                and not production._coverage_road_masked(control, word, *key)
                and not production._coverage_water_bank_masked(control, word, *key)
            )
            primary, secondary, blend, _road = raw
            rock = (
                ((255 - blend) if primary in TUNDRA_ROCK_TERRAIN_TYPES else 0)
                + (blend if secondary in TUNDRA_ROCK_TERRAIN_TYPES else 0)
            ) / 255
            state = (admitted, rock, sample)
            texel_state[key] = state
        return state

    # Statics: the 150 cm footprint mask carries every retail static's and scenery placement's
    # ground-contact disc (ACBF), so the streams clear the actual footprint and, like the
    # corners and compact coverage, do not also consult the coarse 24 m static bit the lattice
    # kits' clearance-aware jitter reads.
    # A region's composition (ADR 0049 P4) claims its ground first, as the corner's foreground did.
    rows, candidates = compositions.tundra_composition_rows(
        block, parent_admitted, scenery_mask, texel, reserved, fields)
    for kit, stream, _name, domain in TUNDRA_STREAMS:
        kit_index = KIT_INDEX[kit.key]
        density = compositions.steered(fields, word, f"{kit.key}.density")
        for ordinal, corner_species, x_cm, y_cm in stream(word, snow_corner.admit_anywhere):
            candidates += 1
            admitted, rock, sample = texel(x_cm, y_cm)
            if not admitted:
                continue
            seed = contracts._domain_hash(
                domain, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal),
            )
            if not _admitted(_seed(seed, "admission"), kit, sample,
                             1.0 if density is None else min(1.0, density(x_cm, y_cm))):
                continue
            placed = _tundra_open_ground(
                block, parent_admitted, scenery_mask, texel, reserved, seed, corner_species, rock, x_cm, y_cm)
            if placed is not None:
                species, z_cm, yaw, scale_code = placed
                rows.append((kit_index, species, x_cm, y_cm, z_cm, yaw, scale_code))
    return rows, candidates


def tundra_open_ground(block, parent_admitted, scenery_mask, texel, reserved, seed, corner_species, rock,
                        x_cm, y_cm,
    *, _tundra_place, TUNDRA_ADMISSION_RADII_CM,
) -> tuple | None:
    """The corner's open-ground rules for one tundra candidate: its surface admission, the
    surface_variant species and size, the full admission-radius spacing, the open-ground support
    tolerance and burial, and contour yaw for a shelf. (species, z, yaw, scale code) or None."""
    if not snow_corner.open_ground_admitted(corner_species, rock, seed, scenery_mask, x_cm, y_cm):
        return None
    variant = snow_corner.surface_variant(corner_species, rock, seed)
    if variant is None:
        return None
    index, size = variant
    spacing_radius = (TUNDRA_ADMISSION_RADII_CM[index] * contracts._q16_16(size) + 65535) // 65536
    tolerance = snow_corner.OPEN_GROUND_SUPPORT_TOLERANCE_CM.get(
        index, snow_corner.OPEN_GROUND_SUPPORT_TOLERANCE_DEFAULT_CM,
    )
    return _tundra_place(
        block, parent_admitted, scenery_mask, texel, reserved, seed, index, size, x_cm, y_cm, spacing_radius,
        tolerance, snow_corner.OPEN_GROUND_BURIAL_CM.get(index, 0),
        snow_corner.SHELF_CONTOUR_WOBBLE_TURNS if index == 9 else None,
    )


def tundra_place(block, parent_admitted, scenery_mask, texel, reserved, seed, index, size, x_cm, y_cm,
                  spacing_radius, tolerance, burial, wobble,
    *, _yaw, TUNDRA_RADII_CM, TUNDRA_ADMISSION_RADII_CM, SCENERY_MASK_SIDE, TUNDRA_SLOPE_DEGREES,
    TUNDRA_SPECIES,
) -> tuple | None:
    """Every tundra piece's placement after its species and size are chosen: the clearance
    envelope inside the block and off scenery, the spacing reserve, the species' slope ceiling,
    the keepout, the support fit, burial and yaw (contour-following with ``wobble`` turns on a
    slope, else seeded). Reserves the spacing disc; (species, z, yaw, scale code) or None."""
    mask_cell = BLOCK_CM // SCENERY_MASK_SIDE
    parent_cell, grid = production.CELL_CENTIMETERS, production.GRID_SIDE
    scale_q16 = contracts._q16_16(size)
    # Composition may overlap neighbouring pieces, but the rigid shelf keeps its complete
    # visible envelope away from bounds and retained scenery, as in the corner.
    clearance_base = TUNDRA_RADII_CM[index] if index == 9 else TUNDRA_ADMISSION_RADII_CM[index]
    clearance_radius = (clearance_base * scale_q16 + 65535) // 65536
    if (x_cm - clearance_radius < 0 or y_cm - clearance_radius < 0
            or x_cm + clearance_radius >= BLOCK_CM or y_cm + clearance_radius >= BLOCK_CM):
        return None
    if reserved.overlaps(x_cm, y_cm, spacing_radius):
        return None
    if any(
        scenery_mask & (1 << (mask_y * SCENERY_MASK_SIDE + mask_x))
        for mask_y in range((y_cm - clearance_radius) // mask_cell, (y_cm + clearance_radius) // mask_cell + 1)
        for mask_x in range((x_cm - clearance_radius) // mask_cell, (x_cm + clearance_radius) // mask_cell + 1)
    ):
        return None
    rise_x, rise_y = production._terrain_gradient(block, x_cm, y_cm)
    rise_squared = rise_x * rise_x + rise_y * rise_y
    if rise_squared > (production.CELL_CENTIMETERS * math.tan(math.radians(TUNDRA_SLOPE_DEGREES[index]))) ** 2:
        return None
    if not parent_admitted.admits(x_cm, y_cm):
        return None
    z_cm = production._position_height(block, x_cm, y_cm)
    upright = index in snow_corner.UPRIGHT_INDICES
    for dx, dy in ((0, 0), *production._surface_support_sample_offsets(x_cm, y_cm, clearance_radius)):
        sample_x, sample_y = x_cm + dx, y_cm + dy
        if (
            not parent_admitted[(sample_y // parent_cell) * grid + sample_x // parent_cell]
            or not texel(sample_x, sample_y)[0]
        ):
            return None
        if not upright and abs(
            z_cm + (rise_x * dx + rise_y * dy) / production.CELL_CENTIMETERS
            - production._position_height(block, sample_x, sample_y)
        ) > tolerance:
            return None
    # Bedrock caps sink into the support plane so only their relief breaks the snow.
    if wobble is not None and rise_squared > 100:
        yaw = snow_corner.contour_yaw(rise_x, rise_y, seed, wobble)
    else:
        yaw = _yaw(seed)
    reserved.add(x_cm, y_cm, spacing_radius)
    return TUNDRA_SPECIES[index], z_cm - burial, yaw, _scale_code(size)
