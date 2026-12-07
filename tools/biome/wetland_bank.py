"""Creeping shoreline pockets on freshwater marsh and mud."""

import math
import random

import numpy as np

from tools.biome.wetland_fields import STEP, jittered_cells, noise, smooth, sedge_pockets, shore_distance


def build(world, center, span, region=None):
    height = world.height
    CX, CY = center
    SPAN = span
    RES = round(span / STEP)
    axis = (np.arange(RES) + 0.5) * STEP - SPAN / 2
    x, y = np.meshgrid(axis + CX / 100, axis + CY / 100)
    mud, water, road = world.weights(x, y, ((4, 5), (16, 17)))
    if not np.any(water > 0.015) or not np.any(mud > 0.24):
        return np.zeros((RES, RES, 4)), np.zeros((RES, RES))[1::4, 1::4], []
    dist = shore_distance(water)
    broad = noise(x, y, 6.8, 41723)
    drift = noise(x, y, 3.4, 9862)
    fine = noise(x, y, 0.98, 7149)
    bend = noise(x, y, 12.0, 62141)
    edge = np.minimum.reduce([x - x.min(), x.max() - x, y - y.min(), y.max() - y])
    extent = smooth(1, 9, edge)
    if region is not None:
        extent *= region.coverage(x, y)
    eligible = (
        smooth(0.24, 0.82, mud) * (1 - smooth(0.15, 0.5, water)) * (1 - smooth(0.035, 0.24, road)) * extent
    )
    # Mats follow the upper strandline in scallops, leaving an open lane of silt.
    low = 3.6 + 2.7 * (bend - 0.5) + 1.55 * (drift - 0.5)
    high = 10.6 + 3.7 * (broad - 0.5)
    zone = smooth(low - 0.95, low + 0.55, dist) * (1 - smooth(high - 2.0, high + 2.4, dist))
    finger = noise(x + 0.75 * (fine - 0.5), y + 0.9 * (drift - 0.5), 2.2, 57321)
    clusters = 0.58 * broad + 0.25 * drift + 0.17 * finger + 0.27 * (fine - 0.5)
    old_mat = eligible * zone * smooth(0.30, 0.60, clusters)
    # Short sections of washed-up reed at different offsets from the water, with long gaps.
    ridge = 0.92 + 0.56 * drift + 0.47 * (bend - 0.5) + 0.28 * (fine - 0.5)
    pocket = 0.31 + 0.69 * smooth(0.20, 0.69, 0.52 * drift + 0.48 * broad)
    strand = eligible * np.exp(-(((dist - ridge) / (0.62 + 0.54 * broad)) ** 2)) * pocket
    apron = (
        eligible
        * np.exp(-(((dist - (ridge + 0.85 + 1.1 * drift)) / (0.63 + 0.72 * broad)) ** 2))
        * smooth(0.45, 0.77, 0.54 * broad + 0.46 * drift)
    )
    deposit = np.maximum(strand, apron * 0.71)
    # Sample this undirected shoreline axis at each texture chart's anchor.
    # A flat inland cell can use the default axis: it carries no stranded reeds.
    blurred = np.pad(dist, 4, mode="edge")
    blurred = sum(blurred[j : j + RES, i : i + RES] for j in range(0, 9, 2) for i in range(0, 9, 2)) / 25
    north, east = np.gradient(blurred, STEP)
    axis_angle = (np.arctan2(east, -north) + math.pi / 2) % math.pi - math.pi / 2
    rows = []

    def sample(arr, px, py):
        ix = int((px - CX / 100 + SPAN / 2) / STEP)
        iy = int((py - CY / 100 + SPAN / 2) / STEP)
        return float(arr[iy, ix])

    def place(kind, spacing, weights, density, flow=None):
        gy, gx = np.gradient(dist, STEP)
        seed = {"runner": 75603, "sedge": 6203, "reed": 9457, "leaf": 37519, "branch": 36120}[kind]
        for rng, px, py in jittered_cells(weights, center, span, spacing, seed):
            prob = sample(weights, px, py)
            if prob < 0.004 or rng.random() >= min(1, prob * density):
                continue
            if sample(mud, px, py) < 0.50 or sample(water, px, py) > 0.42:
                continue
            xx, yy = px * 100, py * 100
            z = height(xx, yy)
            dx = (height(xx + 12, yy) - height(xx - 12, yy)) / 24
            dy = (height(xx, yy + 12) - height(xx, yy - 12)) / 24
            if math.hypot(dx, dy) > 0.49:
                continue
            scale = rng.uniform(0.65, 1.24)
            angle = rng.uniform(0, 360)
            if kind in ("reed", "branch"):
                angle = math.degrees(math.atan2(sample(gx, px, py), -sample(gy, px, py))) + rng.uniform(
                    -20, 20
                )
            style = rng.randrange(4)
            support = sample(flow[0], px, py) if flow is not None else 0
            if support > 0.09:
                # Rotate the mesh's leading stem into the outward flow of the bed.
                axis = math.degrees(random.Random(24319 + style * 701).uniform(0, math.tau))
                angle = sample(flow[1], px, py) - axis + rng.uniform(-19, 19)
                if support < 0.73:
                    style += 4
            rows.append(
                [
                    kind,
                    style,
                    round(xx, 1),
                    round(yy, 1),
                    round(z, 2),
                    round(dx, 4),
                    round(dy, 4),
                    round(scale, 3),
                    round(angle, 2),
                ]
            )

    place("sedge", 1.12, old_mat**2 * smooth(0.16, 0.76, drift), 0.39)
    pocket_cover, heading = sedge_pockets(x, y, rows, fine)
    # A few disconnected islands can establish between tussocks. Their margins
    # and the toes of the rooted beds share one field with the modeled leaves.
    satellite = smooth(0.46, 0.76, clusters + 0.28 * (finger - 0.5)) * 0.68
    margin = smooth(low - 1.60, low + 0.17, dist) * (1 - smooth(high - 1.5, high + 2.2, dist))
    mat = eligible * margin * np.maximum(satellite, pocket_cover)
    field = np.stack(
        (mat, deposit, axis_angle / math.pi + 0.5, eligible * (1 - smooth(12, 17, dist))), axis=-1
    )
    # Let bare silt show through the new openings, even beneath stock upland grass.
    clearance_mat = np.maximum(old_mat, mat)
    halo = np.pad(clearance_mat, 4, mode="edge")
    halo = np.maximum.reduce(
        [
            halo[j : j + RES, i : i + RES]
            for j, i in ((0, 4), (2, 2), (4, 0), (6, 6), (8, 4), (4, 8), (2, 6), (6, 2))
        ]
    )
    clearance = (
        eligible
        * (1 - smooth(11, 15, dist))
        * np.maximum.reduce([0.22 + 0.64 * (1 - smooth(2, 6, dist)), clearance_mat, 0.91 * halo])
    )
    sub = clearance[1::4, 1::4]
    place("runner", 0.42, mat * (0.53 + 0.62 * smooth(0.25, 0.73, finger)), 0.80, (pocket_cover, heading))
    place("reed", 0.53, strand * pocket, 1.04)
    place("branch", 2.4, deposit, 0.43)
    place("leaf", 0.48, np.maximum(0.81 * deposit, 0.45 * old_mat) * (0.50 + 0.64 * finger), 1.02)
    return field, sub, rows
