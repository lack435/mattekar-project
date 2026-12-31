"""Sparse desert pavement colonies for the family dressing stream.

Coordinates are block-local centimetres. Only the testing and record-writing step
reads height. The renderer must resample each member against its visible terrain.
"""
from __future__ import annotations

import math
import random
import struct

from tools.biome import contracts_v1 as contracts, family_v1 as family, production_v1 as production
from tools.biome.family_dressing_format_v1 import BLOCK_CM
from tools.biome.family_dressing_placement_v1 import _footprints_clear, _scale_code


BLOCK_THRESHOLD = 84
MAX_ATTEMPTS = 4
_SIDE = 204
_DOMAIN = "desert-pavement"
_CORNERS = ((0, 0), (1, 0), (1, 1), (0, 1))


def _contour(bits, rng):
    """Rotate the matching edge mesh. Shared corner decisions keep seams continuous."""
    if sum(bits) == 1:
        variants, mask = (9, 10), (1, 0, 0, 0)
    elif sum(bits) == 3:
        variants, mask = (11, 12), (1, 1, 0, 1)
    elif bits[0] == bits[2]:
        variants, mask = (13,), (1, 0, 1, 0)
    else:
        variants, mask = (6, 7, 8), (1, 0, 0, 1)
    turn = next(i for i in range(4) if bits[i:] + bits[:i] == mask)
    return rng.choice(variants), turn


def _spread(rng, cx, cy, occupied):
    # Work in east/south, as on the mesh. Mirror Y and yaw for landblock records.
    angle = rng.uniform(-.23, .23)
    theta = round(angle * 32768 / math.tau)
    angle = theta * math.tau / 32768
    co = math.cos(angle)
    si = math.sin(angle)
    width = rng.uniform(2.5, 4.68)
    depth = width * rng.uniform(.58, .87)
    phase = rng.uniform(0, math.tau)
    phase2 = rng.uniform(0, math.tau)

    def position(u, v):
        return (cx + round(_SIDE * (co * u - si * v)),
                cy - round(_SIDE * (si * u + co * v)))

    corners = set()
    for j in range(-4, 5):
        for i in range(-5, 6):
            x, y = position(i, j)
            along = i / width
            across = (j + .46 * math.sin(i * .9 + phase)) / depth
            reach = 1 + .18 * math.sin(j * 2.47 + phase2) + .13 * math.cos(i * .89 + j * 2.7)
            # Thin bare fingers entering from opposing sides.
            if (j == 1 and i > width * .38) or (j == -1 and i < -width * .56):
                continue
            if along * along + across * across < reach and not occupied(x, y, 154):
                corners.add((i, j))
    if len(corners) < max(7, width * depth * 1.85):
        return []
    # Do not leave a square hole around an obstacle. Suppress all four corners
    # of its cell first, so adjacent cells also recede towards it.
    cells = {(i - a, j - b) for i, j in corners for a, b in _CORNERS}
    for i, j in sorted(cells):
        if occupied(*position(i + .5, j + .5), 153):
            corners.difference_update((i + a, j + b) for a, b in _CORNERS)
    if len(corners) < 7:
        return []
    cells = {(i - a, j - b) for i, j in corners for a, b in _CORNERS}
    members = []
    placed = {}
    for i, j in sorted(cells):
        bits = tuple(int((i + a, j + b) in corners) for a, b in _CORNERS)
        if sum(bits) == 4:
            mix = math.sin(.77 * i + .53 * j + phase) + .68 * math.sin(.97 * j + phase2)
            band = 0 if mix < -.47 else 2 if mix > .51 else 4
            mesh = band + rng.randrange(2)
            turn = rng.randrange(4)
        else:
            mesh, turn = _contour(bits, rng)
        # Adjacent copies cannot share both shape and rotation.
        nearby = {placed.get((i - 1, j)), placed.get((i, j - 1))}
        if (mesh, turn) in nearby:
            if sum(bits) == 4:
                turn = next(t for t in ((turn + 2) % 4, (turn + 1) % 4) if (mesh, t) not in nearby)
            elif mesh != 13:
                options = (6, 7, 8) if sum(bits) == 2 else ((9, 10) if sum(bits) == 1 else (11, 12))
                mesh = next((m for m in options if (m, turn) not in nearby), mesh)
        placed[i, j] = mesh, turn
        x, y = position(i + .5, j + .5)
        yaw = (-theta - 8192 * turn + 16384) % 32768 - 16384
        members.append((mesh, x, y, yaw, 1.))
    # Separate downwind fans of grit, with enough space for the windward toe.
    fans = [(i, j) for i in range(1, 6) for j in range(-4, 4)
            if (i, j) not in cells and ((i - 2, j) in cells or (i - 1, j) in cells)]
    rng.shuffle(fans)
    added = []
    for i, j in fans:
        if any((i - u)**2 + (j - v)**2 < 5 for u, v in added):
            continue
        x, y = position(i + .5, j + .5)
        if not occupied(x, y, 153):
            members.append((rng.choice((14, 15)), x, y, -theta, rng.uniform(.64, .94)))
            added.append((i, j))
        if len(added) == 3:
            break
    return members


def _in_drainage(block, x, y):
    # A dry gully between two rising banks can still be classified as sand.
    z = production._position_height(block, x, y)
    for a, b in ((1750, 0), (0, 1750), (1237, 1237), (1237, -1237)):
        if min(production._position_height(block, x + a, y + b),
               production._position_height(block, x - a, y - b)) > z + 61:
            return True
    return False


def _supported(block, patch, parent, scenery, control, destinations):
    checked = set()
    scale = control.resolution
    run = production.CELL_CENTIMETERS
    limit = (run * math.tan(math.radians(5))) ** 2
    for _, x, y, _, _ in patch:
        if min(x, y, BLOCK_CM - x, BLOCK_CM - y) < 1800:
            return False
        if not _footprints_clear(scenery, x, y, 680):
            return False
        if any((x - u)**2 + (y - v)**2 < 1550**2 for u, v in destinations):
            return False
        if _in_drainage(block, x, y):
            return False
        gradient = production._terrain_gradient(block, x, y)
        if sum(rise * rise for rise in gradient) > limit:
            return False
        # A thin relief layer cannot straddle two different terrain planes.
        for a in (-155, 0, 155):
            for b in (-155, 0, 155):
                if not parent.admits(x + a, y + b):
                    return False
                if production._terrain_gradient(block, x + a, y + b) != gradient:
                    return False
        # Every touched texel, including the road and water feathers.
        for u in range((x - 155) * scale // BLOCK_CM, (x + 155) * scale // BLOCK_CM + 1):
            for v in range((y - 155) * scale // BLOCK_CM, (y + 155) * scale // BLOCK_CM + 1):
                if (u, v) in checked:
                    continue
                checked.add((u, v))
                if (family.classify(control, block.word, u, v).dominant != family.DESERT
                        or production._coverage_road_masked(control, block.word, u, v)
                        or production._coverage_water_bank_masked(control, block.word, u, v)):
                    return False
    return True


def pavement_rows(block, parent, scenery, control, destinations, occupied, kit_index, species):
    """At most one spread per selected landblock. Return ordinary family records."""
    digest = contracts._domain_hash(_DOMAIN, production.EXPECTED_SOURCE, struct.pack("<I", block.word))
    if digest[0] >= BLOCK_THRESHOLD or block.flags:
        return [], 0
    rng = random.Random(digest)
    for attempt in range(1, MAX_ATTEMPTS + 1):
        cx = rng.randrange(3400, BLOCK_CM - 3400)
        cy = rng.randrange(3400, BLOCK_CM - 3400)
        patch = _spread(rng, cx, cy, occupied)
        if patch and _supported(block, patch, parent, scenery, control, destinations):
            return [(kit_index, species[i], x, y, production._position_height(block, x, y),
                     yaw, _scale_code(s)) for i, x, y, yaw, s in patch], attempt
    return [], MAX_ATTEMPTS
