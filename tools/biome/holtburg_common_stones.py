"""Deterministic source-fitted stones in the accepted Holtburg common.

The recipe retains road, scenery, wear and terrain-support clearance. Rows are
landblock-local UE centimeters; a saved layout preserves nonuniform scale.
"""
import math
import random
from tools.biome.holtburg_grass_study import admitted, road_coverage
from tools.biome.holtburg_common import noise
from tools.biome.terrain_outcrops import terrain_sample

# The share of fitted stones the common keeps; the rest are dropped by their own seeded stream,
# so thinning moves no kept stone.
KEEP_SHARE = 0.25


def build_rows(source, control, mask, wear, radius, mesh_height, minimum_z):
    rng = random.Random(904313)
    keep = random.Random(904317)
    candidates = []
    # Unequal islands with a few isolated pieces. Do not add a regular gravel grid.
    for _ in range(180):
        cx, cy = rng.uniform(4700,14500), rng.uniform(13900,19000)
        pocket = noise(cx/380+19,cy/380+31)
        shoulder = max(road_coverage(control,cx+300,cy),road_coverage(control,cx-300,cy),
                       road_coverage(control,cx,cy+300),road_coverage(control,cx,cy-300))
        if pocket < .43 and shoulder < .03:
            continue
        for _ in range(rng.randint(3,7)):
            angle, distance = rng.uniform(0,math.tau), rng.uniform(0,145)
            candidates.append((cx+math.cos(angle)*distance,cy+math.sin(angle)*distance))
    for _ in range(35):
        candidates.append((rng.uniform(4800,14200),rng.uniform(14200,18800)))
    rows, accepted = [], []
    for x,y in candidates:
        r = rng.uniform(17,37)
        if not admitted(control,mask,x,y,r+45):
            continue
        if any(wear.sample(0xA9B4,x+dx,y+dy)>.12 for dx,dy in ((0,0),(r,0),(-r,0),(0,r),(0,-r))):
            continue
        if any(math.hypot(x-a,y-b)<r+c+8 for a,b,c in accepted):
            continue
        samples = [terrain_sample(source.blocks,3244800+x+dx,-3456000-y-dy)
                   for dx,dy in ((0,0),(r,0),(-r,0),(0,r),(0,-r))]
        if min(n for z,n in samples)<.92 or max(z for z,n in samples)-min(z for z,n in samples)>12:
            continue
        if source.blocks[0xA9B4].raw_water_mask & (1<<(int(y//2400)*8+int(x//2400))):
            continue
        height = rng.uniform(13,23)
        xy, sz = r/radius, height/mesh_height
        z = min(z for z,n in samples)-minimum_z*sz-3
        yaw = rng.uniform(-180,180)
        accepted.append((x,y,r))
        if keep.random() < KEEP_SHARE:
            rows.append(((x,-y,z),yaw,(xy,xy,sz)))
    return rows
