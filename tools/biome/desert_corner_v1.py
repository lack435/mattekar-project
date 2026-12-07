"""The desert kits' candidate streams and rules (the world family kits kit/desert-*).

They came from the accepted 211E desert basin (0x201C-0x221E), whose curated rows retired in
ADR 0049 P4: the basin is dressed by the same streams as every desert.
"""
import functools
import math
import random

REVISION = 3
SPECIES = ("species/herb-damiana", "species/herb-myrrh",
           "species/desert-wind-grass", "species/desert-mineral-fragments",
           "species/desert-spreading-grass", "species/desert-seedhead-grass",
           "species/herb-wormwood", "species/desert-palm-frond-litter",
           "species/desert-weathered-slab", "species/desert-quartz-cluster",
           "species/desert-dead-scrub",
           "species/desert-saltbush", "species/desert-spear-rosette",
           "species/desert-wildflowers", "species/desert-curled-leaf-litter",
           "species/desert-root-fragments", "species/desert-ironstone-chips")
# Include motion margins for herbs, and the complete tilted grass/stone sphere.
RADII_CM = (45, 45, 75, 60, 90, 75, 60, 85, 80, 65, 55, 45, 65, 45, 60, 75, 65)
GRID_CM = 200
BROAD_STROKES_REVISION = 1
BROAD_STROKES_GRID_CM = 350
UNDERSTORY_REVISION = 1
UNDERSTORY_GRID_CM = 400
GROUND_BASELINE_REVISION = 1
GROUND_BASELINE_GRID_CM = 500
GROUND_BASELINE_ORDINAL = 60000
UPRIGHT_INDICES = frozenset((0, 1, 5, 6, 10, 11, 12, 13))
# The kit rules the world-wide family port (family_dressing_v1) shares with this module.
# Species that need retained scenery nearby (fronds, litter, roots, myrrh) and the wind grass
# that accepts either nearby scenery or a denser patch; the patch-noise salts and cutoffs per
# stream; the slope ceiling and two-sided footprint fit every stream applies.
SHELTERED_INDICES = frozenset((1, 7, 14, 15))
WIND_GRASS_INDEX = 2
NEAR_SCENERY_CELLS = 8  # 128x128 mask cells (150 cm): retained scenery within 12 m
POCKET_PATCH_SALT, POCKET_PATCH_THRESHOLD = 0xD35347, .52
WIND_GRASS_PATCH_SALT, WIND_GRASS_PATCH_THRESHOLD = 0xD4A5, .53
BROAD_STROKES_PATCH_SALT, BROAD_STROKES_PATCH_THRESHOLD = 0xB04D, .44
UNDERSTORY_PATCH_SALT, UNDERSTORY_PATCH_THRESHOLD = 0xD357, .46
# Colonies (#4241). Each stream's own 14 m patch noise keeps about half its candidates, but
# with independent salts the four streams' patches overlap into an even sprinkle with no open
# sand. One shared, coarser field gathers every stream into colonies. A candidate survives
# where the colony value clears its stream's cutoff plus COLONY_RAMP times a per-position
# hash, so a colony thins out toward its edge and gathers at its centre instead of ending on
# a contour line. The low baseline chips fringe a colony, the plants fill it, and the large
# accents (slab, dead scrub, saltbush, spear rosette) keep to its core unless retained
# scenery shelters them. Between colonies each stream still keeps its COLONY_FLOORS share:
# the unremastered sand is plain, so open ground carries a light sprinkle of chips, pebbles
# and the odd tuft rather than nothing.
COLONY_SALT = 0xC01011
# A lattice turn is a Pythagorean triple (sin, cos, hypotenuse) so the turned coordinates stay
# exact integers and every machine bakes the same records: (0, 1, 1) is unturned, (5, 12, 13)
# about 23 deg, (3, 4, 5) about 37 deg.
COLONY_OCTAVES = ((6000, .7, (0, 1, 1)), (2200, .3, (5, 12, 13)))  # (cell cm, weight, turn)
COLONY_RAMP_SALT, COLONY_RAMP = 0xC0D17, .14
COLONY_CUTOFFS = {"pockets": .54, "broad_strokes": .58, "understory": .58, "ground_baseline": .50}
COLONY_FINE_CUTOFF = .50  # the fine kit's pebbles and tufts (kit/desert-fine)
COLONY_FLOOR_SALT = 0xF100D
COLONY_FLOORS = {"pockets": .12, "broad_strokes": .08, "understory": .06, "ground_baseline": .45}
COLONY_FINE_FLOOR = .40
COLONY_CORE_INDICES = frozenset((8, 10, 11, 12))
COLONY_CORE_CUTOFF = .64
# The 14 m stream patches average two value-noise lattices, one turned against the other, so
# a patch reads as a rounded drift rather than an axis-aligned square (#4241). The patch
# thresholds above keep each stream's pre-#4241 share under the narrower averaged noise.
PATCH_LATTICES = ((1400, (0, 1, 1), 0), (1100, (3, 4, 5), 0x3A7E))  # (cell cm, turn, salt xor)
MAX_SLOPE_DEGREES = 28
MAX_SUPPORT_GAP_CM = 8
SCALE_MIN, SCALE_RANGE = .90, .20  # placement scale .90 .. 1.10
# Everything that decides a stream's candidates: lattice pitch and origin, ordinal base and
# stride, jitter reach, the per-candidate RNG salt and the species roll. A roll walks the
# ladder and takes the first species whose cutoff exceeds it. The family bake binds this
# table into its recipe hash, so a change here moves every world record.
STREAM_RULES = {
    "pockets": {"grid_cm": GRID_CM, "origin_cm": GRID_CM//2, "ordinal_base": 32768,
                "ordinal_stride": 128, "jitter_cm": 95, "seed_salt": 0xDE5E4701,
                "species_ladder": ((.055, 0), (.077, 1), (.80, 2), (1.0, 3))},
    "broad_strokes": {"grid_cm": BROAD_STROKES_GRID_CM, "origin_cm": 175, "ordinal_base": 50000,
                      "ordinal_stride": 64, "jitter_cm": 150, "seed_salt": 0xB04D5701,
                      "species_base": 4, "species_count": 7},
    "understory": {"grid_cm": UNDERSTORY_GRID_CM, "origin_cm": 200, "ordinal_base": 56000,
                   "ordinal_stride": 64, "jitter_cm": 170, "seed_salt": 0xD35E7101,
                   "species_ladder": ((.20, 11), (.36, 12), (.44, 13), (.66, 14), (.81, 15),
                                      (1.0, 16))},
    "ground_baseline": {"grid_cm": GROUND_BASELINE_GRID_CM, "origin_cm": GROUND_BASELINE_GRID_CM//2,
                        "ordinal_base": GROUND_BASELINE_ORDINAL, "ordinal_stride": 64,
                        "jitter_cm": 210, "seed_salt": 0xD357B451,
                        "species_ladder": ((.70, 16), (1.0, 3))},
}


def _value_noise(gx, gy, salt, cell_cm, turn=(0, 1, 1)):
    """Smoothstep-interpolated lattice hash at integer world-absolute cm, in [0, 1], on a
    lattice turned by the triple turn: the turned position is scaled by the hypotenuse, so the
    lattice index and remainder are exact integers."""
    from tools.biome import production_v1 as p
    sin, cos, hypotenuse = turn
    span = cell_cm * hypotenuse
    ix, fx = divmod(gx*cos - gy*sin, span)
    iy, fy = divmod(gx*sin + gy*cos, span)
    tx, ty = fx/span, fy/span
    tx, ty = tx*tx*(3-2*tx), ty*ty*(3-2*ty)
    v = [p._temperate_coverage_hash01(ix+dx, iy+dy, salt)
         for dy in (0, 1) for dx in (0, 1)]
    return (v[0]*(1-tx)+v[1]*tx)*(1-ty)+(v[2]*(1-tx)+v[3]*tx)*ty


def _patch(word, x, y, salt):
    gx, gy = (word >> 8)*19200+x, (word & 255)*19200+y
    return sum(_value_noise(gx, gy, salt ^ salt_xor, cell, turn)
               for cell, turn, salt_xor in PATCH_LATTICES) / len(PATCH_LATTICES)


def colony(word, x, y):
    """The shared colony field at a block-local position: two octaves of world-anchored value
    noise on turned lattices, so colonies run across landblock edges and their outlines do not
    follow one grid."""
    gx, gy = (word >> 8)*19200+x, (word & 255)*19200+y
    return sum(weight * _value_noise(gx, gy, COLONY_SALT + octave, cell, turn)
               for octave, (cell, weight, turn) in enumerate(COLONY_OCTAVES))


def in_colony(word, x, y, cutoff, value=None, floor=0.):
    """Whether a candidate at a block-local position survives a colony cutoff: certain once
    the field clears cutoff + COLONY_RAMP, linearly likelier between cutoff and that, and
    below cutoff kept only with probability floor (the open-ground sprinkle)."""
    from tools.biome import production_v1 as p
    if value is None:
        value = colony(word, x, y)
    gx, gy = (word >> 8)*19200+x, (word & 255)*19200+y
    if floor and p._temperate_coverage_hash01(gx, gy, COLONY_FLOOR_SALT) < floor:
        return True
    return value >= cutoff + COLONY_RAMP * p._temperate_coverage_hash01(gx, gy, COLONY_RAMP_SALT)


def _stream(word, rules):
    """One stable jittered candidate per lattice cell of any landblock, with its species
    roll, before any world-position or patch gate."""
    grid, jitter, salt = rules["grid_cm"], rules["jitter_cm"], rules["seed_salt"]
    ladder = rules.get("species_ladder")
    for iy, base_y in enumerate(range(rules["origin_cm"], 19200, grid)):
        for ix, base_x in enumerate(range(rules["origin_cm"], 19200, grid)):
            ordinal = rules["ordinal_base"]+iy*rules["ordinal_stride"]+ix
            rng = random.Random(word*65537 ^ ordinal ^ salt)
            x, y = base_x+rng.randint(-jitter,jitter), base_y+rng.randint(-jitter,jitter)
            if ladder is None:
                species = rules["species_base"]+rng.randrange(rules["species_count"])
            else:
                roll = rng.random()
                species = next(index for cutoff, index in ladder if roll < cutoff)
            yield ordinal, species, x, y


@functools.lru_cache(maxsize=8)
def _near_scenery_cells(mask):
    """Every mask cell within NEAR_SCENERY_CELLS of a retained-scenery cell, as one bitset in
    the mask's own layout. A block's candidates all ask about the same mask, so the disc is
    dilated once per block: each row spreads sideways by the disc's half-width at its offset."""
    reach = NEAR_SCENERY_CELLS
    full = (1 << 128) - 1
    rows = [(mask >> (y*128)) & full for y in range(128)]
    result = 0
    for y in range(128):
        near = 0
        for dy in range(-reach, reach+1):
            row = rows[y+dy] if 0 <= y+dy < 128 else 0
            if row:
                spread = row
                for shift in range(1, math.isqrt(reach*reach - dy*dy)+1):
                    spread |= (row << shift) | (row >> shift)
                near |= spread & full
        result |= near << (y*128)
    return result


def _near_scenery(mask, x, y):
    """Retained scenery within NEAR_SCENERY_CELLS of the 128x128 (150 cm) footprint mask."""
    if not mask:
        return False
    mx, my = x//150, y//150
    if 0 <= mx < 128 and 0 <= my < 128:
        return bool(_near_scenery_cells(mask) >> (my*128+mx) & 1)
    reach = NEAR_SCENERY_CELLS
    return any(mask & (1 << (sy*128+sx))
               for sy in range(max(0,my-reach), min(128,my+reach+1))
               for sx in range(max(0,mx-reach), min(128,mx+reach+1))
               if (sx-mx)**2+(sy-my)**2 <= reach*reach)
