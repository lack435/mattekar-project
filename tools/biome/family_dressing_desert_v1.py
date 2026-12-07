"""Desert fine dressing and colony streams for the family-dressing baker.

The facade supplies its recipe values and candidate helpers, retaining their
configuration and call-time replacement behavior with the other generators.
"""
from __future__ import annotations

import math
import struct

from tools.biome import (
    contracts_v1 as contracts,
    desert_corner_v1 as desert_corner,
    family_v1 as family,
    production_v1 as production,
)
from tools.biome.family_dressing_format_v1 import (
    BLOCK_CM,
)
from tools.biome.family_dressing_kits_v1 import (
    KIT_INDEX,
    SPECIES_INDEX,
)
from tools.biome.family_dressing_placement_v1 import (
    _Reserved,
    _admitted,
    _scale_code,
)


def desert_rows(
    block, neighbours, parent_admitted, fine_mask, control, fine_x, fine_y, seed, sample,
    *, _seed, _candidate_position, _scale_from, _yaw,
    KIT_DESERT_FINE, DESERT_TUFT_THRESHOLD, DESERT_VARIANTS,
) -> list[tuple]:
    kit = KIT_DESERT_FINE
    if not _admitted(_seed(seed, "admission"), kit, sample):
        return []
    if _seed(seed, "desert_tuft") < DESERT_TUFT_THRESHOLD:
        species = "species/dry-tuft"
    else:
        species = "species/desert-pebble"
        variant_roll = _seed(seed, "variant")
        for threshold, variant in DESERT_VARIANTS:
            if variant_roll < threshold:
                species = variant
                break
    position = _candidate_position(
        block, parent_admitted, fine_mask, fine_x, fine_y, seed, kit.jitter_max_cm,
    )
    if position is None:
        return []
    x_cm, y_cm = position
    if not desert_corner.in_colony(block.word, x_cm, y_cm, desert_corner.COLONY_FINE_CUTOFF,
                                   floor=desert_corner.COLONY_FINE_FLOOR):
        return []
    control_x = x_cm * control.resolution // BLOCK_CM
    control_y = y_cm * control.resolution // BLOCK_CM
    if (
        production._coverage_road_masked(control, block.word, control_x, control_y)
        or production._coverage_water_bank_masked(control, block.word, control_x, control_y)
    ):
        return []
    scale = _scale_from(seed, kit)
    if production._desert_surface_orientation(block, x_cm, y_cm, species) is None:
        return []
    if not production._desert_surface_footprint_supported(
        neighbours, block.word, x_cm, y_cm, species, contracts._q16_16(scale),
    ):
        return []
    z_cm = production._position_height(block, x_cm, y_cm)
    return [(KIT_INDEX[kit.key], SPECIES_INDEX[species], x_cm, y_cm, z_cm, _yaw(seed),
             _scale_code(scale))]


def desert_stream_rows(
    block, parent_admitted, scenery_mask, control, reserved: _Reserved,
    *, _seed, _scale_from, _yaw,
    DESERT_STREAMS, DESERT_STREAM_SPECIES, DESERT_STREAM_RADII_CM, DESERT_STREAM_MAX_SLOPE_DEGREES,
    DESERT_STREAM_MAX_SUPPORT_GAP_CM, SCENERY_MASK_SIDE,
) -> tuple[list[tuple], int]:
    """The corner kit's four streams as family rules over one landblock: the same lattices,
    jitter, species ladders, patch noise, slope ceiling, support fit, scenery proximity and
    greedy spacing, with the curated ellipse and negative space replaced by per-texel family
    classification and the shared road and water-bank masks. Returns (rows, candidates)."""
    word = block.word
    texels_per_block = control.resolution
    max_rise_squared = (production.CELL_CENTIMETERS * math.tan(math.radians(DESERT_STREAM_MAX_SLOPE_DEGREES))) ** 2
    mask_cell = BLOCK_CM // SCENERY_MASK_SIDE
    parent_cell, grid = production.CELL_CENTIMETERS, production.GRID_SIDE
    texel_state: dict[tuple[int, int], bool] = {}

    def texel_admitted(x_cm: int, y_cm: int) -> bool:
        """Desert-dominant, off the road feather and outside the water-bank band."""
        key = (x_cm * texels_per_block // BLOCK_CM, y_cm * texels_per_block // BLOCK_CM)
        state = texel_state.get(key)
        if state is None:
            sample = family.classify(control, word, *key)
            state = (
                sample.dominant == family.DESERT
                and not production._coverage_road_masked(control, word, *key)
                and not production._coverage_water_bank_masked(control, word, *key)
            )
            texel_state[key] = state
        return state

    # Statics are cleared through the 150 cm footprint mask (every retail static's contact
    # disc), not the coarse 24 m static bit; see _tundra_stream_rows.
    rows: list[tuple] = []
    candidates = 0
    for kit, stream, domain, salt, cutoff in DESERT_STREAMS:
        kit_index = KIT_INDEX[kit.key]
        for ordinal, corner_species, x_cm, y_cm in desert_corner._stream(
            word, desert_corner.STREAM_RULES[stream],
        ):
            candidates += 1
            if not 0 <= x_cm < BLOCK_CM or not 0 <= y_cm < BLOCK_CM:
                continue
            if cutoff is not None and desert_corner._patch(word, x_cm, y_cm, salt) < cutoff:
                continue
            colony = desert_corner.colony(word, x_cm, y_cm)
            if not desert_corner.in_colony(word, x_cm, y_cm, desert_corner.COLONY_CUTOFFS[stream], colony,
                                           desert_corner.COLONY_FLOORS[stream]):
                continue
            if not texel_admitted(x_cm, y_cm):
                continue
            sample = family.classify(
                control, word, x_cm * texels_per_block // BLOCK_CM, y_cm * texels_per_block // BLOCK_CM,
            )
            seed = contracts._domain_hash(
                domain, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal),
            )
            if not _admitted(_seed(seed, "admission"), kit, sample):
                continue
            nearby = None
            if (corner_species in desert_corner.COLONY_CORE_INDICES
                    and not desert_corner.in_colony(word, x_cm, y_cm, desert_corner.COLONY_CORE_CUTOFF, colony)):
                nearby = desert_corner._near_scenery(scenery_mask, x_cm, y_cm)
                if not nearby:
                    continue
            if corner_species in desert_corner.SHELTERED_INDICES:
                nearby = desert_corner._near_scenery(scenery_mask, x_cm, y_cm)
                if not nearby:
                    continue
            elif corner_species == desert_corner.WIND_GRASS_INDEX:
                nearby = desert_corner._near_scenery(scenery_mask, x_cm, y_cm)
                if not nearby and desert_corner._patch(
                    word, x_cm, y_cm, desert_corner.WIND_GRASS_PATCH_SALT,
                ) < desert_corner.WIND_GRASS_PATCH_THRESHOLD:
                    continue
            scale = _scale_from(seed, kit)
            scale_q16 = contracts._q16_16(scale)
            radius = (DESERT_STREAM_RADII_CM[corner_species] * scale_q16 + 65535) // 65536
            if x_cm - radius < 0 or y_cm - radius < 0 or x_cm + radius >= BLOCK_CM or y_cm + radius >= BLOCK_CM:
                continue
            if reserved.overlaps(x_cm, y_cm, radius):
                continue
            # Every footprint mask cell the disc's box touches, not only the pivot.
            if any(
                scenery_mask & (1 << (mask_y * SCENERY_MASK_SIDE + mask_x))
                for mask_y in range((y_cm - radius) // mask_cell, (y_cm + radius) // mask_cell + 1)
                for mask_x in range((x_cm - radius) // mask_cell, (x_cm + radius) // mask_cell + 1)
            ):
                continue
            rise_x, rise_y = production._terrain_gradient(block, x_cm, y_cm)
            if rise_x * rise_x + rise_y * rise_y > max_rise_squared:
                continue
            if not parent_admitted.admits(x_cm, y_cm):
                continue
            z_cm = production._position_height(block, x_cm, y_cm)
            upright = corner_species in desert_corner.UPRIGHT_INDICES
            safe = True
            for dx, dy in ((0, 0), *production._surface_support_sample_offsets(x_cm, y_cm, radius)):
                sample_x, sample_y = x_cm + dx, y_cm + dy
                if (
                    not parent_admitted[(sample_y // parent_cell) * grid + sample_x // parent_cell]
                    or not texel_admitted(sample_x, sample_y)
                ):
                    safe = False
                    break
                # The corner's two-sided fit: a ground piece neither buries nor floats.
                if not upright and abs(
                    z_cm + (rise_x * dx + rise_y * dy) / production.CELL_CENTIMETERS
                    - production._position_height(block, sample_x, sample_y)
                ) > DESERT_STREAM_MAX_SUPPORT_GAP_CM:
                    safe = False
                    break
            if not safe:
                continue
            rows.append((kit_index, DESERT_STREAM_SPECIES[corner_species], x_cm, y_cm, z_cm,
                         _yaw(seed), _scale_code(scale)))
            reserved.add(x_cm, y_cm, radius)
    return rows, candidates
