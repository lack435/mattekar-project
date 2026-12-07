"""Wind-worked sand, shingle pockets and rooted catches above the desert swash."""

import math
import random
import struct

import numpy as np
from PIL import Image

from tools.biome.desert_coast_bluffs import (
    GUTTER,
    SPACING,
    blur,
    border_clearance,
    desert_influence,
)
from tools.biome.wetland_fields import noise, smooth

# East/south wind direction of the accepted upper-beach study.
WIND = (-0.954, -0.30)
CELL = 14.0
HALO = 40
# Slot, local east/north half-cm, absolute z cm, east/south slopes, yaw, XYZ scale.
CATCH = struct.Struct("<BHHfhhHHHH")


def build(world, height, word, contacts, footprint, blocked_words=()):
    if not contacts:
        return None, b""
    west, south = (word >> 8) * 192, -((word & 255) + 1) * 192
    side = round(192 / SPACING)
    axis = (np.arange(-HALO, side + HALO) + 0.5) * SPACING
    x, y = np.meshgrid(west + axis, south + axis)
    coast = desert_influence(x, y, contacts, 92.0, 155.0) * border_clearance(
        x, y, word, blocked_words
    )
    if not np.any(coast):
        return None, b""
    edge = 255 * 192 - 0.76
    xx, yy = np.clip(x, 0.76, edge), np.clip(y, -edge, -0.76)
    sand, water, road = world.weights(xx, yy, [(10,), (16, 17, 18, 19, 20)])
    if not sand.any():
        return None, b""
    slope_x = (
        height.sample(np.minimum(xx + 1, edge), -yy)
        - height.sample(np.maximum(xx - 1, 0.76), -yy)
    ) * 0.5
    slope_y = (
        height.sample(xx, np.maximum(-yy - 1, 0.76))
        - height.sample(xx, np.minimum(-yy + 1, edge))
    ) * 0.5
    exposure = 1 - smooth(0.34, 0.61, np.hypot(slope_x, slope_y))
    cover = (
        smooth(0.49, 0.94, sand)
        * coast
        * exposure
        * (1 - smooth(0.01, 0.17, road))
        * (1 - smooth(0.012, 0.50, blur(water, 4.8)))
    )
    inner = np.s_[HALO:-HALO, HALO:-HALO]
    if not np.any(cover[inner] > 0.002):
        return None, b""

    wx, wy = WIND
    a, b = x * wx + y * wy, -x * wy + y * wx
    field = 0.63 * noise(a * 0.77, b * 1.36, 10.7, 452) + 0.37 * noise(
        a * 0.58, b * 1.62, 4.1, 296
    )
    drifts = smooth(0.27, 0.68, field)
    lag = 0.73 * smooth(
        0.48, 0.76, 0.64 * noise(a * 0.55, b * 1.71, 5.7, 47) + 0.36 * (1 - field)
    )
    lee = np.zeros_like(x)
    low_beach = desert_influence(x, y, contacts, 20, 43)
    pieces = bytearray()

    def sample(px, py):
        return (
            math.floor((py - south) / SPACING) + HALO,
            math.floor((px - west) / SPACING) + HALO,
        )

    def deposit(slot, px, py, size, width, rise, yaw, burial=0.0):
        if not (west <= px < west + 192 and south <= py < south + 192):
            return
        j, i = sample(px, py)
        if cover[j, i] < 0.68 or road[j, i] > 0.01:
            return
        bit = math.floor((-py % 192) / 1.5) * 128 + math.floor((px % 192) / 1.5)
        if (footprint >> bit) & 1:
            return
        z = float(height.sample(px, -py)) * 100 - burial
        if not math.isfinite(z):
            return
        pieces.extend(
            CATCH.pack(
                slot,
                max(0, min(38399, round((px % 192) * 200))),
                max(0, min(38399, round((-py % 192) * 200))),
                z,
                max(-32768, min(32767, round(slope_x[j, i] * 4096))),
                max(-32768, min(32767, round(slope_y[j, i] * 4096))),
                round(yaw / 360 * 65536) % 65536,
                max(1, min(65535, round(size * 256))),
                max(1, min(65535, round(width * 256))),
                max(1, min(65535, round(rise * 256))),
            )
        )

    for iy in range(
        math.floor((south - 16) / CELL), math.floor((south + 208) / CELL) + 1
    ):
        for ix in range(
            math.floor((west - 16) / CELL), math.floor((west + 208) / CELL) + 1
        ):
            rng = random.Random(
                ((ix * 73856093) ^ (iy * 19349663) ^ 23455) & 0xFFFFFFFF
            )
            px, py = (
                (ix + 0.08 + 0.84 * rng.random()) * CELL,
                (iy + 0.08 + 0.84 * rng.random()) * CELL,
            )
            if not (west - 16 <= px <= west + 208 and south - 16 <= py <= south + 208):
                continue
            j, i = sample(px, py)
            if cover[j, i] < 0.82 or rng.random() > 0.31 + 0.36 * drifts[j, i]:
                continue
            # Catches interrupt the wind in small colonies. Use a padded area
            # for the lee tongue, but emit each object only on its owning page.
            size = rng.uniform(0.76, 1.50) * (1.0 + 0.32 * drifts[j, i])
            yaw = math.degrees(math.atan2(wy, wx)) + rng.uniform(-18, 18)
            ca, sa = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
            typ = rng.random()
            wood = typ < 0.52 * low_beach[j, i] + 0.045
            plant = not wood and typ < 0.83 and low_beach[j, i] < 0.86
            ys = slice(max(j - 20, 0), min(j + 21, len(axis)))
            xs = slice(max(i - 20, 0), min(i + 21, len(axis)))
            rx, ry = x[ys, xs] - px, y[ys, xs] - py
            down, across = rx * ca + ry * sa, ry * ca - rx * sa
            tail = np.exp(
                -(((down - 1.65 * size) / (3.45 * size)) ** 2)
                - (across / (0.99 * size)) ** 2
            )
            hollow = np.exp(
                -(((down + 0.73 * size) / (2.48 * size)) ** 2)
                - ((across - 0.61 * size) / (0.82 * size)) ** 2
            )
            lee[ys, xs] = np.maximum(lee[ys, xs], tail * (0.96 if plant else 0.60))
            lag[ys, xs] = np.maximum(lag[ys, xs], hollow * (0.61 if plant else 0.94))
            if plant:
                bush = rng.random() < 0.62
                if bush:
                    deposit(
                        5,
                        px,
                        py,
                        size * 1.56,
                        size * 1.38,
                        size * 1.21,
                        yaw + rng.uniform(30, 170),
                        2.4,
                    )
                for k in range(rng.randint(3, 7)):
                    dx, dy = rng.gauss(0.30, 0.89) * size, rng.gauss(0, 0.53) * size
                    scale = size * (
                        rng.uniform(1.34, 1.67) if k == 0 else rng.uniform(0.48, 1.0)
                    )
                    deposit(
                        6,
                        px + ca * dx - sa * dy,
                        py + sa * dx + ca * dy,
                        scale * 1.16,
                        scale,
                        scale * 0.91,
                        yaw + rng.uniform(-38, 38),
                        1.5,
                    )
            if wood:
                for k in range(rng.randint(2, 4)):
                    dx, dy = (
                        (0.0, 0.0)
                        if k == 0
                        else (rng.gauss(0.6, 0.76), rng.gauss(0, 0.46))
                    )
                    scale = size * (1.14 if k == 0 else rng.uniform(0.28, 0.68))
                    deposit(
                        rng.randrange(4),
                        px + ca * dx - sa * dy,
                        py + sa * dx + ca * dy,
                        scale,
                        scale * 0.90,
                        scale * 0.84,
                        yaw + rng.uniform(-34, 34),
                        0.85,
                    )
                if rng.random() < 0.42:
                    deposit(
                        4,
                        px + 0.60 * ca,
                        py + 0.60 * sa,
                        size * 0.72,
                        size * 0.64,
                        size * 0.54,
                        yaw + 32,
                        0.65,
                    )
            if not plant or rng.random() < 0.23:
                for k in range(rng.randint(14, 37)):
                    dx, dy = rng.gauss(0.40, 1.08) * size, rng.gauss(0.30, 0.39) * size
                    scale = rng.triangular(2.4, 11.6, 5.4)
                    deposit(
                        7 + rng.randrange(9),
                        px + ca * dx - sa * dy,
                        py + sa * dx + ca * dy,
                        scale,
                        scale * rng.uniform(0.71, 1.12),
                        scale * 0.85,
                        rng.uniform(0, 360),
                        -0.025 * scale,
                    )
    cut = HALO - GUTTER
    bed = np.stack((np.maximum(drifts, lee * 0.94), lee, lag, cover), -1)[
        cut:-cut, cut:-cut
    ]
    return Image.fromarray(np.uint8(np.clip(bed, 0, 1) * 255 + 0.5)), bytes(pieces)
