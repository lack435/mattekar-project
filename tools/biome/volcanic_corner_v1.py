"""Approved volcanic relief composition, baked into the existing ACBD provider, and the
fracture-relief formation rule the world-wide family port (family_dressing_v1) shares with it."""
import math
import random
import struct
import json
from functools import lru_cache
from pathlib import Path

ASSETS = ('shelf', 'crown', 'ribbon', 'split', 'flakes')
SPECIES = tuple('species/volcanic-fracture-'+name for name in ASSETS)
LANDBLOCKS = (0xB9EE, 0xB9EF, 0xBAEE, 0xBAEF)
REVISION = 2
# The accepted hero formation: one composition frame anchored in absolute AC space.
HERO_ANCHOR_CM = (3569893.36, 4588777.34)
HERO_HEADING = math.radians(-141.55053)
HERO_SEED = 320819
# Kit rules both producers apply to every piece: exposed obsidian only, a slope ceiling, and
# the per-vertex burial fit with its scale retry ladder and 10 cm eight-direction plane fit.
TERRAIN_TYPES = frozenset((6,))
MAX_SLOPE_DEGREES = 43
SCALE_TRIALS = (1.0, .7, .45)
MAX_PLANE_GAP_CM = 10
# The world-wide formation rule (issue #1303): one formation anchor per 96 m lattice cell,
# jittered so a whole formation (radius under 12 m) always stays inside its landblock, admitted
# by world-space patch noise and turned to a seeded heading. The formation's own sample recipe
# (samples) is the hero composition's, re-rolled from the anchor's RNG. The family bake binds
# this table and REVISION into its recipe hash, so a change here moves every world record.
FORMATION_RULES = {"grid_cm": 9600, "origin_cm": 4800, "jitter_cm": 2400, "ordinal_stride": 2,
                   "seed_salt": 0x0B51D1A4, "patch_salt": 0xF0A7, "patch_threshold": .55}


@lru_cache(maxsize=1)
def mesh_bounds():
    root=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/Biome/R3/VolcanicFractureRelief'
    return tuple(tuple(max(abs(v[axis]) for v in json.loads(
        (root/('volcanic-fracture-'+name+'.mesh.json')).read_text())['vertices'])*100
        for axis in (0,1)) for name in ASSETS)


def formation_pieces(anchor, heading, rng):
    """The formation's pieces in absolute AC centimetres around ``anchor``, turned by
    ``heading``: (index within the formation, gx, gy, sample)."""
    ax,ay = anchor
    for index,sample in enumerate(samples(rng)):
        across,along=sample['across'],sample['along']
        gx=round(ax+math.cos(heading)*along-math.sin(heading)*across)
        gy=round(ay-math.sin(heading)*along-math.cos(heading)*across)
        yield index,gx,gy,sample


def candidates(word):
    if word not in LANDBLOCKS:
        return
    for ordinal,gx,gy,sample in formation_pieces(HERO_ANCHOR_CM,HERO_HEADING,random.Random(HERO_SEED)):
        if ((gx//19200)<<8 | gy//19200)==word:
            yield ordinal,gx%19200,gy%19200,sample


def _patch(word, x, y, salt):
    from tools.biome import production_v1 as p
    gx, gy = (word >> 8)*19200+x, (word & 255)*19200+y
    ix, fx = divmod(gx, 1400)
    iy, fy = divmod(gy, 1400)
    tx, ty = fx/1400, fy/1400
    tx, ty = tx*tx*(3-2*tx), ty*ty*(3-2*ty)
    v = [p._temperate_coverage_hash01(ix+dx, iy+dy, salt)
         for dy in (0, 1) for dx in (0, 1)]
    return (v[0]*(1-tx)+v[1]*tx)*(1-ty)+(v[2]*(1-tx)+v[3]*tx)*ty


def formation_stream(word, admit):
    """World-wide formations for one landblock: (ordinal, x, y, sample, heading) per piece,
    landblock-local. ``admit(x, y)`` gates an anchor before its noise roll; every piece of an
    admitted formation is inside the block by construction."""
    rules = FORMATION_RULES
    grid,jitter,salt = rules["grid_cm"],rules["jitter_cm"],rules["seed_salt"]
    block_x,block_y = (word >> 8)*19200,(word & 255)*19200
    for iy,base_y in enumerate(range(rules["origin_cm"],19200,grid)):
        for ix,base_x in enumerate(range(rules["origin_cm"],19200,grid)):
            anchor = iy*rules["ordinal_stride"]+ix
            rng = random.Random(word*65537 ^ anchor ^ salt)
            x = base_x+rng.randint(-jitter,jitter)
            y = base_y+rng.randint(-jitter,jitter)
            if not admit(x,y):
                continue
            if _patch(word,x,y,rules["patch_salt"]) < rules["patch_threshold"]:
                continue
            heading = rng.uniform(0,math.tau)
            for index,gx,gy,sample in formation_pieces((block_x+x,block_y+y),heading,rng):
                yield anchor*256+index,gx-block_x,gy-block_y,sample,heading


def fitted_height(blocks, word, x, y, z, variant, scale, yaw, pitch, roll, burial):
    """Bury every skirt vertex using the quantized transform sent to UE."""
    from tools.biome import production_v1 as p
    from tools.biome.volcanic_wall_v1 import mesh_vertices, rotate
    angles = tuple(value*math.tau/32768 for value in (pitch, roll, -yaw))
    skirt, peak = -math.inf, -math.inf
    for vx, vy, vz in mesh_vertices(ASSETS[variant]):
        dx, dy, dz = rotate((vx*scale/65536, vy*scale/65536, vz*scale/65536), *angles)
        ground = p._wrapped_position_height(blocks, word, round(x+dx), round(y-dy))
        if ground is None:
            return None
        gap = z+dz-ground
        peak = max(peak, gap)
        if vz <= -7.4:
            skirt = max(skirt, gap)
    # Keep a low broken face, with a buried rim instead of a floating cut edge.
    depth = math.ceil(max(burial, skirt+2, peak-14))
    if peak-depth < 2:
        return None
    return z-depth


def fit_piece(blocks, word, x, y, sample, base_heading):
    """Fit one formation piece to the terrain under it: the slope ceiling, the eight-direction
    plane fit at each scale of the retry ladder, then the per-vertex burial. Returns
    (variant, scale_q16, yaw, pitch, roll, z) or None when no scale fits."""
    from tools.biome import production_v1 as p
    from tools.biome import contracts_v1 as c
    block=blocks[word]
    rise_x,rise_y=p._terrain_gradient(block,x,y)
    if math.hypot(rise_x,rise_y)>2400*math.tan(math.radians(MAX_SLOPE_DEGREES)):
        return None
    z=p._position_height(block,x,y)
    heading=base_heading+sample['heading']
    variant=sample['variant']
    # ACBD's uniform scale keeps the existing placement contract. Low authored flakes
    # and burial taper the edge instead of adding a second per-instance transform format.
    scale=sample['scale']*math.sqrt(sample['aspect'])
    yaw=c._turn_i16(-heading/math.tau)
    pitch,roll=p._surface_orientation(rise_x,rise_y)
    fitted=False
    for trial in (scale*factor for factor in SCALE_TRIALS):
        fitted=True
        for dx,dy in ((1,0),(-1,0),(0,1),(0,-1),(.7,.7),(-.7,.7),(.7,-.7),(-.7,-.7)):
            lx=mesh_bounds()[variant][0]*trial*dx
            ly=mesh_bounds()[variant][1]*trial*dy
            ox=round(math.cos(heading)*lx-math.sin(heading)*ly)
            oy=round(-math.sin(heading)*lx-math.cos(heading)*ly)
            actual=p._wrapped_position_height(blocks,word,x+ox,y+oy)
            if actual is None or abs(actual-z-(rise_x*ox+rise_y*oy)/2400)>MAX_PLANE_GAP_CM:
                fitted=False;break
        if fitted:
            fitted_z=fitted_height(blocks,word,x,y,z,variant,
                c._q16_16(trial),yaw,pitch,roll,sample['bury'])
            if fitted_z is not None:
                scale=trial;break
            fitted=False
    if not fitted:
        return None
    return variant,c._q16_16(scale),yaw,pitch,roll,fitted_z


def build_rows(source,cells,control,fine_mask,key_indices,word,candidate_rows=None):
    from tools.biome import production_v1 as p
    from tools.biome import contracts_v1 as c
    rows=[]
    if word not in LANDBLOCKS:
        return rows
    if candidate_rows is None:
        candidate_rows=candidates(word)
    for ordinal,x,y,sample in candidate_rows:
        cell=cells[(word,x//2400,y//2400)]
        if cell.profile!='profile/obsidian' or cell.exclusion_bits & ~(1<<c.MaskClass.STATIC):
            continue
        # Fine scenery clearance applies at the center; shallow edges may meet scenery.
        if fine_mask & (1 << ((y//150)*128+x//150)):
            continue
        # Admit exposed obsidian only, never roads, snow, lava, water or unknown control.
        a,b,blend,road=p._temperate_control_sample(control,word,x*control.resolution//19200,y*control.resolution//19200)
        if road or (blend<255 and a not in TERRAIN_TYPES) or (blend>0 and b not in TERRAIN_TYPES):
            continue
        fit=fit_piece(source.blocks,word,x,y,sample,HERO_HEADING)
        if fit is None:
            continue
        variant,scale,yaw,pitch,roll,z=fit
        species=SPECIES[variant]
        seed=c._domain_hash('MattekarVolcanicReliefV1',p.EXPECTED_SOURCE,struct.pack('<II',word,ordinal))
        salt=int.from_bytes(seed[:8],'little')
        px,py=x//2400,y//2400
        key=c._placement_key(c._placement_preimage(p.EXPECTED_SOURCE,cell.zone_id,word,c.Layer.MICRO,
            px,py,ordinal,salt,cell.profile.encode('ascii'),species.encode('ascii'),x,y,z,scale,
            yaw,pitch,roll,p.PROFILE_REVISION,1,REVISION,p.PRODUCER_REVISION,p.SCHEMA_REVISION))
        rows.append([p.EXPECTED_SOURCE,cell.zone_id,word,c.Layer.MICRO,px,py,ordinal,0,salt,
            key_indices[cell.profile],key_indices[species],x,y,z,scale,yaw,pitch,roll,0,
            p.PROFILE_REVISION,1,REVISION,p.PRODUCER_REVISION,p.SCHEMA_REVISION,key,c._quality_rank(key),
            c.ResponseClass.MICRO_AGGREGATE,p.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE|p.PLACEMENT_FLAG_REMASTERED_ONLY])
    return rows


def samples(rng=None):
    """The formation's sample recipe: a 14x13 field of pieces inside a 9.6 x 11.3 m ellipse,
    feathered into flakes at its edge. With no ``rng`` this is the hero composition's field."""
    if rng is None:
        rng = random.Random(HERO_SEED)
    for row in range(14):
        for col in range(13):
            across = (col-6)*150 + rng.uniform(-58, 58)
            along = (row-7)*150 + rng.uniform(-58, 58)
            radius = math.hypot(across/960, (along+120)/1130)
            if radius >= 1:
                continue
            edge = min(1.0, (1-radius)/.32)
            edge = edge*edge*(3-2*edge)
            # Flakes carry the final metres into the unchanged ground without a hard rim.
            variant = 4 if edge < .45 else rng.choices(range(5), (2, 2, 3, 2, 1))[0]
            scale = rng.uniform(.48, .73)
            if variant == 4:
                scale *= rng.uniform(.85, 1.15)
            yield {'across': across, 'along': along, 'variant': variant,
                   'heading': rng.uniform(-.75, .95), 'scale': scale,
                   'aspect': rng.uniform(.78, 1.14),
                   'height': rng.uniform(.62, .83)*(.28+.72*edge),
                   'bury': 2.0 + 2.5*(1-edge)}
