"""Holtburg ground admission helpers shared by its props and the town-wear producer.

Holtburg's ground cover is the world tiers steered by its region file (ADR 0049 P3); its
planting recipes retired. What stays: the footprint admission test and road field the contact
props, common stones and town wear use, and the species keys older Local sets carry."""

import math
import random

from tools.biome.holtburg_common import density, envelope


WORD = 0xA9B4
ARRIVAL_WORD = 0xA9B3
SPECIES = ('species/holtburg-dry-grass', 'species/holtburg-creeping-weed')
GRASSES = ('species/short-grass-spreading', 'species/short-grass-dense')
AUTHORED_SPECIES = ('species/holtburg-fine-grass', 'species/holtburg-hill-grass',
                    'species/holtburg-white-flowers', 'species/holtburg-hillside-scrub',
                    'species/holtburg-hill-fern')
COMMON_X = range(3900, 15100, 18)
COMMON_Y = range(13000, 19200, 18)


def candidates(bounds=None, word=WORD, footprint_field=None):
    rng = random.Random(904171)
    xs, ys = bounds if bounds is not None else (COMMON_X, COMMON_Y)
    for cy in ys:
        for cx in xs:
            x = round(cx+rng.uniform(-8,8))
            y = round(cy+rng.uniform(-8,8))
            field_y = y+((word & 255)-0xB4)*19200
            patch = density(x, field_y)
            edge = (footprint_field or envelope)(x, field_y)
            if rng.random() > edge*(.70+.30*patch):
                continue
            # Keep a connected short sward underneath the low-cover accents.
            scale = rng.uniform(.40, .50 + .10*patch)
            yield x, y, scale, rng.uniform(-180, 180)


def road_coverage(control, x, y, word=WORD):
    """Match the terrain material's bilinear, half-texel four-tap road field."""
    from tools.biome import production_v1 as p
    def tap(px, py):
        gx, gy = px/150-.5, py/150-.5
        ix, iy = math.floor(gx), math.floor(gy)
        fx, fy = gx-ix, gy-iy
        return sum(p._temperate_control_sample(control, word, ix+dx, iy+dy)[3]
                   * wx*wy/255 for dx,wx in ((0,1-fx),(1,fx))
                   for dy,wy in ((0,1-fy),(1,fy)))
    return sum(tap(x+dx,y+dy) for dx in (-75,75) for dy in (-75,75))*.25


def admitted(control, mask, x, y, radius, *, hillside=False, blended_road=False, word=WORD, masks=None,
             road_limit=.45):
    from tools.biome import production_v1 as p
    # Test every 1.5 m cell touched by the circular footprint plus road margin.
    if x-radius < 0 or x+radius >= 19200:
        return False
    for my in range(int((y-radius)//150), int((y+radius)//150)+1):
        for mx in range(int((x-radius)//150), int((x+radius)//150)+1):
            near_x = max(mx*150, min(x, (mx+1)*150))
            near_y = max(my*150, min(y, (my+1)*150))
            if math.hypot(near_x-x, near_y-y) > radius:
                continue
            target = (word & 0xFF00) | ((word & 255) + my//128)
            target_mask = mask if target == word else (masks or {}).get(target)
            if target != word and {target, word} != {WORD, ARRIVAL_WORD}:
                return False
            if target_mask is None or target_mask & (1 << ((my%128)*128+mx)):
                return False
            a, b, blend, road = p._temperate_control_sample(control, word, mx, my)
            grass = ((1-blend/255) if a in (1, 3, 9) else 0) + (
                blend/255 if b in (1, 3, 9) else 0)
            rock = ((1-blend/255) if a == 14 else 0) + (blend/255 if b == 14 else 0)
            supported = grass+rock if hillside else grass
            if (not blended_road and road > 5) or supported < .80:
                return False
    if blended_road:
        # Bound the actual plant footprint, but leave a soft soil shoulder.
        # Scenery above keeps its original 45 cm margin; roads need only 15 cm.
        radius = max(0,radius-30)
        if max(road_coverage(control,x+dx,y+dy,word) for dx,dy in
               ((0,0),(radius,0),(-radius,0),(0,radius),(0,-radius))) >= road_limit:
            return False
    return True
