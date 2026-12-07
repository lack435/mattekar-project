"""Windblown grass shoulders, intertidal sandstone shelves and loose bluff talus."""

import math
import random
import zlib

import numpy as np
from PIL import Image

from tools.biome.desert_coast_bluffs import (
    GUTTER,
    SPACING,
    blur,
    border_clearance,
    desert_influence,
)
from tools.biome.desert_coast_upper import CATCH
from tools.biome.wetland_fields import noise, smooth

SIDE = 256
HALO = 32


def distance(mask):
    """Bounded distance to a native terrain contour on the padded page."""
    dist = np.where(mask, 0, 19).astype(np.float32)
    for _ in range(math.ceil(19 / SPACING)):
        p = np.pad(dist, 1, mode="edge")
        axis = np.minimum.reduce((p[:-2, 1:-1], p[2:, 1:-1], p[1:-1, :-2], p[1:-1, 2:]))
        diag = np.minimum.reduce((p[:-2, :-2], p[2:, 2:], p[2:, :-2], p[:-2, 2:]))
        dist = np.minimum(
            dist, np.minimum(axis + SPACING, diag + math.sqrt(2) * SPACING)
        )
    return dist


def lobes(x, y, wx, wy):
    a, b = x * wx + y * wy, x * wy - y * wx
    q = b + 1.12 * np.sin(a * 0.28 + b * 0.080) + 0.86 * np.sin(a * 0.54 + b * 0.19)
    q += 1.25 * (noise(x, y, 12.5, 544) - 0.5)
    # Three neighbouring lanes contribute to each sample. Their centres,
    # widths and reach vary in world space on both sides of a landblock seam.
    cell = np.floor(q / 8).astype(int)
    offset = np.full_like(q, -3.65)
    for shift in (-1, 0, 1):
        i = cell + shift
        center = (i + 0.18 + 0.64 * noise(i, 0, 1, 1151)) * 8
        width = 0.9 + 1.65 * noise(i, 0, 1, 1124)
        offset += (6.2 + 5.3 * noise(i, 0, 1, 1126)) * np.exp(
            -0.5 * ((q - center) / width) ** 2
        )
    calm = smooth(0.38, 0.69, noise(x, y, 27, 2236))
    return (
        offset * (1 - calm) + (-1.65 + 2.6 * np.sin(b * 0.089 + a * 0.052 + 0.7)) * calm
    )


def centers(west, south, step, seed):
    # Neighbouring anchors may shed pieces onto our page.
    for j in range(math.floor((south - 12) / step), math.ceil((south + 204) / step)):
        for i in range(math.floor((west - 12) / step), math.ceil((west + 204) / step)):
            rng = random.Random(((i * 73856093) ^ (j * 19349663) ^ seed) & 0xFFFFFFFF)
            x, y = (
                (i + rng.uniform(0.15, 0.85)) * step,
                (j + rng.uniform(0.15, 0.85)) * step,
            )
            if west - 12 <= x < west + 204 and south - 12 <= y < south + 204:
                yield rng, x, y


def build(world, height, word, contacts, footprint, bluff, upper, blocked_words=()):
    if not contacts:
        return None, b"", b""
    west, south = (word >> 8) * 192, -((word & 255) + 1) * 192
    axis = (np.arange(-HALO, SIDE + HALO) + 0.5) * SPACING
    x, y = np.meshgrid(west + axis, south + axis)
    clearance = border_clearance(x, y, word, blocked_words)
    coast = desert_influence(x, y, contacts, 100, 155) * clearance
    if not np.any(coast) and bluff is None:
        return None, b"", b""
    bound = 255 * 192 - 0.76
    xx, yy = np.clip(x, 0.76, bound), np.clip(y, -bound, -0.76)
    grass, sand, water, road = world.weights(
        xx, yy, [(1,), (10,), (16, 17, 18, 19, 20)]
    )
    hit = np.s_[HALO:-HALO, HALO:-HALO]
    cut = HALO - GUTTER
    field, exclusion = None, b""
    pieces = bytearray()

    def index(px, py):
        return math.floor((py - south) / SPACING) + HALO, math.floor(
            (px - west) / SPACING
        ) + HALO

    def place(slot, px, py, yaw, scales, burial, allowed):
        if not (west <= px < west + 192 and south <= py < south + 192):
            return
        j, i = index(px, py)
        bit = math.floor((-py % 192) / 1.5) * 128 + math.floor((px % 192) / 1.5)
        if (
            road[j, i] > 0.01
            or water[j, i] > 0.035
            or not allowed(j, i)
            or (footprint >> bit) & 1
        ):
            return
        elev, ex, wx, sy, ny = height.sample(
            np.clip(np.array([px, px + 0.4, px - 0.4, px, px]), 0.01, bound),
            np.clip(np.array([-py, -py, -py, -py - 0.4, -py + 0.4]), 0.01, bound),
        )
        z = float(elev) * 100 - burial
        if not (math.isfinite(z) and math.isfinite(ex - wx) and math.isfinite(sy - ny)):
            return
        pieces.extend(
            CATCH.pack(
                slot,
                max(0, min(38399, round((px % 192) * 200))),
                max(0, min(38399, round((-py % 192) * 200))),
                z,
                max(-32768, min(32767, round((ex - wx) * 5120))),
                max(-32768, min(32767, round((sy - ny) * 5120))),
                round(yaw / 360 * 65536) % 65536,
                *(max(1, min(65535, round(scale * 256))) for scale in scales),
            )
        )

    if np.any(grass > 0.5) and np.any(sand > 0.5) and coast.any():
        dg, ds = distance(grass > 0.5), distance(sand > 0.5)
        signed = blur((dg - ds + 20) / 40, 1.25) * 40 - 20
        # Exposed east/south shoulders and west-facing town banks comb in
        # different directions, blended from the native grass/sand profile.
        _, gx = np.gradient(blur(sand, 7), SPACING)
        facing = smooth(-0.013, 0.013, gx)
        s = (
            signed
            + facing * lobes(x, y, 0.30, 0.954)
            + (1 - facing) * lobes(x, y, -0.954, -0.30)
        )
        detail = noise(x, y, 4.3, 772)
        s += 0.72 * (detail - 0.5)
        drift = smooth(-0.95, 1.15, s)
        straw = (1 - smooth(1.2, 4.3, abs(s + 0.45))) * (0.62 + 0.38 * detail)
        cover = (
            (1 - smooth(8, 15, np.maximum(dg, ds)))
            * coast
            * smooth(0.80, 0.98, grass + sand)
        )
        cover *= (1 - smooth(0.09, 0.40, water)) * (1 - smooth(0.01, 0.25, road))
        if np.any(cover[hit] > 0.002):
            valid = lambda j, i: cover[j, i] > 0.64
            for rng, px, py in centers(west, south, 5.6, 43612):
                j, i = index(px, py)
                if not valid(j, i) or not -4.5 < s[j, i] < 0.48 or detail[j, i] < 0.27:
                    continue
                yaw = math.degrees(
                    math.atan2(0.954, 0.30)
                    if facing[j, i] > 0.5
                    else math.atan2(-0.30, -0.954)
                )
                ca, sa = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
                bush = rng.random() < 0.23
                if bush:
                    size = rng.uniform(1.53, 2.02)
                    place(
                        5,
                        px,
                        py,
                        rng.uniform(0, 360),
                        (size, size, size * rng.uniform(0.63, 0.77)),
                        1.5,
                        valid,
                    )
                for k in range(rng.randint(2, 4)):
                    u, v = rng.gauss(0.64 if bush else 0, 0.34), rng.gauss(0, 0.24)
                    size = (
                        rng.uniform(0.94, 1.34) if k == 0 else rng.uniform(0.46, 0.92)
                    )
                    place(
                        16,
                        px + u * ca - v * sa,
                        py + u * sa + v * ca,
                        yaw + rng.uniform(-34, 35),
                        (size, size, size * rng.uniform(0.73, 1.04)),
                        1.5,
                        valid,
                    )
                if rng.random() < 0.39:
                    size = rng.uniform(0.66, 1.1)
                    place(
                        rng.choice((17, 18)),
                        px + ca * 1.4,
                        py + sa * 1.4,
                        yaw + rng.uniform(-12, 12),
                        (size, size, 0.85),
                        0,
                        valid,
                    )
                ys, xs = slice(j - 9, j + 10), slice(i - 9, i + 10)
                dx, dy = x[ys, xs] - px, y[ys, xs] - py
                along, across = dx * ca + dy * sa, dy * ca - dx * sa
                tail = np.exp(
                    -(((along - 0.48) / (1.28 + 0.48 * np.tanh(along))) ** 2)
                    - (across / 0.68) ** 2
                )
                straw[ys, xs] = np.maximum(straw[ys, xs], tail * 0.95)
                drift[ys, xs] *= 1 - 0.54 * tail
            chart = np.stack((drift, straw, facing, cover), -1)[cut:-cut, cut:-cut]
            field = Image.fromarray(np.uint8(np.clip(chart, 0, 1) * 255 + 0.5))
            trim = np.where(
                cover[hit] >= 170 / 255,
                np.where(
                    (drift + 0.42 * straw)[hit] >= 0.74,
                    255,
                    np.where(straw[hit] >= 142 / 255, 204, 0),
                ),
                0,
            )
            trim = np.uint8(trim.reshape(128, 2, 128, 2).mean(axis=(1, 3)) + 0.5)[::-1]
            if trim.any():
                exclusion = zlib.compress(trim.tobytes())

    if upper is not None:
        beds = np.asarray(upper).copy()
        ux, uy = x[cut:-cut, cut:-cut], y[cut:-cut, cut:-cut]
        reach = desert_influence(x, y, contacts, 36, 60) * clearance
        clean = lambda j, i: sand[j, i] > 0.94 and reach[j, i] > 0.1
        for rng, px, py in centers(west, south, 34, 6337):
            j, i = index(px, py)
            if (
                not clean(j, i)
                or rng.random() > 0.60 * reach[j, i]
                or water[j, i] > 0.03
                or road[j, i] > 0.01
            ):
                continue
            yaw, size = rng.uniform(-180, 180), rng.uniform(0.72, 1.28)
            ca, sa = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
            dx, dy = ux[0] - px, uy[:, 0] - py
            xs = np.flatnonzero(abs(dx) < 10)
            ys = np.flatnonzero(abs(dy) < 10)
            if len(xs) and len(ys):
                col, row = slice(xs[0], xs[-1] + 1), slice(ys[0], ys[-1] + 1)
                u = dx[col] * ca + dy[row, None] * sa
                v = dy[row, None] * ca - dx[col] * sa
                lip = np.exp(
                    -(((u - 0.7 * size) / (3.7 * size)) ** 2)
                    - ((v + 0.9 * size) / (1.62 * size)) ** 2
                )
                scour = np.exp(
                    -((u / (3.10 * size)) ** 2)
                    - ((v - 1.04 * size) / (0.65 * size)) ** 2
                )
                for c, mask in enumerate((0.85 * lip, 0.90 * lip, 0.81 * scour)):
                    beds[row, col, c] = np.maximum(
                        beds[row, col, c], np.uint8(mask * 255 + 0.5)
                    )
            place(19, px, py, yaw, (size, size * 1.14, size * 1.08), 8, clean)
            place(
                19,
                px + 3.16 * size * ca - 0.55 * sa,
                py + 3.16 * size * sa + 0.55 * ca,
                yaw + 38,
                (size * 0.47, size * 0.73, size * 0.67),
                9,
                clean,
            )
            for _ in range(rng.randint(56, 88)):
                a, b = rng.gauss(0.30, 1.39) * size, rng.gauss(1.02, 0.40) * size
                q = rng.triangular(3.2, 20, 7.2)
                place(
                    7 + rng.randrange(9),
                    px + ca * a - sa * b,
                    py + sa * a + ca * b,
                    rng.uniform(0, 360),
                    (q, q * rng.uniform(0.69, 1.02), q * rng.uniform(0.50, 0.91)),
                    -q * 0.012,
                    clean,
                )
        upper.paste(Image.fromarray(beds))
    if bluff is not None:
        # Sample slope/rock/cap at the group's anchor in its native terrain.
        rock, cap, _ = world.weights(xx, yy, [(0, 12, 13), (13,)])
        h = height.sample(xx, -yy)
        gy, gx = np.gradient(h, SPACING)
        slope = blur(np.arctan(np.hypot(gx, gy)) * 2 / np.pi, 2.8)
        reach = desert_influence(x, y, contacts, 85, 196) * clearance
        valid = lambda j, i: (
            rock[j, i] * reach[j, i] > 0.16 and slope[j, i] < 0.43 and h[j, i] > 2
        )
        for rng, px, py in centers(west, south, 15, 47392):
            j, i = index(px, py)
            if (
                rock[j, i] * reach[j, i] < 0.5
                or not 0.13 < slope[j, i] < 0.36
                or cap[j, i] > 0.27
                or h[j, i] < 3
            ):
                continue
            yaw = math.atan2(gy[j, i], gx[j, i])
            ca, sa = math.cos(yaw), math.sin(yaw)
            for k in range(rng.randrange(7, 38)):
                a, b = rng.gauss(0, 2.5), rng.gauss(0, 1)
                d = (
                    rng.uniform(0.55, 1.7)
                    if k == 0 and rng.random() < 0.60
                    else rng.uniform(0.08, 0.69) ** 1.22
                )
                z = d / 3
                place(
                    rng.randrange(20, 24),
                    px + a * ca - b * sa,
                    py + a * sa + b * ca,
                    rng.uniform(0, 360),
                    (z, z * rng.uniform(0.6, 0.98), z * rng.uniform(0.32, 0.69)),
                    d * rng.uniform(2, 8),
                    valid,
                )
    return field, exclusion, bytes(pieces)
