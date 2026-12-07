"""Pressed leaf drifts, peat and occasional low living pockets under the local canopy."""

import math

import numpy as np

from tools.biome.wetland_fields import distance, hash_grid, noise, smooth


def build(world, center, span, region=None):
    cx, cy = center
    height = world.height
    step = 0.375
    axis = (np.arange(round(span / step)) + 0.5) * step - span / 2
    x, y = np.meshgrid(cx / 100 + axis, cy / 100 + axis)
    marsh, water, road = world.weights(x, y, ((4, 5), (16, 17)))
    if not np.any(marsh > 0):
        return np.zeros((len(axis), len(axis), 4)), []
    # Pad for shorelines just beyond the edge of the audition.
    coarse = (np.arange(-14, round(span / 1.5) + 14) + 0.5) * 1.5 - span / 2
    gx, gy = np.meshgrid(cx / 100 + coarse, cy / 100 + coarse)
    wet = distance(world.weights(gx, gy, ((4, 5), (16, 17)))[1] >= 0.5, 1.5, 21)
    px = (x - cx / 100 - coarse[0]) / 1.5
    py = (y - cy / 100 - coarse[0]) / 1.5
    i = px.astype(int)
    j = py.astype(int)
    fx = px - i
    fy = py - j
    metres = (1 - fy) * ((1 - fx) * wet[j, i] + fx * wet[j, i + 1]) + fy * (
        (1 - fx) * wet[j + 1, i] + fx * wet[j + 1, i + 1]
    )
    broad = noise(x, y, 9.3, 13147)
    middle = noise(x, y, 3.15, 6179)
    fine = noise(x, y, 0.79, 1767)
    texture = 0.38 * broad + 0.38 * middle + 0.24 * fine
    canopy = np.zeros(x.shape)
    tree_base = np.zeros_like(canopy)
    for large, tx, ty in world.canopy_trees(center, span):
        tx /= 100
        ty /= 100
        xs = slice(np.searchsorted(x[0], tx - 12), np.searchsorted(x[0], tx + 12))
        ys = slice(np.searchsorted(y[:, 0], ty - 12), np.searchsorted(y[:, 0], ty + 12))
        dx = x[ys, xs] - tx
        dy = y[ys, xs] - ty
        rad = 7.3 if large else 5.0
        depth = np.hypot((dx + 0.45 * dy - 0.6) / rad, (dy - 0.32 * dx + 0.4) / (rad * 0.76))
        np.maximum(canopy[ys, xs], 1.0 - smooth(0.24, 1.47, depth), out=canopy[ys, xs])
        np.maximum(tree_base[ys, xs], 1.0 - smooth(0.9, 2.2, np.hypot(dx, dy)), out=tree_base[ys, xs])
    edge = span / 2 - np.maximum(np.abs(x - cx / 100), np.abs(y - cy / 100))
    inland = smooth(8.8, 14.2, metres + 1.4 * (broad - 0.5)) * smooth(1.0, 9.0, edge)
    if region is not None:
        inland *= region.coverage(x, y)
    drift = np.clip(
        0.43 + 0.49 * canopy + (broad - 0.5) * 0.53 + (middle - 0.5) * 0.55 + (fine - 0.5) * 0.21, 0, 1
    )
    damp = np.clip(0.43 + 0.52 * (middle - 0.5) + 0.27 * (broad - 0.5) - 0.14 * canopy, 0.15, 0.71)
    channels = np.stack((drift, damp, inland, texture), axis=-1)
    # Only native wetland terrain can display this paint. Empty space should
    # neither occupy a page nor add high-frequency noise to its compressed mask.
    channels[(marsh == 0) | (inland == 0)] = 0
    eligible = (
        marsh
        * inland
        * (1.0 - smooth(0.02, 0.18, road))
        * (1.0 - smooth(0.1, 0.3, water))
        * (1.0 - tree_base)
    )
    rows = []

    def scatter(kind, spacing, prob, seed, sizes):
        xs = np.arange(math.ceil(x.min() / spacing), math.floor(x.max() / spacing))
        ys = np.arange(math.ceil(y.min() / spacing), math.floor(y.max() / spacing))
        ix, iy = np.meshgrid(xs, ys)
        rx = (ix + hash_grid(ix, iy, seed)) * spacing
        ry = (iy + hash_grid(ix, iy, seed + 7)) * spacing
        sx = np.floor((rx - cx / 100 + span / 2) / step).astype(int)
        sy = np.floor((ry - cy / 100 + span / 2) / step).astype(int)
        use = (hash_grid(ix, iy, seed + 11) < (eligible * prob)[sy, sx]) & (marsh[sy, sx] > 0.54)
        style = (hash_grid(ix, iy, seed + 15) * 4).astype(int)
        size = sizes[0] + (sizes[1] - sizes[0]) * hash_grid(ix, iy, seed + 23)
        yaw = hash_grid(ix, iy, seed + 29) * 360
        for a, b, s, k, ang in zip(rx[use] * 100, ry[use] * 100, size[use], style[use], yaw[use]):
            dx = (height(a + 12, b) - height(a - 12, b)) / 24
            dy = (height(a, b + 12) - height(a, b - 12)) / 24
            if math.hypot(dx, dy) > 0.44:
                continue
            rows.append(
                [
                    kind,
                    int(k),
                    round(a, 1),
                    round(b, 1),
                    round(height(a, b), 2),
                    round(dx, 4),
                    round(dy, 4),
                    round(s, 3),
                    round(ang, 2),
                ]
            )

    cover = smooth(0.44, 0.75, drift) * (0.28 + 0.72 * smooth(0.27, 0.67, middle))
    scatter("leaf", 0.79, 0.66 * cover, 1697, (0.68, 1.15))
    scatter("branch", 3.7, 0.13 * cover, 4213, (0.55, 1.12))
    # Keep the inland clumps low and in occasional pockets between the leaf drifts.
    hummock = smooth(0.48, 0.76, middle + (broad - 0.5) * 0.42) * (1.0 - canopy * 0.7)
    scatter("runner", 1.45, 0.18 * hummock, 8127, (0.60, 0.97))
    scatter("sedge", 2.8, 0.15 * hummock * smooth(0.38, 0.72, broad), 11735, (0.43, 0.75))
    return channels, rows
