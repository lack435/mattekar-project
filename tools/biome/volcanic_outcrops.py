"""Terrain-fitted build derivatives of the promoted volcanic relief kit."""
import json
import math
from pathlib import Path

RECIPE = Path(__file__).with_name('volcanic_outcrops.json')
LEDGES = json.loads(RECIPE.read_text(encoding='ascii'))['ledges']


def slug(row):
    return 'outcrop-%02d-%d' % (row['formation'], row['ledge'])


def mesh_name(row):
    return 'SM_VolcanicOutcrop%02d_%d' % (row['formation'], row['ledge'])


SPECIES = tuple('species/volcanic-wall-' + slug(row) for row in LEDGES)


def terrain_sample(blocks, world_x, world_y):
    """Exact retail triangle height and upward normal Z, in UE centimeters."""
    from tools.biome.production_v1 import _terrain_split
    gx, gy = world_x, -world_y
    bx, by = math.floor(gx/19200), math.floor(gy/19200)
    word = (bx << 8) | by
    if word not in blocks:
        raise ValueError('outcrop terrain source missing 0x%04X' % word)
    block = blocks[word]
    x, y = gx-bx*19200, gy-by*19200
    ix, iy = int(x//2400), int(y//2400)
    u, v = x/2400-ix, y/2400-iy
    h00, h10 = block.heights_cm[ix*9+iy], block.heights_cm[(ix+1)*9+iy]
    h01, h11 = block.heights_cm[ix*9+iy+1], block.heights_cm[(ix+1)*9+iy+1]
    if _terrain_split(word, ix, iy):
        if u+v <= 1:
            dx, dy = h10-h00, h01-h00
            z = h00+dx*u+dy*v
        else:
            dx, dy = h11-h01, h11-h10
            z = h11-dx*(1-u)-dy*(1-v)
    elif v <= u:
        dx, dy = h10-h00, h11-h10
        z = h00+dx*u+dy*v
    else:
        dx, dy = h11-h01, h01-h00
        z = h00+dx*u+dy*v
    normal_z = 1/math.sqrt(1+(dx/2400)**2+(dy/2400)**2)
    if normal_z < .25:
        raise ValueError('outcrop terrain is too steep')
    return z, normal_z


def shape_vertex(point, bounds, ledge):
    """Inset fracture pockets and bury thin margins, retaining broad raised faces."""
    xmin, xmax, ymin, ymax, low, high = bounds
    cx, cy = (xmin+xmax)*.5, (ymin+ymax)*.5
    x, y = (point[0]-cx)/((xmax-xmin)*.5), (point[1]-cy)/((ymax-ymin)*.5)
    chip = min(1., .85*math.exp(-((x+.58)/.15)**2-((y+.38)/.55)**2)
               + .70*math.exp(-((x-.34)/.12)**2-((y-.50)/.48)**2)
               + .55*math.exp(-((x-.82)/.18)**2-((y+.12)/.65)**2))
    inset = 1-.12*chip
    height = max(0., min(1., (point[2]-low)/(high-low)))
    shoulder = max(0., min(1., (height-.15)/.30))
    shoulder = shoulder*shoulder*(3-2*shoulder)
    # Slightly lower lips soften dark underside seams; footprint and placement stay fixed.
    peak = 28. if ledge == 0 else 22.
    gap = -8.+height*shoulder*(1-.52*chip)*(peak+8.)
    return (cx+(point[0]-cx)*inset, cy+(point[1]-cy)*inset, point[2]), gap


def replace_samples(samples, blocks):
    """Replace nearby small plates only where all three authored-source derivatives fit."""
    available = [r for r in LEDGES if ((int(r['position'][0])//19200)<<8 |
                 (int(-r['position'][1])//19200)) in blocks]
    counts = {}
    for row in available:
        counts[row['formation']] = counts.get(row['formation'], 0)+1
    available = [r for r in available if counts[r['formation']] == 3]
    centers = [r['position'] for r in available if r['ledge'] == 0]
    result = [r for r in samples if all(math.hypot(r['position'][0]-p[0],
              r['position'][1]-p[1]) >= 1100 for p in centers)]
    for row in available:
        x, y, _ = row['position']
        result.append(dict(position=row['position'], pitch=row['pitch'], roll=row['roll'],
                           yaw=row['yaw'], uniform_scale=row['scale'], asset=slug(row),
                           landblock=((int(x)//19200)<<8)|(int(-y)//19200)))
    return result
