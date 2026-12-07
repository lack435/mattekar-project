"""Continuous wetland fields and rooted plant pockets in absolute UE metres."""

import math
import random

import numpy as np

STEP = 0.375


def jittered_cells(field, center, span, spacing, seed):
    """Skip empty candidate cells without changing their world-space seeds or order."""
    cx, cy = (coordinate / 100 for coordinate in center)
    def bounds(origin, size):
        low = origin - span / 2
        cells = np.arange(math.ceil((low+1)/spacing), math.floor((low+span-1)/spacing))
        first = np.floor((cells*spacing-low)/STEP).astype(int).clip(0, size)
        end = (np.floor(((cells+1)*spacing-low)/STEP).astype(int)+1).clip(0, size)
        return cells, first, end

    xs, x0, x1 = bounds(cx, field.shape[1])
    ys, y0, y1 = bounds(cy, field.shape[0])
    sums = np.pad(field > 0, ((1,0),(1,0))).cumsum(0, dtype=np.int32).cumsum(1, dtype=np.int32)
    count = sums[y1[:,None],x1] - sums[y1[:,None],x0] - sums[y0[:,None],x1] + sums[y0[:,None],x0]
    for j, i in zip(*np.nonzero(count)):
        ix, iy = int(xs[i]), int(ys[j])
        rng = random.Random(((ix*73856093) ^ (iy*19349663) ^ seed) & 0xFFFFFFFF)
        yield rng, (ix+rng.random())*spacing, (iy+rng.random())*spacing


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def hash_grid(x, y, seed):
    h = (
        np.asarray(x, dtype=np.uint32) * np.uint32(1597334677)
        ^ np.asarray(y, dtype=np.uint32) * np.uint32(3812015801)
        ^ np.uint32(seed)
    )
    h = (h ^ (h >> 16)) * np.uint32(2246822519)
    return ((h ^ (h >> 13)) & 0xFFFFFF) / 16777216.0


def noise(x, y, scale, seed):
    x = x / scale
    y = y / scale
    i = np.floor(x).astype(np.int64)
    j = np.floor(y).astype(np.int64)
    u = smooth(0, 1, x - i)
    v = smooth(0, 1, y - j)
    return ((1 - u) * hash_grid(i, j, seed) + u * hash_grid(i + 1, j, seed)) * (1 - v) + (
        (1 - u) * hash_grid(i, j + 1, seed) + u * hash_grid(i + 1, j + 1, seed)
    ) * v


def shore_distance(water):
    # Chamfer distance to the native 50-percent water contour, including subtexel coverage.
    gy, gx = np.gradient(water, STEP)
    dist = np.where(
        water >= 0.5,
        0,
        np.where(water > 0.015, np.minimum(3.0, (0.5 - water) / np.maximum(0.03, np.hypot(gx, gy))), 32.0),
    )
    # The outer ground fade ends at 17 m. Dry inland samples must clear it.
    for _ in range(math.ceil(18 / STEP)):
        p = np.pad(dist, 1, mode="edge")
        axis = np.minimum.reduce([p[1:-1, :-2], p[1:-1, 2:], p[:-2, 1:-1], p[2:, 1:-1]])
        diagonal = np.minimum.reduce([p[:-2, :-2], p[2:, 2:], p[:-2, 2:], p[2:, :-2]])
        dist = np.minimum(dist, np.minimum(axis + STEP, diagonal + STEP * math.sqrt(2)))
    return np.minimum(dist, 18)


def sedge_pockets(x, y, sedges, fine):
    """Build lopsided leaf beds with narrowing shoots rooted in each real tussock."""
    cover = np.zeros_like(x)
    heading = np.zeros_like(x)
    for _, _, cx, cy, _, _, _, size, yaw in sedges:
        px, py = cx / 100, cy / 100
        rng = random.Random((round(cx) * 73856093 ^ round(cy) * 19349663) & 0xFFFFFFFF)
        ys = slice(np.searchsorted(y[:, 0], py - 6), np.searchsorted(y[:, 0], py + 6))
        xs = slice(np.searchsorted(x[0], px - 6), np.searchsorted(x[0], px + 6))
        sx = x[ys, xs] - px
        sy = y[ys, xs] - py
        bed = cover[ys, xs]
        angles = heading[ys, xs]
        ripple = fine[ys, xs] - 0.5
        # An asymmetric crown leaves indentations between the trailing runners.
        axis = math.radians(yaw)
        c, s = math.cos(axis), math.sin(axis)
        u = sx * c + sy * s
        v = sy * c - sx * s
        radial = np.hypot(
            (u - 0.24) / ((1.55 + 0.36 * size) * (0.99 + ripple * 0.25)), v / (0.72 + 0.30 * size)
        )
        crown = 1 - smooth(0.47, 1.27, radial)
        angles[:] = np.where(crown > bed, np.arctan2(sy, sx), angles)
        np.maximum(bed, crown, out=bed)
        for arm in range(rng.choice((2, 3, 3, 4))):
            angle = axis + arm * 2.38 + rng.uniform(-0.44, 0.44)
            c, s = math.cos(angle), math.sin(angle)
            along = sx * c + sy * s
            cross = sy * c - sx * s
            reach = rng.uniform(2.1, 4.25) * (0.79 + 0.25 * size)
            width = rng.uniform(0.40, 0.71)
            bend = rng.uniform(-0.92, 0.92)
            t = np.clip(along / reach, 0, 1)
            offset = bend * np.sin(math.pi * t) * t
            halfwidth = width * (1 - 0.70 * t)
            side = np.abs(cross - offset + 0.18 * ripple)
            shoot = (1 - smooth(0.26, 1.25, side / halfwidth)) * smooth(-0.35, 0.32, along)
            shoot *= 1 - smooth(0.65, 1.03, along / reach)
            slope = bend * (np.sin(math.pi * t) + math.pi * t * np.cos(math.pi * t)) / reach
            angles[:] = np.where(shoot > bed, angle + np.arctan(slope), angles)
            np.maximum(bed, shoot, out=bed)
    return cover, np.rad2deg(heading)


def distance(mask, step, limit):
    """Exact Euclidean centre-to-centre distance capped outside the search radius."""
    columns = np.arange(mask.shape[1])
    left = columns - np.maximum.accumulate(np.where(mask, columns, -10000), axis=1)
    right = np.minimum.accumulate(np.where(mask, columns, 10000)[:, ::-1], axis=1)[:, ::-1] - columns
    dx2 = np.minimum(left, right) ** 2
    radius = math.ceil(limit / step)
    padded = np.pad(dx2, ((radius, radius), (0, 0)), constant_values=100000)
    best = np.full(mask.shape, radius**2)
    for dy in range(-radius, radius + 1):
        np.minimum(best, padded[radius + dy : radius + dy + mask.shape[0]] + dy * dy, out=best)
    return np.sqrt(best) * step
