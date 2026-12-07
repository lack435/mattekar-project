"""Temperate coverage noise, banks and water masks (see production_v1)."""
from __future__ import annotations

import functools
import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401
from tools.biome.production_geometry_v1 import *  # noqa: F401,F403
from tools.biome.production_geometry_v1 import _bilinear_position_height, _cell_height, _circle_intersects_cell, _desert_surface_footprint_maximum_gap_numerator, _desert_surface_footprint_supported, _desert_surface_orientation, _mul_q16_round, _point_within_capsule, _position_height, _surface_orientation, _surface_support_sample_offsets, _terrain_gradient, _terrain_split, _wrapped_position_height  # noqa: F401


def _temperate_coverage_hash01(global_x: int, global_y: int, salt: int) -> float:
    # Pure in its arguments. The corner patch noises sample the same coarse-cell corners
    # for every candidate in a cell, so the cache turns four hashes per point into lookups.
    value = salt & 0xFFFFFFFF
    value ^= (global_x * 0x9E3779B9) & 0xFFFFFFFF
    value ^= (global_y * 0x85EBCA6B) & 0xFFFFFFFF
    value ^= value >> 16
    value = (value * 0x7FEB352D) & 0xFFFFFFFF
    value ^= value >> 15
    value = (value * 0x846CA68B) & 0xFFFFFFFF
    value ^= value >> 16
    return (value & 0x00FFFFFF) / 16777216.0


def _fract(value: float) -> float:
    return value - math.floor(value)


def _temperate_value_hash(x: float, y: float) -> float:
    x = 50.0 * _fract(x * 0.3183099 + 0.71)
    y = 50.0 * _fract(y * 0.3183099 + 0.113)
    return -1.0 + 2.0 * _fract(x * y * (x + y))


# The four lattice-corner hashes of each noise cell, keyed by the cell's integer floor. The bakes
# sample thousands of points per cell, so the corners were most of the noise's cost; the hash is
# pure, and the cached values are the very floats the same calls returned. A block's four octaves
# touch a few hundred cells, so 2^16 (about 16 MiB) holds far more than a worker's neighbourhood
# while keeping a tier worker that lives for the whole world bake small.
_NOISE_CORNERS: dict[tuple[int, int], tuple[float, float, float, float]] = {}
_NOISE_CORNER_LIMIT = 1 << 16


def _temperate_noise_corners(floor_x: int, floor_y: int) -> tuple[float, float, float, float]:
    corners = _NOISE_CORNERS.get((floor_x, floor_y))
    if corners is None:
        if len(_NOISE_CORNERS) >= _NOISE_CORNER_LIMIT:
            _NOISE_CORNERS.clear()
        corners = _NOISE_CORNERS[(floor_x, floor_y)] = (
            _temperate_value_hash(floor_x, floor_y),
            _temperate_value_hash(floor_x + 1.0, floor_y),
            _temperate_value_hash(floor_x, floor_y + 1.0),
            _temperate_value_hash(floor_x + 1.0, floor_y + 1.0),
        )
    return corners


def _temperate_noise2d(x: float, y: float) -> float:
    floor_x = math.floor(x)
    floor_y = math.floor(y)
    fraction_x = x - floor_x
    fraction_y = y - floor_y
    smooth_x = fraction_x * fraction_x * (3.0 - 2.0 * fraction_x)
    smooth_y = fraction_y * fraction_y * (3.0 - 2.0 * fraction_y)
    corner_00, corner_10, corner_01, corner_11 = _temperate_noise_corners(floor_x, floor_y)
    lower = corner_00 * (1.0 - smooth_x) + corner_10 * smooth_x
    upper = corner_01 * (1.0 - smooth_x) + corner_11 * smooth_x
    return lower * (1.0 - smooth_y) + upper * smooth_y


def _temperate_apply_contrast(value: float, contrast: float) -> float:
    if contrast == 1.0:
        return value
    if contrast <= 0.0:
        return 0.5
    value = min(max(value, 0.0), 1.0)
    if value == 1.0:
        return 1.0
    return 1.0 / (1.0 + (value / (1.0 - value)) ** -contrast)


def _temperate_coverage_noise(absolute_x_cm: int, absolute_y_cm: int) -> float:
    # UE's accepted preview evaluates PCG Perlin2D after a 0.0001 scale. The
    # bake deliberately uses absolute AC coordinates and no component-seed
    # offset, so origin rebases and per-landblock generation order cannot move it.
    x = absolute_x_cm * 0.0001
    y = -absolute_y_cm * 0.0001
    value = 0.0
    strength = 1.0
    for _ in range(TEMPERATE_COVERAGE_NOISE_ITERATIONS):
        strength *= 0.5
        value += strength * _temperate_noise2d(x, y)
        x, y = x * 1.6 + y * -1.2, x * 1.2 + y * 1.6
    value = 0.5 + 0.5 * value
    return _temperate_apply_contrast(
        TEMPERATE_COVERAGE_NOISE_BRIGHTNESS + value,
        TEMPERATE_COVERAGE_NOISE_CONTRAST,
    )


# One block at resolution 128 is 16k texels; the limit holds a region's worth of
# samples (~150 MB of tuples at the very worst) and then starts over.
TERRAIN_SAMPLE_CACHE_LIMIT = 1 << 20


WATER_BANK_PLANE_CACHE_LIMIT = 64


def _temperate_control_sample(
    control: TerrainControl, word: int, x: int, y: int,
) -> tuple[int, int, int, int]:
    cache = getattr(control, "_samples", None)
    if cache is not None:
        hit = cache.get((word, x, y))
        if hit is not None:
            return hit
    sample = _temperate_control_sample_uncached(control, word, x, y)
    if cache is not None:
        from tools.biome import production_v1 as _facade
        if len(cache) >= _facade.TERRAIN_SAMPLE_CACHE_LIMIT:
            cache.clear()
        cache[(word, x, y)] = sample
    return sample


def _temperate_control_sample_uncached(
    control: TerrainControl, word: int, x: int, y: int,
) -> tuple[int, int, int, int]:
    side = control.resolution
    block_x = (word >> 8) & 0xFF
    block_y = word & 0xFF
    while x < 0:
        block_x -= 1
        x += side
    while x >= side:
        block_x += 1
        x -= side
    while y < 0:
        block_y -= 1
        y += side
    while y >= side:
        block_y += 1
        y -= side
    if not 0 <= block_x <= 0xFE or not 0 <= block_y <= 0xFE:
        # The bank/road neighborhood may straddle the finite exterior world. Outside
        # samples carry neither a road signal nor a masked terrain type.
        return 0xFF, 0xFF, 0, 0
    sample_word = (block_x << 8) | block_y
    index_plane, weight_plane = control.decode(sample_word)
    offset = (y * side + x) * 2
    return (
        index_plane[offset], index_plane[offset + 1],
        weight_plane[offset], weight_plane[offset + 1],
    )


def _temperate_terrain_type_coverage(
    sample: tuple[int, int, int, int], terrain_type: int,
) -> float:
    primary, secondary, blend_byte, _road = sample
    blend = blend_byte / 255.0
    return (
        (1.0 - blend if primary == terrain_type else 0.0)
        + (blend if secondary == terrain_type else 0.0)
    )


@functools.lru_cache(maxsize=None)
def _temperate_bank_disc(bank_texels: int) -> tuple[tuple[int, int], ...]:
    return tuple(
        (delta_x, delta_y)
        for delta_y in range(-bank_texels, bank_texels + 1)
        for delta_x in range(-bank_texels, bank_texels + 1)
        if delta_x * delta_x + delta_y * delta_y <= bank_texels * bank_texels
    )


@functools.lru_cache(maxsize=None)
def _temperate_bank_disc_rows(bank_texels: int) -> tuple[tuple[int, int], ...]:
    """The same disc as (delta_y, half_width) rows: a row holds exactly the delta_x with
    delta_x * delta_x <= bank_texels ** 2 - delta_y ** 2, i.e. |delta_x| <= isqrt(that)."""
    return tuple(
        (delta_y, math.isqrt(bank_texels * bank_texels - delta_y * delta_y))
        for delta_y in range(-bank_texels, bank_texels + 1)
    )


def _temperate_water_within_bank(
    control: TerrainControl, word: int, x: int, y: int, bank_texels: int,
) -> bool:
    """True when any texel within bank_texels of (x, y) reaches the water threshold.

    The predicate per texel is fixed once the planes are decoded, and every texel of a
    block asks it for the same disc of neighbours, so the block's answer is a padded
    0/1 plane computed once (the pad reaches into neighbour blocks exactly as the
    per-call sampling did) and the disc scan is a byte lookup per offset."""
    side = control.resolution
    planes = getattr(control, "_water_bank_planes", None)
    key = (word, bank_texels)
    plane = planes.get(key, False) if planes is not None else None
    if plane is False:
        # The pad samples the whole ring of neighbour blocks, where the per-point scan
        # only reaches into a neighbour from texels near that edge. A control missing
        # any in-world neighbour keeps the scan, so a query that never touched the
        # missing block still succeeds and one that did still fails the same way.
        plane = None
        if _bank_neighbours_present(control, word):
            plane = _temperate_water_bank_plane(control, word, bank_texels)
        from tools.biome import production_v1 as _facade
        if len(planes) >= _facade.WATER_BANK_PLANE_CACHE_LIMIT:
            planes.clear()
        planes[key] = plane
    if plane is None or not (0 <= x < side and 0 <= y < side):
        return any(
            _temperate_terrain_type_coverage(
                _temperate_control_sample(control, word, x + delta_x, y + delta_y),
                TEMPERATE_COVERAGE_WATER_TERRAIN_TYPE,
            ) >= TEMPERATE_COVERAGE_WATER_THRESHOLD
            for delta_x, delta_y in _temperate_bank_disc(bank_texels)
        )
    # Each disc row is one contiguous run of the padded 0/1 plane, so a C-level byte
    # search per row answers the same any() as probing every offset.
    width = side + 2 * bank_texels
    base = (y + bank_texels) * width + x + bank_texels
    for delta_y, half_width in _temperate_bank_disc_rows(bank_texels):
        centre = base + delta_y * width
        if plane.find(1, centre - half_width, centre + half_width + 1) != -1:
            return True
    return False


def _bank_neighbours_present(control: TerrainControl, word: int) -> bool:
    block_x = (word >> 8) & 0xFF
    block_y = word & 0xFF
    for delta_y in (-1, 0, 1):
        for delta_x in (-1, 0, 1):
            neighbour_x = block_x + delta_x
            neighbour_y = block_y + delta_y
            if not (0 <= neighbour_x <= 0xFE and 0 <= neighbour_y <= 0xFE):
                continue  # outside the world: sampled as empty, never decoded
            if ((neighbour_x << 8) | neighbour_y) not in control.entries:
                return False
    return True


def _temperate_water_bank_plane(
    control: TerrainControl, word: int, bank_texels: int,
) -> bytes:
    side = control.resolution
    width = side + 2 * bank_texels
    plane = bytearray(width * width)
    for plane_y in range(width):
        row = plane_y * width
        for plane_x in range(width):
            sample = _temperate_control_sample(
                control, word, plane_x - bank_texels, plane_y - bank_texels,
            )
            if _temperate_terrain_type_coverage(
                sample, TEMPERATE_COVERAGE_WATER_TERRAIN_TYPE,
            ) >= TEMPERATE_COVERAGE_WATER_THRESHOLD:
                plane[row + plane_x] = 1
    return bytes(plane)


def _temperate_coverage_masked(
    control: TerrainControl, word: int, x: int, y: int,
) -> bool:
    if _coverage_road_masked(control, word, x, y):
        return True
    if _coverage_water_bank_masked(control, word, x, y):
        return True
    obsidian = _temperate_terrain_type_coverage(
        _temperate_control_sample(control, word, x, y),
        TEMPERATE_COVERAGE_OBSIDIAN_TERRAIN_TYPE,
    )
    if obsidian >= 0.25:
        t = min(max((obsidian - 0.25) / 0.5, 0.0), 1.0)
        exclusion_chance = t * t * (3.0 - 2.0 * t)
        global_x = ((word >> 8) & 0xFF) * control.resolution + x
        global_y = (word & 0xFF) * control.resolution + y
        if _temperate_coverage_hash01(
            global_x, global_y, 0x4F425349,
        ) < exclusion_chance:
            return True
    return False


def _coverage_water_bank_masked(
    control: TerrainControl, word: int, x: int, y: int,
) -> bool:
    """The 6 m water-bank band, shared by compact coverage and family dressing."""
    bank_texels = math.ceil(
        TEMPERATE_COVERAGE_BANK_WIDTH_CM
        / (GRID_SIDE * CELL_CENTIMETERS / control.resolution)
    )
    return _temperate_water_within_bank(control, word, x, y, bank_texels)


def _coverage_road_masked(
    control: TerrainControl, word: int, x: int, y: int,
) -> bool:
    """Feathered road thinning, shared by compact coverage and family dressing."""
    direct = _temperate_control_sample(control, word, x, y)
    direct_road = direct[3] / 255.0
    nearby_road = max(
        _temperate_control_sample(control, word, x + dx, y + dy)[3] / 255.0
        for dy in range(-1, 2) for dx in range(-1, 2)
    )
    if nearby_road >= TEMPERATE_COVERAGE_ROAD_THRESHOLD:
        strength = min(max(
            ((direct_road if direct_road >= TEMPERATE_COVERAGE_ROAD_THRESHOLD
              else nearby_road) - TEMPERATE_COVERAGE_ROAD_THRESHOLD)
            / max(0.001, 1.0 - TEMPERATE_COVERAGE_ROAD_THRESHOLD),
            0.0,
        ), 1.0)
        exclusion_chance = (
            0.72 + (0.90 - 0.72) * strength
            if direct_road >= TEMPERATE_COVERAGE_ROAD_THRESHOLD
            else 0.28 + (0.48 - 0.28) * strength
        )
        global_x = ((word >> 8) & 0xFF) * control.resolution + x
        global_y = (word & 0xFF) * control.resolution + y
        coarse = _temperate_coverage_hash01(
            global_x // 3, global_y // 3, 0x524F4144,
        )
        fine = _temperate_coverage_hash01(global_x, global_y, 0x45444745)
        if coarse * 0.65 + fine * 0.35 < exclusion_chance:
            return True
    return False
