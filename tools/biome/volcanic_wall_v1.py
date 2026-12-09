"""Shallow, terrain-fitted caldera dressing from the promoted relief meshes."""

import json
from functools import lru_cache
import math
from pathlib import Path
import random
import struct
from tools.biome import volcanic_outcrops

MAX_PROJECTION_CM = 35.0
MIN_PROJECTION_CM = 12.0
TARGET_PROJECTION_CM = 24.0
ASSETS = ('shelf','crown','ribbon','split')
SPECIES = tuple('species/volcanic-wall-'+asset for asset in ASSETS) + volcanic_outcrops.SPECIES
IMPORT_SCALE = (4.0,3.2,.85)
LANDBLOCKS = tuple((x<<8)|y for x in range(0xB7,0xBC) for y in range(0xEF,0xF4))
TERRAIN_TYPES = frozenset((2,6,14,25,26))
REVISION = 5
# The caldera outcrop rule the world-wide family port (family_dressing_v1) shares with this
# module: per-landblock seeded dart throws on steep faces, each a contour-aligned cluster of
# fitted plates. The RNG draws and their order are literal in caldera_block_candidates and ride
# on REVISION; the family bake binds this table and REVISION into its recipe hash.
CALDERA_RULES = {"throws": 32, "seed_base": 58019, "seed_stride": 7919, "slope_range": (.65, 3.8),
                 "centre_spacing_cm": 2400, "members": (4, 7), "scale_trials": (1.0, .7)}
# Texel blend types the caldera study admits: obsidian, transition rock and dry ash.
CALDERA_TERRAIN_TYPES = frozenset((6,14,26))


@lru_cache(maxsize=4)
def mesh_vertices(asset='shelf'):
    path = Path(__file__).resolve().parents[2] / (
        'ue/SourceArt/Mattekar/Rendition/Biome/R3/VolcanicFractureRelief/'
        f'volcanic-fracture-{asset}.mesh.json')
    return [(x*100, -y*100, z*100) for x, y, z in json.loads(path.read_text())['vertices']]


def rotate(point, pitch, roll, yaw):
    """UE surface tilt times local yaw; source vertices are already in UE axes."""
    cp, sp, cr, sr = math.cos(pitch), math.sin(pitch), math.cos(roll), math.sin(roll)
    cy, sy = math.cos(yaw), math.sin(yaw)
    x, y, z = point
    x, y = x*cy-y*sy, x*sy+y*cy
    return (cp*x+sp*sr*y-sp*cr*z, cr*y+sr*z, sp*x-cp*sr*y+cp*cr*z)


def fitted_sample(blocks, gx, gy, scale, yaw, vertices, burial=4.0, *, visible_relief=False):
    from tools.biome import production_v1 as p
    word = (gx//19200)<<8 | gy//19200
    block = blocks.get(word)
    if block is None:
        return None
    x, y = gx % 19200, gy % 19200
    rx, ry = p._terrain_gradient(block, x, y)
    slope = math.hypot(rx, ry)/2400
    if not .65 <= slope <= 3.8:
        return None
    z = p._position_height(block, x, y)
    pitch = math.atan2(rx, 2400)
    roll = math.atan2(ry, math.hypot(2400, rx))
    normal = rotate((0, 0, 1), pitch, roll, 0)
    if visible_relief:
        # Fit burial to the available thickness instead of hiding small pieces
        # beneath the same 10-16 cm blanket as the largest shelves.
        exposed, skirt = -1e6, -1e6
        for vx, vy, vz in vertices:
            dx, dy, dz = rotate((vx*scale[0], vy*scale[1], vz*scale[2]), pitch, roll, yaw)
            terrain = p._wrapped_position_height(blocks, word, round(x+dx), round(y-dy))
            if terrain is None:
                return None
            gap = (z+dz-terrain) / math.sqrt(1+slope*slope)
            exposed = max(exposed, gap)
            if vz <= -7.4:
                skirt = max(skirt, gap)
        burial = max(2.0, skirt+2.0, exposed-TARGET_PROJECTION_CM)
    offset = tuple(-burial*v for v in normal)
    maximum = -1e6
    for vx, vy, vz in vertices:
        dx, dy, dz = rotate((vx*scale[0], vy*scale[1], vz*scale[2]), pitch, roll, yaw)
        dx, dy, dz = dx+offset[0], dy+offset[1], dz+offset[2]
        terrain = p._wrapped_position_height(blocks, word, round(x+dx), round(y-dy))
        if terrain is None:
            return None
        # Exact source triangle heights bound every vertex against authoritative ground.
        gap = (z+dz-terrain) / math.sqrt(1+slope*slope)
        maximum = max(maximum, gap)
        if gap > MAX_PROJECTION_CM or (vz <= -7.4 and gap > -1.0):
            return None
    if maximum < (MIN_PROJECTION_CM if visible_relief else 2.0):
        return None
    return dict(position=[gx+offset[0], -(gy-offset[1]), z+offset[2]],
                pitch=math.degrees(pitch), roll=math.degrees(roll),
                yaw=math.degrees(yaw), scale=scale, max_projection_cm=maximum,
                landblock=word)


def ledge_samples(source):
    """The caldera's authored ledge formations as Local prop samples (ADR 0049 P4): every
    formation whose three terrain-fitted ledges have their source blocks. The north-wall
    composition is the world kit kit/volcanic-outcrop-field, and the caldera outcrops the
    world wall kit."""
    from tools.biome.production_common_v1 import BLOCK_SOURCE_MISSING
    return volcanic_outcrops.replace_samples([], {
        word: block for word, block in source.blocks.items()
        if not block.flags & BLOCK_SOURCE_MISSING
    })


def caldera_block_candidates(block, word, admit_centre, admit_member, centres=None, keep_centre=None):
    """One landblock's seeded dart throws: (ordinal, target landblock, gx, gy, asset, size, yaw,
    burial) per cluster member, in absolute AC centimetres, before any fitting. ``admit_centre``
    gates a throw before its slope test; ``admit_member(target, gx, gy)`` gates a member before
    its asset, size, yaw and burial draws, so the gate shapes the RNG sequence exactly as the
    study's world-position and terrain gates do. ``centres`` is the list of accepted cluster
    centres the spacing rule reads and extends: the study shares one list across its blocks,
    the world kit gives each block its own. ``keep_centre(cx, cy)`` (the world kit's density,
    ADR 0049) drops a whole cluster after its draws, so it moves no other cluster."""
    from tools.biome import production_v1 as p
    rules = CALDERA_RULES
    rng = random.Random(rules["seed_base"]+word*rules["seed_stride"])
    low,high = rules["slope_range"]
    if centres is None:
        centres = []
    for throw in range(rules["throws"]):
        cx = (word>>8)*19200+rng.randrange(19200)
        cy = (word&255)*19200+rng.randrange(19200)
        if not admit_centre(cx,cy):
            continue
        rx,ry = p._terrain_gradient(block,cx%19200,cy%19200)
        if not low <= math.hypot(rx,ry)/2400 <= high:
            continue
        if any(math.hypot(cx-x,cy-y)<rules["centre_spacing_cm"] for x,y in centres):
            continue
        centres.append((cx,cy))
        keep = keep_centre is None or keep_centre(cx,cy)
        # Cluster members follow the local contour, with slightly broken headings.
        heading = math.atan2(rx,ry)+rng.uniform(-.25,.25)
        for member in range(rng.randint(*rules["members"])):
            along,across = (0,0) if member==0 else (rng.uniform(-650,650),rng.uniform(-320,320))
            gx = round(cx+along*math.cos(heading)-across*math.sin(heading))
            gy = round(cy-along*math.sin(heading)-across*math.cos(heading))
            target = (gx//19200)<<8 | gy//19200
            if not admit_member(target,gx,gy):
                continue
            asset = 'shelf' if member==0 else rng.choice(ASSETS)
            size = rng.uniform(.8,1.2) if member==0 else rng.uniform(.5,.95)
            yaw = heading+rng.uniform(-.3,.3)+rng.choice((0,math.pi))
            burial = rng.uniform(10,16)
            if keep:
                yield throw*8+member,target,gx,gy,asset,size,yaw,burial


# The approved north-wall composition as a rule (ADR 0049 P4): irregular outcrops separated by
# untouched ground, each a shelf-led cluster of plates sharing one fracture heading, so the
# overlapping forms hide the individual skirts. The study threw 180 centres over its 128 x 90 m
# box; a landblock throws as many per area. Every draw is taken whatever the gates say, so the
# world kit kit/volcanic-outcrop-field's density (``admit_centre``) moves no other cluster.
OUTCROP_FIELD_RULES = {"throws": 576, "seed_base": 61043, "seed_stride": 7919, "centre_spacing_cm": 1600,
                       "members": (5, 8), "along_cm": 600, "across_cm": 340, "heading": .65,
                       "terrain_types": (6, 26), "scale_trials": (1.0, .7)}
OUTCROP_FIELD_TERRAIN_TYPES = frozenset(OUTCROP_FIELD_RULES["terrain_types"])


def outcrop_field_candidates(word, admit_centre, admit_member):
    """One landblock's outcrop clusters: (ordinal, target landblock, gx, gy, asset, uniform scale,
    yaw, burial) per member, absolute AC centimetres, before fitting. ``admit_centre(cx, cy)``
    and the centre spacing keep a cluster; ``admit_member(target, gx, gy)`` keeps a member."""
    rules = OUTCROP_FIELD_RULES
    rng = random.Random(rules["seed_base"]+word*rules["seed_stride"])
    centres = []
    for throw in range(rules["throws"]):
        cx = (word>>8)*19200+rng.randrange(19200)
        cy = (word&255)*19200+rng.randrange(19200)
        heading = rng.uniform(-rules["heading"],rules["heading"])
        members = []
        for member in range(rng.randint(*rules["members"])):
            along = 0 if member == 0 else rng.uniform(-rules["along_cm"],rules["along_cm"])
            across = 0 if member == 0 else rng.uniform(-rules["across_cm"],rules["across_cm"])
            asset = 'shelf' if member == 0 else rng.choice(('shelf','split','ribbon','crown'))
            size = 1.0 if member == 0 else rng.uniform(.58,.95)
            scale = (rng.uniform(3.7,5.2)*size,rng.uniform(2.8,4.2)*size)
            yaw = heading+rng.uniform(-.3,.3)+rng.choice((0,math.pi))
            burial = rng.uniform(10,16)
            # The study's production pieces keep the import proportions at the mean footprint.
            uniform = (scale[0]/IMPORT_SCALE[0]+scale[1]/IMPORT_SCALE[1])*.5
            members.append((member,along,across,asset,uniform,yaw,burial))
        if not admit_centre(cx,cy) or any(
                math.hypot(cx-x,cy-y) < rules["centre_spacing_cm"] for x,y in centres):
            continue
        centres.append((cx,cy))
        for member,along,across,asset,uniform,yaw,burial in members:
            gx = round(cx+along*math.cos(heading)-across*math.sin(heading))
            gy = round(cy-along*math.sin(heading)-across*math.cos(heading))
            target = (gx//19200)<<8 | gy//19200
            if admit_member(target,gx,gy):
                yield throw*8+member,target,gx,gy,asset,uniform,yaw,burial


def fit_outcrop_piece(blocks, gx, gy, asset, uniform, yaw, burial):
    """Fit one outcrop member with visible relief, retrying smaller; None if no scale fits."""
    for factor in OUTCROP_FIELD_RULES["scale_trials"]:
        scale = tuple(uniform*factor*axis for axis in IMPORT_SCALE)
        sample = fitted_sample(blocks,gx,gy,scale,yaw,mesh_vertices(asset),burial,visible_relief=True)
        if sample:
            sample.update(asset=asset,uniform_scale=uniform*factor)
            return sample
    return None


def fit_caldera_piece(blocks, gx, gy, asset, size, yaw, burial):
    """Fit one cluster member with visible relief, retrying at the smaller scale; None if
    neither scale fits."""
    for factor in CALDERA_RULES["scale_trials"]:
        uniform = size*factor
        sample = fitted_sample(blocks,gx,gy,tuple(uniform*axis for axis in IMPORT_SCALE),yaw,
                               mesh_vertices(asset),burial,visible_relief=True)
        if sample:
            sample.update(asset=asset,uniform_scale=uniform)
            return sample
    return None


def caldera_terrain_admitted(control, target, gx, gy):
    """Exposed obsidian, transition rock or dry ash, off the road: the study's texel gate."""
    from tools.biome import production_v1 as p
    a,b,share,road = p._temperate_control_sample(control,target,
        (gx%19200)*control.resolution//19200,(gy%19200)*control.resolution//19200)
    return not (road or (share<255 and a not in CALDERA_TERRAIN_TYPES)
                or (share>0 and b not in CALDERA_TERRAIN_TYPES))


def build_rows(source,cells,fine_mask,key_indices,word,samples):
    from tools.biome import production_v1 as p, contracts_v1 as c
    rows = []
    for ordinal,sample in enumerate(samples):
        if sample['landblock'] != word:
            continue
        x = round(sample['position'][0])-(word>>8)*19200
        y = round(-sample['position'][1])-(word&255)*19200
        z = round(sample['position'][2])
        if not (0 <= x < 19200 and 0 <= y < 19200):
            continue
        cell = cells[(word,x//2400,y//2400)]
        if cell.profile != 'profile/obsidian' or cell.exclusion_bits & ~(1<<c.MaskClass.STATIC):
            continue
        if fine_mask & (1<<((y//150)*128+x//150)):
            continue
        species = 'species/volcanic-wall-'+sample['asset']
        scale = c._q16_16(sample['uniform_scale'])
        yaw = c._turn_i16(-sample['yaw']/360)
        pitch = c._turn_i16(sample['pitch']/360)
        roll = c._turn_i16(sample['roll']/360)
        seed = c._domain_hash('MattekarVolcanicWallV1',p.EXPECTED_SOURCE,struct.pack('<II',word,ordinal))
        salt = int.from_bytes(seed[:8],'little')
        px,py = x//2400,y//2400
        key = c._placement_key(c._placement_preimage(p.EXPECTED_SOURCE,cell.zone_id,word,c.Layer.MICRO,
            px,py,ordinal,salt,cell.profile.encode('ascii'),species.encode('ascii'),x,y,z,scale,
            yaw,pitch,roll,p.PROFILE_REVISION,1,REVISION,p.PRODUCER_REVISION,p.SCHEMA_REVISION))
        rows.append([p.EXPECTED_SOURCE,cell.zone_id,word,c.Layer.MICRO,px,py,ordinal,0,salt,
            key_indices[cell.profile],key_indices[species],x,y,z,scale,yaw,pitch,roll,0,
            p.PROFILE_REVISION,1,REVISION,p.PRODUCER_REVISION,p.SCHEMA_REVISION,key,c._quality_rank(key),
            c.ResponseClass.MICRO_AGGREGATE,p.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE|p.PLACEMENT_FLAG_REMASTERED_ONLY])
    return rows
