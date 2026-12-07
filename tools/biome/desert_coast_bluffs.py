"""Select rock faces above native desert beaches, including adjacent landblocks."""

import numpy as np
from PIL import Image, ImageFilter

from tools.biome.wetland_fields import smooth

SPACING = 0.75
HALO = 24
GUTTER = 2
MAX_REACH = 196.0


def _block_contacts(terrain, word):
    """World-metre midpoints where yellow sand meets salt water inside one landblock."""
    record = terrain.record(word)
    if record is None:
        return []
    types = (record[1] >> 2) & 31
    sea = np.isin(types, (18, 19, 20))
    if not sea.any():
        return []
    sand = types == 10
    if not sand.any():
        return []
    bx, by = divmod(word, 256)
    contacts = []
    for di, dj in ((1, 0), (0, 1)):
        wet = sea[dj : dj + 8, di : di + 8]
        dry = sand[dj : dj + 8, di : di + 8]
        j, i = np.nonzero((sand[:8, :8] & wet) | (sea[:8, :8] & dry))
        contacts.extend(
            zip((bx * 8 + i + 0.5 * di) * 24.0, -(by * 8 + j + 0.5 * dj) * 24.0)
        )
    return contacts


def discover_words(terrain, blocked_words=()):
    """Discover all non-sea landblocks within 196 m of yellow sand meeting salt water."""
    blocked = set(blocked_words)
    contacts_by_block = {}
    for bx in range(255):
        for by in range(255):
            word = (bx << 8) | by
            pts = _block_contacts(terrain, word)
            if pts:
                contacts_by_block[word] = np.asarray(pts, dtype=np.float64)
    candidates = set()
    for word in contacts_by_block:
        bx, by = divmod(word, 256)
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                x, y = bx + dx, by + dy
                if 0 <= x < 255 and 0 <= y < 255:
                    target = (x << 8) | y
                    if target not in blocked:
                        candidates.add(target)
    reach2 = MAX_REACH * MAX_REACH
    words = []
    for word in sorted(candidates):
        record = terrain.record(word)
        if record is None:
            continue
        types = (record[1] >> 2) & 31
        if np.all(np.isin(types, (18, 19, 20))):
            continue
        bx, by = divmod(word, 256)
        west, south = bx * 192.0, -(by + 1) * 192.0
        within = False
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                pts = contacts_by_block.get(((bx + dx) << 8) | (by + dy))
                if pts is None:
                    continue
                px = np.maximum(0.0, np.maximum(west - pts[:, 0], pts[:, 0] - (west + 192.0)))
                py = np.maximum(0.0, np.maximum(south - pts[:, 1], pts[:, 1] - (south + 192.0)))
                if float((px * px + py * py).min()) <= reach2:
                    within = True
                    break
            if within:
                break
        if within:
            words.append(word)
    return words


def border_clearance(x, y, word, blocked_words, inner=4.0, outer=56.0):
    """Smoothly fade coastal fields to zero before any neighbouring blocked landblock."""
    if not blocked_words:
        return 1.0
    bx, by = divmod(word, 256)
    neighbours = [
        ((bx + ox) * 192.0, -(by + oy + 1) * 192.0)
        for ox in (-1, 0, 1)
        for oy in (-1, 0, 1)
        if (ox or oy)
        and 0 <= bx + ox < 255
        and 0 <= by + oy < 255
        and (((bx + ox) << 8) | (by + oy)) in blocked_words
    ]
    if not neighbours:
        return 1.0
    d2 = np.full(x.shape, outer * outer, dtype=np.float64)
    for west, south in neighbours:
        dx = np.maximum(0.0, np.maximum(west - x, x - (west + 192.0)))
        dy = np.maximum(0.0, np.maximum(south - y, y - (south + 192.0)))
        d2 = np.minimum(d2, dx * dx + dy * dy)
    return smooth(inner, outer, np.sqrt(d2))


def beach_contacts(terrain, word):
    """World-metre midpoints where yellow sand actually meets salt water."""
    bx, by = divmod(word, 256)
    contacts = []
    # A 196 m reach may extend just beyond the neighbouring 192 m block.
    for x in range(max(0, bx - 2), min(255, bx + 3)):
        for y in range(max(0, by - 2), min(255, by + 3)):
            record = terrain.record(x * 256 + y)
            if record is None:
                continue
            types = (record[1] >> 2) & 31
            sea = np.isin(types, (18, 19, 20))
            sand = types == 10
            for di, dj in ((1, 0), (0, 1)):
                wet = sea[dj : dj + 8, di : di + 8]
                dry = sand[dj : dj + 8, di : di + 8]
                j, i = np.nonzero((sand[:8, :8] & wet) | (sea[:8, :8] & dry))
                contacts.extend(
                    zip((x * 8 + i + 0.5 * di) * 24, -(y * 8 + j + 0.5 * dj) * 24)
                )
    return contacts


def desert_influence(x, y, contacts, inner, outer):
    # Sample on a globally aligned 6 m grid. This is a broad fade, shared
    # across pages; the waterline itself uses the native 24 m control vertices.
    ix = np.floor(x[0] / 6).astype(int)
    iy = np.floor(y[:, 0] / 6).astype(int)
    sx, sy = np.meshgrid(
        np.arange(ix.min(), ix.max() + 2) * 6, np.arange(iy.min(), iy.max() + 2) * 6
    )
    distance2 = np.full(sx.shape, outer**2)
    for px, py in contacts:
        distance2 = np.minimum(distance2, (sx - px) ** 2 + (sy - py) ** 2)
    field = 1 - smooth(inner, outer, np.sqrt(distance2))
    fx, fy = x[0] / 6 - ix, (y[:, 0] / 6 - iy)[:, None]
    i, j = ix - ix.min(), (iy - iy.min())[:, None]
    return ((1 - fx) * field[j, i] + fx * field[j, i + 1]) * (1 - fy) + (
        (1 - fx) * field[j + 1, i] + fx * field[j + 1, i + 1]
    ) * fy


def blur(values, radius):
    channel = Image.fromarray(np.uint8(np.clip(values, 0, 1) * 255 + 0.5))
    return np.asarray(channel.filter(ImageFilter.GaussianBlur(radius))) / 255.0


def build(world, height, word, contacts, blocked_words=()):
    if not contacts:
        return None
    count = round(192 / SPACING)
    axis = (np.arange(-HALO, count + HALO) + 0.5) * SPACING
    x, y = np.meshgrid((word >> 8) * 192 + axis, -((word & 255) + 1) * 192 + axis)
    influence = desert_influence(x, y, contacts, 85.0, 196.0) * border_clearance(
        x, y, word, blocked_words
    )
    if not np.any(influence):
        return None
    # Sampling just inside the map avoids querying a neighbour beyond the world.
    x = np.clip(x, 0.76, 255 * 192 - 0.76)
    y = np.clip(y, -255 * 192 + 0.76, -0.76)
    bare, cap, sand, stony, grass, road = world.weights(
        x, y, [(0,), (13,), (10,), (12,), (1, 9)]
    )
    rock = np.clip(bare + cap, 0, 1)
    if not (rock.any() or stony.any()):
        return None
    apron = blur(rock, 5.4) * sand * (1 - smooth(0.45, 0.9, grass))
    weight = np.clip(rock * 1.15 + apron * 0.83 + stony, 0, 1) * (1 - road) * influence
    inner = np.s_[HALO:-HALO, HALO:-HALO]
    if not np.any(weight[inner] > 0.5 / 255):
        return None
    # Fit a six-metre baseline to the native terrain, then feather the
    # triangle transitions before selecting ledge vs. talus material.
    gx = (
        height.sample(np.minimum(x + 3, 255 * 192 - 0.01), -y)
        - height.sample(np.maximum(x - 3, 0.01), -y)
    ) / 6
    gy = (
        height.sample(x, np.minimum(-y + 3, 255 * 192 - 0.01))
        - height.sample(x, np.maximum(-y - 3, 0.01))
    ) / 6
    slope = blur(np.arctan(np.hypot(gx, gy)) * (2 / np.pi), 2.8)
    cut = HALO - GUTTER
    field = np.stack((weight, slope, cap, stony), axis=-1)[cut:-cut, cut:-cut]
    return Image.fromarray(np.uint8(np.clip(field, 0, 1) * 255 + 0.5))
