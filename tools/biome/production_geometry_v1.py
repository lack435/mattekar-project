"""Terrain height / gradient / surface-support geometry (see production_v1)."""
from __future__ import annotations

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401


def _cell_height(block: SourceBlock, x: int, y: int) -> int:
    return sum(block.heights_cm[index] for index in _cell_vertices(x, y)) // 4


def _bilinear_position_height(block: SourceBlock, x_cm: int, y_cm: int) -> int:
    if not 0 <= x_cm < GRID_SIDE * CELL_CENTIMETERS or not (
        0 <= y_cm < GRID_SIDE * CELL_CENTIMETERS
    ):
        _fail("fine Micro candidate position is outside its landblock")
    cell_x = min(GRID_SIDE - 1, x_cm // CELL_CENTIMETERS)
    cell_y = min(GRID_SIDE - 1, y_cm // CELL_CENTIMETERS)
    local_x = x_cm - cell_x * CELL_CENTIMETERS
    local_y = y_cm - cell_y * CELL_CENTIMETERS
    inverse_x = CELL_CENTIMETERS - local_x
    inverse_y = CELL_CENTIMETERS - local_y
    h00 = block.heights_cm[cell_x * 9 + cell_y]
    h10 = block.heights_cm[(cell_x + 1) * 9 + cell_y]
    h01 = block.heights_cm[cell_x * 9 + cell_y + 1]
    h11 = block.heights_cm[(cell_x + 1) * 9 + cell_y + 1]
    numerator = (
        h00 * inverse_x * inverse_y
        + h10 * local_x * inverse_y
        + h01 * inverse_x * local_y
        + h11 * local_x * local_y
    )
    denominator = CELL_CENTIMETERS * CELL_CENTIMETERS
    return (numerator + denominator // 2) // denominator


def _terrain_split(word: int, cell_x: int, cell_y: int) -> bool:
    """True when the cell splits NW-SE (the u + v <= 1 triangle pair); word is (lb_x << 8) | lb_y.

    Retail CLandBlockStruct::ConstructPolygons (0x532A50), as documented in datpipe/LandSplit.cs: a wrapping
    uint32 hash of the global cell whose top bit set means a SW-NE cut."""
    x = (((word >> 8) & 0xFF) * 8 + cell_x) & 0xFFFFFFFF
    y = ((word & 0xFF) * 8 + cell_y) & 0xFFFFFFFF
    hash_value = ((x * 0x0CCAC033 + 0x6C1AC587) * y - x * 0x421BE3BD - 0x519B8F25) & 0xFFFFFFFF
    return hash_value < 0x80000000


def _position_height(block: SourceBlock, x_cm: int, y_cm: int) -> int:
    if not 0 <= x_cm < GRID_SIDE * CELL_CENTIMETERS or not (
        0 <= y_cm < GRID_SIDE * CELL_CENTIMETERS
    ):
        _fail("fine Micro candidate position is outside its landblock")
    cell_x = min(GRID_SIDE - 1, x_cm // CELL_CENTIMETERS)
    cell_y = min(GRID_SIDE - 1, y_cm // CELL_CENTIMETERS)
    local_x = x_cm - cell_x * CELL_CENTIMETERS
    local_y = y_cm - cell_y * CELL_CENTIMETERS
    inverse_x = CELL_CENTIMETERS - local_x
    inverse_y = CELL_CENTIMETERS - local_y
    h00 = block.heights_cm[cell_x * 9 + cell_y]
    h10 = block.heights_cm[(cell_x + 1) * 9 + cell_y]
    h01 = block.heights_cm[cell_x * 9 + cell_y + 1]
    h11 = block.heights_cm[(cell_x + 1) * 9 + cell_y + 1]
    if _terrain_split(block.word, cell_x, cell_y):
        numerator = (
            h00 * CELL_CENTIMETERS
            + (h10 - h00) * local_x
            + (h01 - h00) * local_y
            if local_x + local_y <= CELL_CENTIMETERS
            else h11 * CELL_CENTIMETERS
            + (h10 - h11) * inverse_y
            + (h01 - h11) * inverse_x
        )
    else:
        numerator = (
            h00 * CELL_CENTIMETERS
            + (h10 - h00) * local_x
            + (h11 - h10) * local_y
            if local_y <= local_x
            else h00 * CELL_CENTIMETERS
            + (h01 - h00) * local_y
            + (h11 - h01) * local_x
        )
    return (numerator + CELL_CENTIMETERS // 2) // CELL_CENTIMETERS


def _terrain_gradient(block: SourceBlock, x_cm: int, y_cm: int) -> tuple[int, int]:
    """Return exact active-triangle X/Y rise over one terrain-cell run."""
    if not 0 <= x_cm < GRID_SIDE * CELL_CENTIMETERS or not (
        0 <= y_cm < GRID_SIDE * CELL_CENTIMETERS
    ):
        _fail("biome candidate position is outside its landblock")
    cell_x = min(GRID_SIDE - 1, x_cm // CELL_CENTIMETERS)
    cell_y = min(GRID_SIDE - 1, y_cm // CELL_CENTIMETERS)
    local_x = x_cm - cell_x * CELL_CENTIMETERS
    local_y = y_cm - cell_y * CELL_CENTIMETERS
    h00 = block.heights_cm[cell_x * 9 + cell_y]
    h10 = block.heights_cm[(cell_x + 1) * 9 + cell_y]
    h01 = block.heights_cm[cell_x * 9 + cell_y + 1]
    h11 = block.heights_cm[(cell_x + 1) * 9 + cell_y + 1]
    if _terrain_split(block.word, cell_x, cell_y):
        return (
            (h10 - h00, h01 - h00)
            if local_x + local_y <= CELL_CENTIMETERS
            else (h11 - h01, h11 - h10)
        )
    return (
        (h10 - h00, h11 - h10)
        if local_y <= local_x
        else (h11 - h01, h01 - h00)
    )


def _desert_surface_orientation(
    block: SourceBlock, x_cm: int, y_cm: int, species: str,
) -> tuple[int, int] | None:
    policy = DESERT_SLOPE_POLICIES.get(species)
    if policy is None:
        _fail(f"desert species lacks a slope policy: {species}")
    alignment, _max_slope_degrees, max_gradient_q16 = policy
    rise_x, rise_y = _terrain_gradient(block, x_cm, y_cm)
    rise_squared = rise_x * rise_x + rise_y * rise_y
    maximum = max_gradient_q16 * CELL_CENTIMETERS
    if rise_squared * 65536 * 65536 > maximum * maximum:
        return None
    if alignment == "upright":
        return 0, 0
    if alignment != "surface":
        _fail(f"desert species has an unsupported slope alignment: {species}")
    return _surface_orientation(rise_x, rise_y)


def _surface_orientation(rise_x: int, rise_y: int) -> tuple[int, int]:
    """Encode the AC terrain plane for UE's surface-tilt * local-yaw transform."""
    pitch = contracts._turn_i16(
        math.atan2(rise_x, CELL_CENTIMETERS) / math.tau
    )
    roll = contracts._turn_i16(
        math.atan2(
            rise_y,
            math.sqrt(CELL_CENTIMETERS * CELL_CENTIMETERS + rise_x * rise_x),
        ) / math.tau
    )
    return pitch, roll


def _mul_q16_round(value: int, factor_q16: int) -> int:
    product = value * factor_q16
    if product >= 0:
        return (product + 32768) // 65536
    return -((-product + 32768) // 65536)


def _wrapped_position_height(
    blocks: dict[int, SourceBlock], word: int, x_cm: int, y_cm: int,
) -> int | None:
    block_extent_cm = GRID_SIDE * CELL_CENTIMETERS
    block_x = (word >> 8) + x_cm // block_extent_cm
    block_y = (word & 0xFF) + y_cm // block_extent_cm
    if not (0 <= block_x <= 0xFE and 0 <= block_y <= 0xFE):
        return None
    sample_block = blocks.get((block_x << 8) | block_y)
    if sample_block is None or sample_block.flags & BLOCK_SOURCE_MISSING:
        return None
    return _position_height(
        sample_block, x_cm % block_extent_cm, y_cm % block_extent_cm,
    )


def _surface_support_sample_offsets(
    x_cm: int, y_cm: int, scaled_radius_cm: int,
) -> tuple[tuple[int, int], ...]:
    offsets = {
        (
            _mul_q16_round(scaled_radius_cm, ring_x_q16),
            _mul_q16_round(scaled_radius_cm, ring_y_q16),
        )
        for ring_x_q16, ring_y_q16 in SURFACE_SUPPORT_RING_Q16
    }
    minimum_x = x_cm - scaled_radius_cm
    maximum_x = x_cm + scaled_radius_cm
    minimum_y = y_cm - scaled_radius_cm
    maximum_y = y_cm + scaled_radius_cm
    first_vertex_x = ((minimum_x + CELL_CENTIMETERS - 1) //
                      CELL_CENTIMETERS) * CELL_CENTIMETERS
    first_vertex_y = ((minimum_y + CELL_CENTIMETERS - 1) //
                      CELL_CENTIMETERS) * CELL_CENTIMETERS
    for vertex_x_cm in range(first_vertex_x, maximum_x + 1, CELL_CENTIMETERS):
        for vertex_y_cm in range(first_vertex_y, maximum_y + 1, CELL_CENTIMETERS):
            delta_x_cm = vertex_x_cm - x_cm
            delta_y_cm = vertex_y_cm - y_cm
            if (delta_x_cm * delta_x_cm + delta_y_cm * delta_y_cm <=
                    scaled_radius_cm * scaled_radius_cm):
                offsets.add((delta_x_cm, delta_y_cm))
    return tuple(sorted(offsets))


def _desert_surface_footprint_maximum_gap_numerator(
    blocks: dict[int, SourceBlock], word: int, x_cm: int, y_cm: int,
    species: str, scale_q16: int,
) -> int | None:
    support = DESERT_SURFACE_SUPPORT_POLICIES.get(species)
    if support is None:
        return 0
    block = blocks[word]
    radius_cm, _maximum_gap_cm = support
    scaled_radius_cm = (radius_cm * scale_q16 + 65535) // 65536
    rise_x, rise_y = _terrain_gradient(block, x_cm, y_cm)
    return _footprint_maximum_gap_numerator(
        blocks, word, x_cm, y_cm, scaled_radius_cm, rise_x, rise_y,
    )


def _footprint_maximum_gap_numerator(
    blocks: dict[int, SourceBlock], word: int, x_cm: int, y_cm: int,
    scaled_radius_cm: int, rise_x: int, rise_y: int,
) -> int | None:
    """The largest height (times CELL_CENTIMETERS) by which the plane through the terrain at
    the root, rising rise_x/rise_y per cell run, stands above the AC terrain under a disc of
    scaled_radius_cm: its ring and every terrain vertex inside it. 0 when the disc is
    supported everywhere; None when a sample falls in a missing block. Upright is rise 0."""
    anchor_z_cm = _position_height(blocks[word], x_cm, y_cm)
    maximum_gap_numerator = 0
    for delta_x_cm, delta_y_cm in _surface_support_sample_offsets(
            x_cm, y_cm, scaled_radius_cm):
        terrain_z_cm = _wrapped_position_height(
            blocks, word, x_cm + delta_x_cm, y_cm + delta_y_cm,
        )
        if terrain_z_cm is None:
            return None
        surface_z_numerator = (
            anchor_z_cm * CELL_CENTIMETERS
            + rise_x * delta_x_cm + rise_y * delta_y_cm
        )
        maximum_gap_numerator = max(
            maximum_gap_numerator,
            surface_z_numerator - terrain_z_cm * CELL_CENTIMETERS,
        )
    return maximum_gap_numerator


def _desert_surface_footprint_supported(
    blocks: dict[int, SourceBlock], word: int, x_cm: int, y_cm: int,
    species: str, scale_q16: int,
) -> bool:
    support = DESERT_SURFACE_SUPPORT_POLICIES.get(species)
    if support is None:
        return True
    maximum_gap_numerator = _desert_surface_footprint_maximum_gap_numerator(
        blocks, word, x_cm, y_cm, species, scale_q16,
    )
    return (maximum_gap_numerator is not None and
            maximum_gap_numerator <= support[1] * CELL_CENTIMETERS)


def _circle_intersects_cell(
    x_cm: int,
    y_cm: int,
    radius_cm: int,
    cell_x: int,
    cell_y: int,
    cell_cm: int,
) -> bool:
    left = cell_x * cell_cm
    bottom = cell_y * cell_cm
    nearest_x = min(max(x_cm, left), left + cell_cm)
    nearest_y = min(max(y_cm, bottom), bottom + cell_cm)
    dx = x_cm - nearest_x
    dy = y_cm - nearest_y
    return dx * dx + dy * dy < radius_cm * radius_cm


def _point_within_capsule(
    x_cm: int,
    y_cm: int,
    start: tuple[int, int],
    end: tuple[int, int],
    radius_cm: int,
) -> bool:
    vector_x = end[0] - start[0]
    vector_y = end[1] - start[1]
    offset_x = x_cm - start[0]
    offset_y = y_cm - start[1]
    length_squared = vector_x * vector_x + vector_y * vector_y
    projection = offset_x * vector_x + offset_y * vector_y
    radius_squared = radius_cm * radius_cm
    if projection <= 0:
        return offset_x * offset_x + offset_y * offset_y <= radius_squared
    if projection >= length_squared:
        end_x = x_cm - end[0]
        end_y = y_cm - end[1]
        return end_x * end_x + end_y * end_y <= radius_squared
    cross = offset_x * vector_y - offset_y * vector_x
    return cross * cross <= radius_squared * length_squared
