"""Flood-combed grass where PatchyGrassland meets freshwater."""

import math
import random

import numpy as np

from tools.biome.wetland_fields import STEP, jittered_cells, noise, smooth, sedge_pockets, distance


def build(world, center, span, region=None):
    height = world.height
    CX, CY = (v / 100 for v in center)
    SPAN, RES = span, round(span / STEP)
    groups = ((9,), (16, 17), (4, 5))
    axis = (np.arange(RES) + 0.5) * STEP - SPAN / 2
    x, y = np.meshgrid(CX + axis, CY + axis)
    grass, water, _, road = world.weights(x, y, groups)
    if not np.any(water >= 0.5) or not np.any(grass > 0.28):
        return np.zeros((RES, RES, 4)), np.zeros((RES, RES))[2::4, 2::4], []
    shore = distance(water >= 0.5, STEP, 16)
    # Include the full 48 m around the audition, including neighbouring blocks.
    coarse = np.arange(-SPAN / 2 - 51, SPAN / 2 + 53, 1.5)
    mx, my = np.meshgrid(CX + coarse, CY + coarse)
    soil = world.weights(mx, my, groups)[2]
    wet = distance(soil >= 0.5, 1.5, 51)
    u = (x - CX - coarse[0]) / 1.5
    v = (y - CY - coarse[0]) / 1.5
    i = u.astype(int)
    j = v.astype(int)
    fu = u - i
    fv = v - j
    mud_distance = (1 - fv) * ((1 - fu) * wet[j, i] + fu * wet[j, i + 1]) + fv * (
        (1 - fu) * wet[j + 1, i] + fu * wet[j + 1, i + 1]
    )
    lush = 1 - smooth(29, 48, mud_distance)
    edge = np.minimum.reduce((x - x.min(), x.max() - x, y - y.min(), y.max() - y))
    allow = (
        smooth(0.28, 0.82, grass)
        * (1 - smooth(0.14, 0.49, water))
        * (1 - smooth(0.02, 0.21, road))
        * smooth(1.5, 9, edge)
    )
    if region is not None:
        allow *= region.coverage(x, y, grass=True)
    broad = noise(x, y, 6.9, 7218)
    local = noise(x, y, 2.55, 9932)
    small = noise(x, y, 0.81, 2177)
    bank = allow * (1 - smooth(8.1 + 2.2 * (broad - 0.5), 12, shore))
    blur = np.pad(shore, 4, mode="edge")
    blur = sum(blur[j : j + RES, i : i + RES] for j in range(0, 9, 2) for i in range(0, 9, 2)) / 25.0
    gy, gx = np.gradient(blur, STEP)
    tangent = np.arctan2(gx, -gy)
    turn = 0.39 + (local - 0.5) * 1.02 + (broad - 0.5) * 0.89
    angle = tangent + turn
    # Vary the length and width of exposed soil between swaths without laying stripes.
    fold = noise(
        x + 0.91 * np.cos(angle) * (small - 0.5), y + 0.91 * np.sin(angle) * (small - 0.5), 1.63, 18661
    )
    mat = smooth(0.23, 0.64, 0.22 * broad + 0.36 * local + 0.30 * fold + 0.12 * small)
    pocket = noise(x + 0.83 * (fold - 0.5), y + 0.74 * (local - 0.5), 2.3, 8749)
    mat *= 1 - 0.91 * smooth(0.54, 0.77, pocket + 0.24 * (small - 0.5))
    reed = np.exp(-(((shore - (0.63 + 0.88 * local)) / (0.39 + 0.40 * broad)) ** 2)) * (
        0.37 + 0.63 * smooth(0.27, 0.72, local)
    )
    surface = 0.41 + 0.56 * mat + 0.075 * (small - 0.5)
    surface = surface * (1 - reed) + 0.035 * reed
    rgba = np.stack(((np.cos(2 * angle) + 1) / 2, (np.sin(2 * angle) + 1) / 2, surface, bank), axis=-1)
    clear = bank * (0.97 - 0.15 * smooth(6, 11, shore))
    sub = clear[2::4, 2::4]
    rows = []

    def scatter(kind, spacing, prob, seed):
        for rng, px, py in jittered_cells(prob, center, span, spacing, seed):
            iy = int((py - CY + SPAN / 2) / STEP)
            ix = int((px - CX + SPAN / 2) / STEP)
            if (
                rng.random() >= prob[iy, ix]
                or grass[iy, ix] < 0.53
                or water[iy, ix] > 0.39
                or road[iy, ix] > 0.05
            ):
                continue
            if kind == "swath" and shore[iy, ix] < 0.82:
                continue
            sx, sy = px * 100, py * 100
            z = height(sx, sy)
            dx = (height(sx + 12, sy) - height(sx - 12, sy)) / 24
            dy = (height(sx, sy + 12) - height(sx, sy - 12)) / 24
            if math.hypot(dx, dy) > 0.42:
                continue
            style = rng.randrange(4)
            yaw = math.degrees((tangent if kind == "reed" else angle)[iy, ix]) + rng.uniform(-13, 13)
            scale = rng.uniform(0.67, 1.18)
            if kind == "sedge":
                yaw = rng.uniform(0, 360)
                scale *= 0.82 + 0.25 * lush[iy, ix]
            if kind == "runner":
                yaw = (
                    heading[iy, ix]
                    - math.degrees(random.Random(24319 + style * 701).uniform(0, math.tau))
                    + rng.uniform(-24, 24)
                )
                if pockets[iy, ix] < 0.65:
                    style += 4
            rows.append(
                [
                    kind,
                    style,
                    round(sx, 1),
                    round(sy, 1),
                    round(z, 2),
                    round(dx, 4),
                    round(dy, 4),
                    round(scale, 3),
                    round(yaw, 2),
                ]
            )

    upright = smooth(4.8, 7.6, shore) * (0.17 + 0.83 * lush) * smooth(0.29, 0.68, 0.6 * broad + 0.4 * local)
    scatter("sedge", 1.38, bank * upright * 0.59, 3371)
    pockets, heading = sedge_pockets(x, y, rows, small)
    scatter("runner", 0.65, bank * pockets * (0.12 + 0.42 * lush), 32817)
    scatter("reed", 0.63, bank * reed * 0.65, 12972)
    scatter(
        "swath", 0.67, bank * (0.07 + 0.70 * mat) * smooth(1.25, 2.25, shore) * (0.72 + 0.26 * fold), 4203
    )
    return rgba, sub, rows
