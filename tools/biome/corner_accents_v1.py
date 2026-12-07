"""Temperate forest-accent colonies: the stream and rules of the world kit
kit/temperate-forest-accent (ADR 0049 P4; family_dressing_compositions_v1).

The temperate corner around 0xAEAD composed these by hand and in a 3x3 macro trial; the
trial's rule is now the recipe a ground-cover region plants anywhere. Each species throws its
own colonies, so a mushroom colony reads on its own rather than as a repeated stamp.
"""
import math
import random

MACRO_ORDINAL_BASE = 4096
MACRO_SPECIES_STRIDE = 4096
# Colony attempts per species and landblock; habitat and footprint checks thin these further,
# and the fantasy plants remain uncommon.
MACRO_POCKET_ATTEMPTS = (150, 90, 26, 90, 60, 60, 55, 36, 14, 22)
SPECIES = ("species/forest-tall-fern", "species/forest-moss-rock",
           "species/forest-mushrooms", "species/forest-fallen-twigs",
           "species/herb-yarrow", "species/herb-comfrey", "species/herb-mugwort",
           "species/herb-ginseng", "species/herb-shadowroot", "species/herb-soulweed")
RADII_CM = (174, 90, 44, 90, 50, 50, 50, 50, 50, 50)
# Visual openings are separate from placement safety. Fern radius is halved;
# mushroom openings still include neighboring grass crowns and bare ground.
GRASS_CLEARING_RADII_CM = (197.5, 135, 285, 135, 120, 135, 120, 130, 125, 120)


def upright(species_index):
    return species_index == 0 or species_index >= 4


def _patch_weight(word, x, y, species):
    """Smooth world-space patchiness; neighboring blocks do not restart the field."""
    gx = (word >> 8) * 19200 + x
    gy = (word & 255) * 19200 + y
    ix, fx = divmod(gx, 6400)
    iy, fy = divmod(gy, 6400)
    tx, ty = fx / 6400, fy / 6400
    tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
    values = [random.Random((ix+dx)*73856093 ^ (iy+dy)*19349663 ^
                            species*83492791).random()
              for dy in (0, 1) for dx in (0, 1)]
    return ((values[0]*(1-tx) + values[1]*tx)*(1-ty) +
            (values[2]*(1-tx) + values[3]*tx)*ty)


def macro_stream(word):
    """Independent accent colonies over one landblock: (ordinal, species index, x, y). Each
    species throws MACRO_POCKET_ATTEMPTS colony centres, kept where the world-absolute patch
    weight allows and away from earlier colonies; a colony's members share its RNG, and its
    ordinals step by 16 per colony."""
    occupied = []
    for species, attempts in enumerate(MACRO_POCKET_ATTEMPTS):
        for group in range(attempts):
            ordinal = MACRO_ORDINAL_BASE + species*MACRO_SPECIES_STRIDE + group*16
            rng = random.Random(0xB07B0000 ^ word*65537 ^ ordinal)
            cx, cy = rng.randint(400, 18800), rng.randint(400, 18800)
            if _patch_weight(word, cx, cy, species) < .38:
                continue
            # Each species has its own rhythm. Do not put a fern/rock beside every
            # mushroom colony, or overlap separate herb pockets.
            reach = 380 if species == 2 else 310 if species >= 4 else RADII_CM[species]+110
            if any(math.hypot(cx-ox, cy-oy) < reach+other for ox, oy, other in occupied):
                continue
            occupied.append((cx, cy, reach))
            count = rng.randint(5, 9) if species == 2 else (
                rng.randint(3, 5) if 4 <= species < 7 else
                rng.randint(1, 3) if species >= 7 else 1)
            angle = rng.random()*math.tau
            accepted = []
            for plant in range(count):
                for _ in range(12):
                    theta, radius = rng.random()*math.tau, math.sqrt(rng.random())
                    rx, ry = ((180, 125) if species == 2 else (230, 150))
                    dx, dy = math.cos(theta)*radius*rx, math.sin(theta)*radius*ry
                    x = cx + round(dx*math.cos(angle)-dy*math.sin(angle)) if count > 1 else cx
                    y = cy + round(dx*math.sin(angle)+dy*math.cos(angle)) if count > 1 else cy
                    spacing = 45 if species == 2 else 105
                    if any(math.hypot(x-px, y-py) < spacing for px, py in accepted):
                        continue
                    accepted.append((x, y))
                    yield ordinal+plant, species, x, y
                    break


def _macro_habitat_admitted(species, block, word, x, y, control, scenery_mask):
    from tools.biome import production_v1 as p
    # Scenery adjacency is only a shelter proxy, not simulated canopy/light.
    if species in (0, 2, 3, 7, 8, 9):
        mx, my = x//150, y//150
        nearby = any(scenery_mask & (1 << (sy*128+sx))
                     for sy in range(max(0, my-8), min(128, my+9))
                     for sx in range(max(0, mx-8), min(128, mx+9))
                     if (sx-mx)**2+(sy-my)**2 <= 64)
        if not nearby:
            return False
    if species == 5:
        # Comfrey: dry ground near water or a shallow collecting hollow. Hard
        # water/bank exclusion below still wins, including the complete footprint.
        cx, cy = x*control.resolution//19200, y*control.resolution//19200
        step = round(2400*control.resolution/19200)
        near_water = any(p._temperate_terrain_type_coverage(
            p._temperate_control_sample(control, word,
                cx+round(math.cos(a)*step), cy+round(math.sin(a)*step)), 16) >= .25
            for a in (i*math.tau/12 for i in range(12)))
        z = p._position_height(block, x, y)
        hollow = (sum(p._position_height(block, min(19199, max(0, x+dx)),
            min(19199, max(0, y+dy))) for dx, dy in
            ((1200, 0), (-1200, 0), (0, 1200), (0, -1200)))/4-z > 30)
        if not near_water and not hollow:
            return False
    return True


_CLEARING_CELL_CM = 1200


def _clearing_index(clearings):
    """Bucket the clearings by the cells their widest test box (1.14 * radius) can touch,
    so a point only compares against the clearings that could contain it. Memoized on
    the tuple's identity: production builds one clearings tuple per block and asks
    thousands of points, and the held reference keeps the id from being reused."""
    global _LAST_CLEARINGS, _LAST_INDEX
    if clearings is _LAST_CLEARINGS:
        return _LAST_INDEX
    index = {}
    for row in clearings:
        _ordinal, species, cx, cy = row
        reach = GRASS_CLEARING_RADII_CM[species] * 1.14
        for cell_y in range(int((cy - reach) // _CLEARING_CELL_CM), int((cy + reach) // _CLEARING_CELL_CM) + 1):
            for cell_x in range(int((cx - reach) // _CLEARING_CELL_CM), int((cx + reach) // _CLEARING_CELL_CM) + 1):
                index.setdefault((cell_x, cell_y), []).append(row)
    _LAST_CLEARINGS, _LAST_INDEX = clearings, index
    return index


_LAST_CLEARINGS, _LAST_INDEX = None, {}


def in_clearing(x, y, clearings):
    """Whether (x, y) lies in an accent's wobbled grass opening; ``clearings`` holds
    (ordinal, species index, x, y) per accepted accent, in one landblock's coordinates."""
    # Boolean over the whole set, so testing only the candidates whose box can contain
    # (x, y) gives the same answer as the full scan.
    nearby = _clearing_index(clearings).get((x // _CLEARING_CELL_CM, y // _CLEARING_CELL_CM), ())
    for ordinal, species, cx, cy in nearby:
        dx, dy = x - cx, y - cy
        radius = GRASS_CLEARING_RADII_CM[species]
        if abs(dx) > radius * 1.14 or abs(dy) > radius * 1.14:
            continue
        angle = math.atan2(dy, dx)
        radius *= 1 + .14 * math.sin(angle * 3 + ordinal)
        if dx * dx + dy * dy < radius * radius:
            return True
    return False
