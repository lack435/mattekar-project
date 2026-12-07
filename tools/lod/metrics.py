"""How a LOD chain changes on screen at each swap: engine-free measurements over triangles.

A level is an (n, 3, 3) array of triangle corners in centimetres. Two measurements per swap:

- surface move (lod_budget.surface_move, the dungeon rule's): how far a typical (p95)
  surface point moves, which an interior or relief change shows as;
- silhouette change: the pixels that flip when one level replaces the other, rasterized
  at the size the mesh has on a 4K screen at that swap distance, from a ring of view
  directions. This is what a thinning, reshuffled or collapsing level shows as, and what
  the surface move cannot see on thin geometry (a blade turning into a sliver stays close
  to the original surface).

Both are geometry only. Alpha-masked cards, material or shading changes between levels
and wind are not visible here; a live capture is the check for those.
"""
import math
from pathlib import Path
import sys

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'ue' / 'Tools'))
import lod_budget  # noqa: E402

# Straight down, then a ring a little above the horizon: how foliage and buildings are seen.
VIEW_ELEVATIONS_DEGREES = (90.0,) + (15.0,) * 6
VIEW_AZIMUTHS_DEGREES = (0.0, 0.0, 60.0, 120.0, 180.0, 240.0, 300.0)
MAX_GRID = 768  # past this the mesh fills most of a 4K screen; counts are rescaled to 4K
SMALL_TRIANGLE_PX = 4  # triangles at most this many pixel centres across rasterize vectorized
AUDIT_SAMPLES = 800  # surface-move samples per direction for a broad audit
MEDIUM_FOLIAGE_SCALE = .5  # foliage.LODDistanceScale at Medium ([FoliageQuality@1] in DefaultScalability.ini)


def triangles(level):
    array = np.asarray(level, dtype=np.float64)
    if array.ndim != 3 or array.shape[1:] != (3, 3):
        raise ValueError('a level is an (n, 3, 3) array of triangle corners')
    return array


def area(level):
    level = triangles(level)
    if not len(level):
        return 0.0
    normals = np.cross(level[:, 1] - level[:, 0], level[:, 2] - level[:, 0])
    return float(np.linalg.norm(normals, axis=1).sum() / 2)


def view_directions():
    directions = []
    for elevation, azimuth in zip(VIEW_ELEVATIONS_DEGREES, VIEW_AZIMUTHS_DEGREES):
        e, a = math.radians(elevation), math.radians(azimuth)
        directions.append((math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), -math.sin(e)))
    return directions


def _basis(direction):
    d = np.asarray(direction, dtype=np.float64)
    d /= np.linalg.norm(d)
    helper = np.array((0.0, 0.0, 1.0)) if abs(d[2]) < .9 else np.array((1.0, 0.0, 0.0))
    u = np.cross(helper, d)
    u /= np.linalg.norm(u)
    return u, np.cross(d, u)


def rasterize(points, size):
    """Cover the pixel centres of (n, 3, 2) pixel-space triangles on a size x size grid."""
    mask = np.zeros((size, size), dtype=bool)
    if not len(points):
        return mask
    low, high = points.min(axis=1), points.max(axis=1)
    x0 = np.clip(np.ceil(low[:, 0] - .5), 0, size).astype(np.int64)
    y0 = np.clip(np.ceil(low[:, 1] - .5), 0, size).astype(np.int64)
    x1 = np.clip(np.floor(high[:, 0] - .5), -1, size - 1).astype(np.int64)
    y1 = np.clip(np.floor(high[:, 1] - .5), -1, size - 1).astype(np.int64)
    a, b, c = points[:, 0], points[:, 1], points[:, 2]
    signed = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
    live = (x1 >= x0) & (y1 >= y0) & (np.abs(signed) > 1e-12)
    small = live & (x1 - x0 < SMALL_TRIANGLE_PX) & (y1 - y0 < SMALL_TRIANGLE_PX)

    def inside(px, py, index):
        # Barycentric test against each triangle's own orientation.
        ax, ay, bx, by, cx, cy = (a[index, 0], a[index, 1], b[index, 0], b[index, 1], c[index, 0], c[index, 1])
        d = signed[index]
        l1 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / d
        l2 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / d
        return (l1 >= 0) & (l2 >= 0) & (l1 + l2 <= 1)

    index = np.nonzero(small)[0]
    if len(index):
        offsets = np.arange(SMALL_TRIANGLE_PX)
        ox, oy = np.meshgrid(offsets, offsets)
        ox, oy = ox.ravel(), oy.ravel()
        for chunk in np.array_split(index, max(1, len(index) // 50000 + 1)):
            px = x0[chunk, None] + ox[None, :]
            py = y0[chunk, None] + oy[None, :]
            within = (px <= x1[chunk, None]) & (py <= y1[chunk, None])
            hit = within & inside(px + .5, py + .5, chunk[:, None])
            mask[py[hit], px[hit]] = True
    for i in np.nonzero(live & ~small)[0]:
        xs, ys = np.meshgrid(np.arange(x0[i], x1[i] + 1), np.arange(y0[i], y1[i] + 1))
        hit = inside(xs + .5, ys + .5, i)
        mask[ys[hit], xs[hit]] = True
    return mask


def silhouettes(levels, centre, radius_cm, distance_cm):
    """Each level's coverage mask per view direction, at its 4K size at this distance.

    Returns (masks[level][view], pixel_area): pixel_area converts a count on these grids
    to 4K pixels (it exceeds 1 only when the grid was capped at MAX_GRID).
    """
    pixel_cm = max(distance_cm, 1.0) / lod_budget.focal_px()
    size = int(math.ceil(2 * radius_cm / pixel_cm)) + 2
    scale = 1.0
    if size > MAX_GRID:
        scale = size / MAX_GRID
        pixel_cm *= scale
        size = MAX_GRID
    masks = [[] for _ in levels]
    for direction in view_directions():
        u, v = _basis(direction)
        for index, level in enumerate(levels):
            relative = level - centre
            points = np.stack((relative @ u, relative @ v), axis=-1) / pixel_cm + size / 2
            masks[index].append(rasterize(points, size))
    return masks, scale * scale


def silhouette_change(fine, coarse, centre, radius_cm, distance_cm):
    """Pixels that flip at this swap (worst view) and the coarse level's coverage range.

    The coverage range spans the views where the fine level covers anything. A view where
    it covers nothing but the coarse level does has no ratio: it is counted in
    appears_from_nothing instead, since reading it as 100% would hide a fill-in. The
    projection is orthographic, so at or nearer than the bounds radius (near=True) the mesh is
    wider than the view's depth and perspective would change the count: read it as rough.
    """
    masks, pixel_area = silhouettes((fine, coarse), centre, radius_cm, distance_cm)
    changed, coverage, appears = [], [], 0
    for fine_mask, coarse_mask in zip(masks[0], masks[1]):
        changed.append(float(np.logical_xor(fine_mask, coarse_mask).sum()) * pixel_area)
        covered, coarse_covered = fine_mask.sum(), coarse_mask.sum()
        if covered:
            coverage.append(float(coarse_covered / covered))
        elif coarse_covered:
            appears += 1
    return dict(changed_px=round(max(changed), 1),
                coverage_min=round(min(coverage), 3) if coverage else None,
                coverage_max=round(max(coverage), 3) if coverage else None,
                appears_from_nothing=appears, near=distance_cm <= radius_cm)


def bounds(levels):
    """The engine's bounds sphere for these levels: box centre, farthest point from it."""
    points = np.concatenate([level.reshape(-1, 3) for level in levels])
    centre = (points.max(axis=0) + points.min(axis=0)) / 2
    return centre, float(np.linalg.norm(points - centre, axis=1).max())


def analyse_chain(levels, screen_sizes, radius_cm=None, floors=(), budget_px=lod_budget.BUDGET_PX,
                  samples=AUDIT_SAMPLES):
    """What each swap of this chain does on screen now, and where the pixel budget puts it.

    levels: LOD0 first. screen_sizes: the engine thresholds, LOD0 first. radius_cm: the
    asset's bounds sphere radius, any bounds extension included (the levels' own when omitted).

    Every copy swaps by that radius however it is drawn: a plain component does natively, and
    the plugin matches its instanced components to it (AcInstancedLod, #4285). medium_m is the
    swap at Medium's foliage.LODDistanceScale, which scales instanced copies only (Low halves it).
    """
    levels = [triangles(level) for level in levels]
    if any(not len(level) for level in levels):
        raise ValueError('a LOD level has no triangles')
    if len(screen_sizes) < len(levels):
        raise ValueError('need a screen size per level')
    centre, measured = bounds(levels)
    radius = radius_cm or measured
    as_lists = [level.tolist() for level in levels]
    moves = [lod_budget.surface_move(fine, coarse, samples=samples)
             for fine, coarse in zip(as_lists, as_lists[1:])]
    wanted = lod_budget.swap_distances(moves, floors, budget_px)
    first_area = area(levels[0])
    swaps = []
    for index, (move, target) in enumerate(zip(moves, wanted), start=1):
        now = lod_budget.distance_for_size(radius, screen_sizes[index])
        fine, coarse = levels[index - 1], levels[index]
        swaps.append(dict(
            level=index, distance_m=round(now / 100, 2),
            medium_m=round(now * MEDIUM_FOLIAGE_SCALE / 100, 2),
            move_cm=round(move, 2), move_px=round(lod_budget.move_px(move, now), 2),
            budget_distance_m=round(target / 100, 2),
            silhouette_now=silhouette_change(fine, coarse, centre, measured, now),
            silhouette_at_budget=silhouette_change(fine, coarse, centre, measured, target)))
    return dict(radius_cm=round(radius, 1), budget_px=budget_px,
                triangles=[int(len(level)) for level in levels],
                area_ratio=[round(area(level) / first_area, 3) if first_area else None for level in levels],
                swaps=swaps)
