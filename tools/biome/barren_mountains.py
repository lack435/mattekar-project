"""Bake selected barren mountain pages from native rock, relief and river contacts.

Run with python -m tools.biome.barren_mountains --output <archive> <page> ...
Images have a one-sample gutter. Instance roots belong to the page interior.
"""
import argparse
import io
import math
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import numpy as np
from PIL import Image

from tools.biome import scenery_footprints_v1
from tools.biome.canyon_drainage import Elevations
from tools.biome.tundra_slate_bake import (
    WORLD_MIN_FROZEN_VERTICES,
    frozen_field,
    grass_weights,
    slate_weights,
    volcanic_mask,
)
from tools.biome.wetland_fields import distance, noise, smooth
from tools.biome.wetland_world import WetlandWorld

STEP = 3
SIDE = 192 // STEP
MIN_BARREN_ROCK_VERTICES = 64
# Kind, local east/north (m), native height, gradients, yaw, length, width ratio.
INSTANCE = struct.Struct("<B8f")
PACKED_INSTANCE = struct.Struct("<BHHfhhHHH")


def context_grid(world, heights, word):
    """Native 24 m lattice with enough outside seeds to finish the 192 m fade."""
    bx, by = divmod(word, 256)
    pad = 10
    cells = np.arange(-pad, 9 + pad)
    east, north = np.meshgrid(bx * 8 + cells, by * 8 + cells)
    kinds = np.full(east.shape, 255, np.uint8)
    for x in np.unique(east // 8):
        for y in np.unique(north // 8):
            if not (0 <= x < 255 and 0 <= y < 255):
                continue
            record = world.terrain.record(int(x * 256 + y))
            if record is None:
                continue
            use = (east // 8 == x) & (north // 8 == y)
            kinds[use] = (record[1][north[use] % 8, east[use] % 8] >> 2) & 31
    z = heights.grid[np.clip(north, 0, 2040), np.clip(east, 0, 2040)]
    high = np.pad(z, 2, mode="edge")
    spans = [high[y:y+len(z), x:x+len(z)] for y in (0, 2, 4) for x in (0, 2, 4)]
    relief = np.nanmax(spans, axis=0) - np.nanmin(spans, axis=0)
    rock = np.isin(kinds, (0, 13, 14))
    ice = np.isin(kinds, (2, 15))
    near = distance((rock | ice) & (relief >= 19), 24, 216)
    # Blur the dominant rock/grass classification across native face boundaries.
    channels = []
    for field in (rock, np.isin(kinds, (1, 3, 9)), ice, 1-smooth(94, 192, near)):
        edge = np.pad(field.astype(float), 1, mode="edge")
        channels.append(sum(w * edge[j:j+len(z), i:i+len(z)] for j, wy in enumerate((1,2,1))
                            for i, wx in enumerate((1,2,1)) for w in (wy*wx/16,)))
    return np.stack(channels, axis=-1), pad


def pack_instances(rows):
    """Quantize float32 mountain placements to compact 19-byte ACM2 records."""
    packed = bytearray()
    for kind, east, north, height, gx, gy, yaw, length, width in INSTANCE.iter_unpack(rows):
        packed.extend(PACKED_INSTANCE.pack(
            kind,
            max(0, min(38399, round(east * 200))),
            max(0, min(38399, round(north * 200))),
            height,
            max(-32768, min(32767, round(gx * 4096))),
            max(-32768, min(32767, round(gy * 4096))),
            round((yaw % math.tau) / math.tau * 65536) % 65536,
            max(1, min(40959, round(length * 4096))),
            max(1, min(32768, round(width * 16384))),
        ))
    return bytes(packed)


def world_context(world, heights, blocked_words=()):
    """Discover all non-tundra, non-volcanic barren mountain massifs across Dereth.

    Returns (channels, words) where channels is a (2041, 2041, 4) float32 grid of
    blurred (rock, grass, ice, affinity) matching context_grid(), guaranteeing
    affinity feathers smoothly to zero at every outer perimeter and before any
    landblock owned by a higher-priority regional ground shader.
    """
    terrain = np.full((255 * 8 + 1, 255 * 8 + 1), 255, np.uint8)
    for by in range(255):
        for bx in range(255):
            rec = world.terrain.record((bx << 8) | by)
            if rec is None:
                continue
            i, j = by * 8, bx * 8
            terrain[i:i+9, j:j+9] = (rec[1] >> 2) & 31
    z = heights.grid
    high = np.pad(z, 2, mode="edge")
    spans = [high[y:y+len(z), x:x+len(z)] for y in (0, 2, 4) for x in (0, 2, 4)]
    relief = np.nanmax(spans, axis=0) - np.nanmin(spans, axis=0)
    volcanic = volcanic_mask(terrain)
    tundra_field = frozen_field(terrain, volcanic, min_vertices=WORLD_MIN_FROZEN_VERTICES)
    tundra_slate = slate_weights(terrain, field=tundra_field, volcanic=volcanic)
    tundra_grass = grass_weights(terrain, tundra_slate, volcanic=volcanic)

    # Landblocks owned by higher-priority shaders that cannot compose with
    # MI_BarrenMountains (Canyon and Wetland) stay blocked and feathered to
    # zero before their border. Tundra and DesertCoast compose directly with
    # BarrenMountains on overlap pages.
    blocked_set = set(blocked_words)
    blocked_vertices = np.zeros_like(tundra_field)
    for word in blocked_set:
        bx, by = divmod(word, 256)
        if 0 <= bx < 255 and 0 <= by < 255:
            blocked_vertices[by*8:by*8+9, bx*8:bx*8+9] = True

    rock = np.isin(terrain, (0, 13, 14))
    ice = np.isin(terrain, (2, 15))
    raw_seed = (rock | ice) & (relief >= 19) & ~volcanic & ~tundra_field
    visited = np.zeros_like(raw_seed)
    keep_seed = np.zeros_like(raw_seed)
    height_n, width_n = terrain.shape
    for row, col in zip(*np.nonzero(raw_seed)):
        if visited[row, col]:
            continue
        component = [(row, col)]
        visited[row, col] = True
        barren_rock = 0
        for y, x in component:
            if terrain[y, x] == 0:
                barren_rock += 1
            for ny, nx in ((y-1, x), (y+1, x), (y, x-1), (y, x+1)):
                if (0 <= ny < height_n and 0 <= nx < width_n and raw_seed[ny, nx]
                        and not visited[ny, nx]):
                    visited[ny, nx] = True
                    component.append((ny, nx))
        if barren_rock >= MIN_BARREN_ROCK_VERTICES:
            ys, xs = zip(*component)
            keep_seed[ys, xs] = True

    near = distance(keep_seed, 24, 216)
    # Blend Barren Mountains directly out of Tundra snow and slate without a
    # retail gap; feather only around non-composing blocked regions.
    tundra_cover = np.where(tundra_field, 1.0, np.clip(np.maximum(tundra_slate, tundra_grass), 0.0, 1.0))
    clear = distance(blocked_vertices, 24, 192)
    affinity = (1 - smooth(94, 192, near)) * (1 - smooth(0.08, 0.88, tundra_cover)) * smooth(36, 96, clear)
    channels = []
    for field in (rock, np.isin(terrain, (1, 3, 9)), ice, affinity):
        edge = np.pad(field.astype(np.float32), 1, mode="edge")
        blurred = sum(
            np.float32(wy * wx / 16.0) * edge[j:j+height_n, i:i+width_n]
            for j, wy in enumerate((1, 2, 1))
            for i, wx in enumerate((1, 2, 1))
        )
        channels.append(blurred)
    world_channels = np.stack(channels, axis=-1)
    aff_grid = world_channels[..., 3]
    words = [
        (bx << 8) | by
        for bx in range(1, 254)
        for by in range(1, 254)
        if ((bx << 8) | by) not in blocked_set
        and aff_grid[by*8-1:by*8+10, bx*8-1:bx*8+10].any()
    ]
    return world_channels, words


def slice_world_context(world_channels, word, pad=10):
    bx, by = divmod(word, 256)
    h, w = world_channels.shape[:2]
    ys = np.clip(np.arange(by * 8 - pad, by * 8 + 9 + pad), 0, h - 1)
    xs = np.clip(np.arange(bx * 8 - pad, bx * 8 + 9 + pad), 0, w - 1)
    return world_channels[np.ix_(ys, xs)].copy()


def fields(world, heights, word, context_override=None):
    if context_override is not None:
        context, pad = context_override
    else:
        context, pad = context_grid(world, heights, word)
    if not context[pad-1:pad+10, pad-1:pad+10, 3].any():
        return None
    bx, by = divmod(word, 256)
    halo = 15
    axis = (np.arange(-halo, SIDE+halo) + .5) * STEP
    east, north = np.meshgrid(bx*192+axis, by*192+axis)
    grass, sand, water, mineral, road = world.weights(east, -north, [
        (1,3,8,9), (11,), (16,17,18,19,20), (0,2,13,14,15)])
    z = heights.sample(east, north)
    dx = (heights.sample(east+15,north)-heights.sample(east-15,north))/30
    dy = (heights.sample(east,north+15)-heights.sample(east,north-15))/30
    grade = np.hypot(dx, dy)
    hollow = (heights.sample(east+18,north)+heights.sample(east-18,north)
              + heights.sample(east,north+18)+heights.sample(east,north-18))*.25-z
    shore = distance(water>=.5, STEP, 42)-distance(water<.5, STEP, 42)
    toe = distance(grade>.49, STEP, 39)
    x,y = np.meshgrid(pad+axis/24,pad+axis/24)
    i,j = np.floor(x).astype(int),np.floor(y).astype(int)
    u,v = (x-i)[...,None],(y-j)[...,None]
    ctx = ((1-v)*((1-u)*context[j,i]+u*context[j,i+1])
           +v*((1-u)*context[j+1,i]+u*context[j+1,i+1]))
    valid = (1-smooth(.02,.24,road))*(1-smooth(.20,.62,water))
    affinity = ctx[...,3] * valid * np.clip(grass+sand+mineral,0,1)
    patch = noise(east,north,26,6316)*.65+noise(east,north,9,172)*.35
    shoulder = .78*smooth(.70,1.48,grade)*smooth(.34,.74,patch-.055*np.clip(hollow,-3,3))
    ctx[...,0] = np.maximum(ctx[...,0],shoulder*grass)
    apron = grass*(1-smooth(.76,1.39,grade))*(1-.66*shoulder)*smooth(1,10,shore)
    turf = apron*(.75+.25*smooth(-2,3,hollow))
    scree = smooth(.31,.90,grade)*(.26+.74*smooth(-1.5,3.5,hollow))
    scree *= smooth(.26,.64,patch)*np.clip(.60*grass+mineral,0,1)*smooth(2,12,shore)
    bank = sand*(1-smooth(21,38,shore))*(1-smooth(.35,.90,grade))
    ctx[...,3] = affinity
    bank_distance = 39-(39-np.clip(shore,-8,39))*np.clip(sand*(1-smooth(.48,1.,grade)),0,1)
    # A moderately suitable hollow can carry the full turf pigment. Placement
    # keeps the unsaturated suitability so the grass still breaks into clumps.
    turf_color = smooth(0, .74, turf)
    aux = np.stack(((bank_distance+8)/47,toe/39,scree,turf_color),axis=-1)
    # Replace the original slope-aligned strips across the whole eligible soil.
    # Tying removal to the new pockets would leave old clumps around their edges.
    trim = affinity*grass*smooth(1,8,shore)
    colony = .57*noise(east,north,11,9103)+.43*noise(east,north,5,631)
    bands = [turf*smooth(.35,.67,patch)*smooth(.30,.65,colony), scree, bank,
             np.maximum(mineral,shoulder*grass)*smooth(.3,.66,patch)*(1-smooth(.6,1.5,grade))]
    # Prostrate heath gathers on dry mineral benches and in protected pockets.
    # Use a continuous patch field so the colonies can straddle page boundaries.
    shelter = .45 + .32*smooth(-1.8, 2.4, hollow) + .23*(1-smooth(6, 36, toe))
    heath_patch = .64*noise(east, north, 13, 4583) + .36*noise(east, north, 4.8, 811)
    heath = (mineral + .28*grass) * (1-ctx[...,2]) * (1-smooth(.32, .94, grade))
    bands.append(heath*shelter*smooth(.30, .69, heath_patch)*smooth(7, 19, shore))
    # The apron thins out above the benches. Keep a separate habitat for the
    # steep turf there; grass suitability would erase it on the faces we want.
    face = grass * (1-ctx[...,2]) * smooth(.53, 1.08, grade) * smooth(2, 10, shore)
    wind = .90*east + .43*north
    crosswind = -.43*east + .90*north + 6*(noise(east, north, 14, 948)-.5)
    pocket = (.50*noise(wind*.68, crosswind, 7, 5081)
              + .31*noise(east, north, 4.8, 321) + .19*heath_patch)
    bands.append(face*smooth(.41, .64, pocket))
    # Broken outcrops occupy some of the openings between the rooted colonies.
    bands.append(face*(1-smooth(.39, .53, pocket))*smooth(.36, .66, patch))
    bands.append(face)
    take = slice(halo-1, -halo+1)
    return [np.clip(f[take,take],0,1) for f in (ctx,aux,trim,*[affinity*b for b in bands])]


def instances(world, word, bands, heights, obstacles):
    bx, by = divmod(word,256)
    rng = np.random.default_rng(word ^ 0x3AC6)
    rows = bytearray()
    # Kind 5 is selected per root from the apron band at the slope transition.
    recipes = ((0,.25,(.78,1.84)), (1,.07,(.14,.61)), (2,.17,(.10,.32)), (3,.026,(.65,1.8)),
               (4,.095,(1.05,2.85)), (6,.46,(1.05,2.65)), (7,.14,(.65,2.45)),
               (8,1.15,(.55,1.63)))
    for band, (kind, density, size) in zip(bands, recipes):
        count = math.ceil(192**2*density)
        x,y = rng.uniform(0,192,(2,count))
        ix,iy = (x/STEP).astype(int)+1,(y/STEP).astype(int)+1
        keep = rng.random(count)<band[iy,ix]
        east, north = bx*192+x, by*192+y
        water, road = world.weights(east, -north, [(16,17,18,19,20)])
        keep &= (water < .15) & (road < .025)
        z = heights.sample(east,north)
        gx = (heights.sample(east+.16,north)-heights.sample(east-.16,north))/.32
        gy = (heights.sample(east,north+.16)-heights.sample(east,north-.16))/.32
        grade = np.hypot(gx,gy)
        keep &= np.isfinite(z) & (grade <= 2.75)
        if kind in (6, 7, 8):
            keep &= grade > .52
        if kind == 8:
            # Match the open bedding seams in the material in native metres.
            px, py = east-18816, 4224-north
            run, cross = .87*px+.49*py, -.49*px+.87*py
            fold = cross+1.24*np.sin(run*.18+cross*.083)+.43*np.sin(run*.53-cross*.16)
            dist = abs((fold+6.35) % 12.7 - 6.35)
            reach = .5+.31*np.sin(run*.32+cross*.22)+.19*np.sin(run*.65-cross*.17)
            keep &= rng.random(count) < (1-smooth(.10,.68,dist))*smooth(.44,.70,reach)
        if kind == 0:
            # The canopy field spans ledges; the final species must fit the actual face.
            # An independent draw preserves all other placements when tuning this mix.
            face_cover = np.random.default_rng(word ^ 0xB435).random(count) < smooth(.57,1.14,grade)
        if kind == 4:
            ice, _ = world.weights(east, -north, [(2,15)])
            keep &= (ice < .15) & (np.hypot(gx,gy) < 1.0)
        for k in np.flatnonzero(keep):
            bit = int(y[k]/1.5)*128+int(x[k]/1.5)
            if obstacles & (1<<bit):
                continue
            root_kind = 5 if kind == 0 and face_cover[k] else kind
            rows.extend(INSTANCE.pack(root_kind,x[k],y[k],z[k],gx[k],gy[k],rng.uniform(-math.pi,math.pi),
                                      rng.uniform(*size),rng.uniform(.65,1.13)))
    return bytes(rows)


def bake(assets, words, target):
    words = sorted(set(words))
    if not words or any(not (1 <= w//256 <= 253 and 1 <= w%256 <= 253) for w in words):
        raise ValueError("Expected interior outdoor landblocks with complete terrain neighbours")
    world = WetlandWorld(assets)
    heights = Elevations(assets/"terrain_world.bin")
    masks = scenery_footprints_v1.read(assets/scenery_footprints_v1.ARTIFACT_NAME,required_targets=words)
    if set(words) & masks.failed_words:
        raise ValueError("Incomplete scenery footprints in selected pages")
    target.parent.mkdir(parents=True,exist_ok=True)
    counts = {}
    with TemporaryDirectory(dir=target.parent) as scratch:
        output = Path(scratch)/target.name
        with ZipFile(output,"w") as archive:
            for word in words:
                page = fields(world,heights,word)
                if page is None or not page[0][1:-1,1:-1,3].any():
                    continue
                def put(name,data):
                    archive.writestr(ZipInfo(f"{word:04x}/{name}"),data,compress_type=ZIP_DEFLATED)
                for name,field in zip(("context","surface"),page[:2]):
                    buf = io.BytesIO()
                    Image.fromarray(np.uint8(field*255+.5)).save(buf,format="PNG")
                    put(name+".png",buf.getvalue())
                put("trim.bin",np.uint8(255*page[2][1:-1,1:-1]+.5).tobytes())
                rows=instances(world,word,page[3:],heights,masks.fine_masks[128][word])
                put("cover.bin",rows)
                counts[f"{word:04x}"]=len(rows)//INSTANCE.size
        output.replace(target)
    return counts


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("words",nargs="+",type=lambda s:int(s,0))
    parser.add_argument("--assets",type=Path,default=Path("ue/Content/AcAssets"))
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    print(bake(args.assets,args.words,args.output))
