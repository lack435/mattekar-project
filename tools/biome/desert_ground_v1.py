"""Remastered desert ground. Replace sites only after all streams have reserved space.

This keeps the old jitter and all other families, including mixed landblocks.
Coordinates are local centimetres. The renderer fits the final terrain again.
"""
from __future__ import annotations

import math
import random
import struct
from collections import defaultdict
from pathlib import Path

from tools.biome import contracts_v1 as contracts, desert_pavement_v1 as pavement, family_v1 as family
from tools.biome import production_v1 as production
from tools.biome.family_dressing_format_v1 import BLOCK_CM, SCALE_UNIT
from tools.biome.family_dressing_kits_v1 import (
    CLEARANCE_RADIUS_CM, DESERT_GROUND_VARIANTS, KIT_DESERT_GROUND, KIT_INDEX, SPECIES_INDEX,
)
from tools.biome.family_dressing_placement_v1 import _Reserved, _footprints_clear, _scale_code

# Include the original models even if they have no remastered provider.
PALMS = (0x020004B1, 0x020004B2, 0x020004BB, 0x020004BC, 0x02000214,
         0x01000D37, 0x010014BB, 0x02000219, 0x010009F1, 0x010014E5)
LEAFY = (0x020002F6, 0x02000246, 0x020007D4, 0x02000256, 0x020007A2, 0x020007A3,
         0x020002F4, 0x02000240, 0x02000251, 0x02000257, 0x020002DC, 0x020002F5,
         0x02000322, 0x020004BE, 0x020007A4)
DRY = (0x020004C7, 0x02000258, 0x020002D3, 0x020002DB, 0x020002D9, 0x02000E72,
       0x020007D9, 0x020007DA, 0x020002D8, 0x020003EA, 0x02000E71)
PLACEMENT_FILES = ("landblock_objects.bin", "landblock_scenery.bin")
REACH = 1200
_DOMAIN = "MattekarDesertGroundV1"
_KIT = KIT_INDEX[KIT_DESERT_GROUND.key]
_VARIANTS = {name: tuple(SPECIES_INDEX[f"species/desert-{name}-{i:02d}"] for i in range(count))
             for name, count in DESERT_GROUND_VARIANTS.items()}
_STORY = SPECIES_INDEX["species/desert-story-scatter"]
_ROOT = SPECIES_INDEX["species/desert-root-fragments"]
_FROND = SPECIES_INDEX["species/desert-palm-frond-litter"]
_LEAVES = SPECIES_INDEX["species/desert-curled-leaf-litter"]
_TWIGS = SPECIES_INDEX["species/forest-fallen-twigs"]
_CHIPS = {SPECIES_INDEX["species/desert-" + name] for name in ("mineral-fragments", "ironstone-chips")}
_SMALL = _CHIPS | {SPECIES_INDEX["species/desert-pebble"], SPECIES_INDEX["species/sandstone-shard"]}
_WOODY = {SPECIES_INDEX["species/" + name]: kind for name, kind in (
    ("desert-shrub", "leaf"), ("desert-dead-scrub", "dry"), ("desert-saltbush", "leaf"),
    ("herb-myrrh", "leaf"))}
# Cumulative shares of non-clay sites out of 256. Keep the remainder open.
_SHARES = (("succulent", 68), ("cushion", 114), ("layered-slab", 150), ("fallen-limb", 158))
_CLAY_SHARE = 170
_FEATHER_PALMS = (0x020004B1, 0x01000D37)
_GROVE_REACH = 4200
_PLANT_SHARE = 66
_PLANTS = set(_VARIANTS["succulent"] + _VARIANTS["cushion"])
_LIMB_CM = 130
_BRANCH_CM = 80


def recipe():
    return {"revision": KIT_DESERT_GROUND.recipe_revision, "domain": _DOMAIN, "palm": PALMS,
            "leafy": LEAFY, "dry": DRY, "reach": REACH, "shares": _SHARES, "clay": _CLAY_SHARE,
            "feather_palms": _FEATHER_PALMS, "grove_reach": _GROVE_REACH,
            "plant_share": _PLANT_SHARE,
            "field_share": pavement.BLOCK_THRESHOLD, "field_attempts": pavement.MAX_ATTEMPTS}


def canopy_index(directory: Path, targets, *, required: bool):
    """Index both ACPL streams, including trees just over a block edge."""
    from tools.biome.placement_records import scaled_placement_records

    files = [directory / name for name in PLACEMENT_FILES]
    if not required and not any(path.exists() for path in files):
        # A small standalone region fixture may have no scenery. Never infer palms.
        return {}
    kinds = {model: kind for kind, models in (("palm", PALMS), ("leaf", LEAFY), ("dry", DRY))
             for model in models}
    canopy = defaultdict(list)
    for path in files:
        for word, _, model, position, _, scale in scaled_placement_records(path):
            kind = kinds.get(model)
            if not kind:
                continue
            if model not in _FEATHER_PALMS:
                scale = 0.
            x = (word >> 8) * BLOCK_CM + position[0] * 100
            y = (word & 255) * BLOCK_CM + position[1] * 100
            for u in range(int((x - REACH) // BLOCK_CM), int((x + REACH) // BLOCK_CM) + 1):
                for v in range(int((y - REACH) // BLOCK_CM), int((y + REACH) // BLOCK_CM) + 1):
                    if 0 <= u < 255 and 0 <= v < 255 and u * 256 + v in targets:
                        canopy[u * 256 + v].append((x - u * BLOCK_CM, y - v * BLOCK_CM, kind, scale))
    return {word: tuple(sorted(points)) for word, points in canopy.items()}


def _litter(row, cover):
    _, _, x, y, z, yaw, scale = row
    nearby = {kind for u, v, kind, _ in cover if (x - u)**2 + (y - v)**2 <= REACH**2}
    if "palm" in nearby:
        # Old frond anchors followed any palm within 12 m. Shed directly
        # under a matching crown instead, keeping other litter unchanged.
        return None
    if nearby:
        species = _LEAVES if "leaf" in nearby else _TWIGS
        return _KIT, species, x, y, z, yaw, min(SCALE_UNIT, scale)
    return None


def _supported(block, x, y, radius, gradient):
    return (min(x, y, BLOCK_CM - x, BLOCK_CM - y) > radius
            and all(production._terrain_gradient(block, x + a, y + b) == gradient
                    for a in (-radius, radius) for b in (-radius, radius)))


def _clear_ground(block, parent, control, x, y, radius):
    """Check the full footprint, including road and water feathers."""
    scale = control.resolution
    for a in (-radius, 0, radius):
        for b in (-radius, 0, radius):
            if not parent.admits(x + a, y + b):
                return False
    for u in range((x - radius) * scale // BLOCK_CM, (x + radius) * scale // BLOCK_CM + 1):
        for v in range((y - radius) * scale // BLOCK_CM, (y + radius) * scale // BLOCK_CM + 1):
            if (family.classify(control, block.word, u, v).dominant != family.DESERT
                    or production._coverage_road_masked(control, block.word, u, v)
                    or production._coverage_water_bank_masked(control, block.word, u, v)):
                return False
    return True


def _fall(rng, x, y, scale):
    """Pack two or three whole fronds and one or two pieces in the crown's shadow."""
    variants = rng.sample(range(3), rng.randint(2, 3)) + rng.sample(range(3, 6), rng.randint(1, 2))
    placed = []
    segments = []
    for variant in variants:
        whole = variant < 3
        for _ in range(48):
            angle = rng.uniform(-math.pi, math.pi)
            distance = rng.uniform(114, 205) if whole else rng.uniform(110, 237)
            # A full frond is nearly four metres uncurled. Lay it obliquely
            # under the crown, leaving the ground at the trunk clear.
            turn = rng.uniform(1.13, 2.01) if whole else rng.uniform(.15, 2.99)
            heading = angle + rng.choice((-1, 1)) * turn
            u, v = distance * math.cos(angle), distance * math.sin(angle)
            reach = 175 if whole else 90
            samples = [(u + d * math.cos(heading), v + d * math.sin(heading))
                       for d in (-reach, -reach / 2, 0, reach / 2, reach)]
            if any(not 85**2 <= a*a + b*b <= 290**2 for a, b in samples):
                continue
            if any((a - i)**2 + (b - j)**2 < 74**2 for a, b in samples for i, j in segments):
                continue
            segments.extend(samples)
            yaw = round(heading * 32768 / math.tau)
            placed.append((variant, round(x + u * scale), round(y + v * scale),
                           (yaw + 16384) % 32768 - 16384))
            break
    return placed


def _groves(canopy):
    """Connect matching crowns within 42 m, with one landblock owning each fall."""
    remaining = sorted((x, y, scale) for x, y, kind, scale in canopy
                       if kind == "palm" and .70 <= scale <= 1.10
                       and 0 <= x < BLOCK_CM and 0 <= y < BLOCK_CM)
    while remaining:
        group = [remaining.pop()]
        for x, y, _ in group:
            distant = []
            for tree in remaining:
                u, v, _ = tree
                if (u-x)**2 + (v-y)**2 <= _GROVE_REACH**2:
                    group.append(tree)
                else:
                    distant.append(tree)
            remaining = distant
        yield group


def _fronds(block, parent, control, destinations, canopy, occupied):
    if block.flags:
        return
    # A pair of crowns can exceed the normal ground-cover bucket spacing.
    shedding = []
    for grove in _groves(canopy):
        u, v, _ = grove[0]
        draw = random.Random(contracts._domain_hash(
            "MattekarPalmGrove", production.EXPECTED_SOURCE,
            struct.pack("<HHH", block.word, round(u), round(v))))
        draw.shuffle(grove)
        quota = (len(grove) + draw.randrange(4)) // 4
        for u, v, scale in grove:
            if not quota:
                break
            x, y = round(u), round(v)
            if min(x, y, BLOCK_CM - x, BLOCK_CM - y) <= 440:
                continue
            seed = contracts._domain_hash("MattekarFallenPalm", production.EXPECTED_SOURCE,
                                          struct.pack("<HHH", block.word, x, y))
            # Include the leaflet tips beyond the 290 cm rib reach. The trunk
            # itself occupies the scenery mask, so use the actual canopy points.
            radius = math.ceil(350 * scale)
            gradient = production._terrain_gradient(block, x, y)
            if (sum(rise * rise for rise in gradient) > 415**2
                    or not _supported(block, x, y, 430, gradient)
                    or occupied.overlaps(x, y, radius)
                    or any((x - i)**2 + (y - j)**2 < (radius + r)**2 for i, j, r in shedding)
                    or any((x - i)**2 + (y - j)**2 < 1200**2 for i, j in destinations)
                    or any((u != i or v != j) and (x - i)**2 + (y - j)**2 < (radius + 75)**2
                           for i, j, *_ in canopy)
                    or not _clear_ground(block, parent, control, x, y, radius)):
                continue
            rng = random.Random(seed)
            pieces = max((_fall(rng, x, y, scale) for _ in range(3)), key=len)
            if sum(i < 3 for i, *_ in pieces) < 2 or not any(i >= 3 for i, *_ in pieces):
                continue
            quota -= 1
            shedding.append((x, y, radius))
            for i, a, b, yaw in pieces:
                occupied.add(a, b, 225)
                yield (_KIT, _VARIANTS["dry-frond"][i], a, b,
                       production._position_height(block, a, b), yaw, _scale_code(scale))


def _replace(block, row, scenery, heights, occupied):
    _, species, x, y, z, yaw, _ = row
    seed = contracts._domain_hash(_DOMAIN, production.EXPECTED_SOURCE, struct.pack("<HHH", block.word, x, y))
    gradient = production._terrain_gradient(block, x, y)
    if species == _ROOT:
        name = "broken-branch" if seed[0] < 112 else "fallen-limb"
    elif (gradient == (0, 0) and z <= heights[0] + 50 and z <= heights[1] - 25
          and seed[1] < _CLAY_SHARE and _supported(block, x, y, 145, gradient)):
        name = "clay-pan"
    else:
        name = next((key for key, limit in _SHARES if seed[0] < limit), None)
        if not name:
            return None
    radius = {"fallen-limb": _LIMB_CM, "broken-branch": _BRANCH_CM, "clay-pan": 145,
              "layered-slab": 105, "succulent": 48, "cushion": 55}[name]
    # Keep long wood and wide plates wholly on the supporting plane. A root
    # anchor has a smaller reserve than a story site, so prefer a short remnant
    # where a long branch would meet standing scenery.
    if species == _ROOT and name == "fallen-limb" and (
            not _footprints_clear(scenery, x, y, radius) or occupied.overlaps(x, y, radius)):
        name, radius = "broken-branch", _BRANCH_CM
    if (sum(rise * rise for rise in gradient) > 685**2
            or not _supported(block, x, y, radius, gradient)):
        return None
    variants = _VARIANTS[name]
    scale = .83 + .17 * seed[2] / 255
    if species == _ROOT and name == "broken-branch":
        scale = min(scale, 0.93, row[6] / SCALE_UNIT * 75 / radius)
    return _KIT, variants[seed[3] % len(variants)], x, y, z, yaw, _scale_code(scale)


def _plants(block, parent, control, scenery, occupied, row):
    """Retain scattered mature anchors, then grow loose groups around them."""
    _, species, x, y, z, yaw, _ = row
    seed = contracts._domain_hash("MattekarDesertPlant", production.EXPECTED_SOURCE,
                                  struct.pack("<HHH", block.word, x, y))
    if seed[0] >= _PLANT_SHARE:
        return
    cushion = species in _VARIANTS["cushion"]
    variants = _VARIANTS["cushion" if cushion else "succulent"]
    radius = 70 if cushion else 60
    if (not _supported(block, x, y, radius, production._terrain_gradient(block, x, y))
            or not _clear_ground(block, parent, control, x, y, radius)):
        return
    rng = random.Random(seed)
    neighbours = rng.randint(1, 3)
    cluster = []
    young = rng.random() < .60
    for _ in range(18):
        if len(cluster) == neighbours:
            break
        angle = rng.uniform(-math.pi, math.pi)
        # The parent site has already reserved its 3 m disc against every
        # stream. Keep the entire group, including the outer leaves, inside.
        reach = rng.uniform(154, CLEARANCE_RADIUS_CM - 71)
        a, b = x + round(math.cos(angle)*reach), y + round(math.sin(angle)*reach)
        if min(a, b, BLOCK_CM-a, BLOCK_CM-b) <= radius or occupied.overlaps(a, b, radius):
            continue
        gradient = production._terrain_gradient(block, a, b)
        if (sum(rise * rise for rise in gradient) > 685**2
                or not _supported(block, a, b, radius, gradient)
                or not _footprints_clear(scenery, a, b, radius)
                or not _clear_ground(block, parent, control, a, b, radius)):
            continue
        scale = rng.uniform(.52, .67) if young and not cluster else rng.uniform(.96, 1.06)
        shape = variants[(variants.index(species) + len(cluster) + 1) % len(variants)]
        cluster.append((_KIT, shape, a, b, production._position_height(block, a, b),
                        rng.randrange(-16384, 16384), _scale_code(scale)))
        occupied.add(a, b, radius)
    if cluster:
        yield _KIT, species, x, y, z, yaw, _scale_code(rng.uniform(.96, 1.06))
        yield from cluster


def _clear_short_wood(rows, scenery):
    # The scaled short branch stays within the original root disc, already
    # cleared against every stream. A different root may have grown into a
    # long limb since then, including one processed after this branch.
    short = _VARIANTS["broken-branch"]
    if not any(row[1] in short for row in rows):
        return rows
    limbs = _Reserved()
    for row in rows:
        if row[1] in _VARIANTS["fallen-limb"]:
            limbs.add(row[2], row[3], math.ceil(_LIMB_CM * row[6] / SCALE_UNIT))
    kept = []
    for row in rows:
        if row[1] in short:
            x, y = row[2:4]
            radius = math.ceil(_BRANCH_CM * row[6] / SCALE_UNIT)
            if not _footprints_clear(scenery, x, y, radius) or limbs.overlaps(x, y, radius):
                continue
        kept.append(row)
    return kept


def ground_rows(block, parent, scenery, control, destinations, canopy, rows):
    cover = list(canopy)
    cover.extend((r[2], r[3], _WOODY[r[1]], 0.) for r in rows if r[1] in _WOODY)
    heights = min(block.heights_cm), sum(block.heights_cm) / len(block.heights_cm)
    occupied = _Reserved()
    for _, species, x, y, *_ in rows:
        if species not in _SMALL and species not in (_ROOT, _STORY):
            occupied.add(x, y, 65)
    anchors = []
    result = []
    for row in rows:
        if row[1] in (_STORY, _ROOT):
            row = _replace(block, row, scenery, heights, occupied)
            if row:
                occupied.add(row[2], row[3], 145 if row[1] in _WIDE else 80)
                # Thin after reserving the original site so wood and fields
                # do not move when a plant becomes open sand.
                if row[1] in _PLANTS:
                    anchors.append(row)
                    continue
        elif row[1] == _FROND:
            row = _litter(row, cover)
        if row:
            result.append(row)

    patch, tries = pavement.pavement_rows(block, parent, scenery, control, destinations,
                                          occupied.overlaps, _KIT, _VARIANTS["pavement"])
    if patch:
        # A 204 cm tile reaches 145 cm at a corner. Remove chip piles only
        # after the whole spread has passed support and clearance checks.
        result = [row for row in result if row[1] not in _CHIPS or not any(
            (row[2] - u)**2 + (row[3] - v)**2 <= 145**2 for _, _, u, v, *_ in patch)]
        result.extend(patch)
        for _, _, x, y, *_ in patch:
            occupied.add(x, y, 145)
    result.extend(_fronds(block, parent, control, destinations, canopy, occupied))
    for row in anchors:
        result.extend(_plants(block, parent, control, scenery, occupied, row))
    # Keep every earlier reservation so dropping a branch moves nothing else.
    return _clear_short_wood(result, scenery), tries


_WIDE = set(_VARIANTS["fallen-limb"] + _VARIANTS["clay-pan"] + _VARIANTS["layered-slab"])
