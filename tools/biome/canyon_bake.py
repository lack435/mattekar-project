"""Bake selected Northern Direlands landblocks from one regional drainage solve.

Run with python -m tools.biome.canyon_bake OUTPUT SW_WORD NE_WORD [... pairs].
Tiles group by the same 17-landblock chunks as the biome tiers. Texels are
1.5 m, north at the top. Placements are in block-local metres, Y south.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import json
import math
from pathlib import Path
from tempfile import NamedTemporaryFile

import numpy as np
from PIL import Image, ImageFilter

from tools.biome import canyon_plants, scenery_footprints_v1
from tools.biome.canyon_coast import shoreline_sampler, thin_shore_scenery
from tools.biome.canyon_drainage import Elevations, regional_routes
from tools.biome.canyon_region import block_weights, footprint, region
from tools.biome.production_source_v1 import read_terrain_control


def smooth(low, high, value):
    t = np.clip((value-low)/(high-low), 0., 1.)
    return t*t*(3.-2.*t)


def noise(x, y, scale, seed):
    x, y = x/scale, y/scale
    i, j = np.floor(x), np.floor(y)
    u, v = smooth(0, 1, x-i), smooth(0, 1, y-j)
    def corner(dx, dy):
        n = np.sin((i+dx)*127.1+(j+dy)*311.7+seed)*43758.5453
        return n-np.floor(n)
    return ((1-v)*((1-u)*corner(0,0)+u*corner(1,0))+
            v*((1-u)*corner(0,1)+u*corner(1,1)))


def channel_fields(routes, x, y):
    """Rasterize in world space, including segments either side of tile edges."""
    wash, inside, outside = (np.zeros_like(x) for _ in range(3))
    for route in routes:
        delta = np.diff(route[:, :2], axis=0)
        stations = np.r_[0., np.cumsum(np.linalg.norm(delta, axis=1))]
        for k, ((ax, ay, r), (bx, by, rr)) in enumerate(zip(route, route[1:])):
            reach = 2.5*max(r,rr)
            cols = np.flatnonzero((x[0] >= min(ax,bx)-reach) & (x[0] <= max(ax,bx)+reach))
            rows = np.flatnonzero((y[:,0] >= min(ay,by)-reach) & (y[:,0] <= max(ay,by)+reach))
            if not cols.size or not rows.size:
                continue
            patch = np.s_[rows[0]:rows[-1]+1,cols[0]:cols[-1]+1]
            px, py = x[patch]-ax, y[patch]-ay
            dx, dy = delta[k]
            length = math.hypot(dx,dy)
            t = np.clip((px*dx+py*dy)/(length*length),0.,1.)
            radius = r+t*(rr-r)
            along = stations[k]+t*length
            wave = np.sin(.047*along+.0007*route[0,0])
            # Bends ease to zero at both ends so tributaries meet exactly.
            bend = .33*radius*wave*smooth(0.,22.,np.minimum(along,stations[-1]-along))
            dist = np.hypot(px-t*dx+bend*dy/length,py-t*dy-bend*dx/length)/radius
            side = ((dx*py-dy*px)/length-bend)/radius
            bar = (1-smooth(.12,.81,np.abs(side-.55*np.sign(wave))))*(1-smooth(.7,1.1,dist))
            for grid, values in ((wash,1-smooth(.38,1.,dist)),(inside,bar*(.3+.7*abs(wave))),
                                 (outside,(1-smooth(.1,.5,abs(side+np.sign(wave))))*(1-smooth(.9,1.4,dist)))):
                np.maximum(grid[patch],values,out=grid[patch])
    return wash,inside,outside


def tile_fields(elevations, routes, word, control, footprints):
    bx, by = divmod(word,256)
    offset = (np.arange(128)+.5)*1.5
    x,y = np.meshgrid(bx*192+offset,(by+1)*192-offset)
    z = elevations.sample(x,y)
    dx = (elevations.sample(x+8,y)-elevations.sample(x-8,y))/16
    dy = (elevations.sample(x,y-8)-elevations.sample(x,y+8))/16
    grade = np.hypot(dx,dy)
    shoulder = z-sum(elevations.sample(x+a,y+b) for a,b in ((36,0),(-36,0),(0,36),(0,-36)))/4
    wash,inner,outer = channel_fields(routes,x,y)
    coarse,fine = noise(x,y,73,217),noise(x,y,24,102)
    rock = smooth(.18,.80,.55+.85*(coarse-.5)+.4*(fine-.5)+.26*np.tanh(shoulder/3))
    rock *= (1-smooth(.50,.94,grade))*(1-smooth(.22,.76,wash))
    talus = smooth(.15,.64,grade)*(1-smooth(.80,1.65,grade))*smooth(-.3,2.,-shoulder)*fine
    scale = np.sqrt(1+grade*grade)
    paint = np.stack((rock,wash,talus,inner),axis=-1)
    banks = np.stack((.5-.5*dx/scale,.5-.5*dy/scale,inner,outer),axis=-1)
    native = block_weights(control,word)[2][::-1]
    road = np.frombuffer(control.decode(word)[1],np.uint8).reshape(128,128,2)[::-1,:,1]/255.
    weight = footprint(x,y)[1]*native*(1-road)
    mask = footprints.fine_masks[128].get(word)
    allowed = np.zeros_like(weight)
    if mask is not None:
        occupied = np.unpackbits(np.frombuffer(mask.to_bytes(2048,'little'),np.uint8),
                                 bitorder='little').reshape(128,128)[::-1]
        allowed = weight*(1-occupied)
    return paint,banks,weight,allowed


def placements(word, paint, banks, allow):
    rng = np.random.default_rng(217+word)
    plants = canyon_plants.place(word,paint,banks)
    mask = np.asarray(Image.fromarray(np.uint8(255*allow)).filter(ImageFilter.MinFilter(3)))/255.
    def keep(row):
        x,y = row[:2]
        return 0 <= x < 192 and 0 <= y < 192 and rng.random() < mask[int(y/1.5),int(x/1.5)]
    plants = {k:[row for row in rows if keep(row)] for k,rows in plants.items()}
    gravel = {'stones':[], 'grass':[], 'wood':[], 'replaced':[]}
    plates, chips, grass = [],[],[]
    # Sample shingle most densely on the bars. Bare sand remains visible
    # between deposits, with rim tussocks just outside the main gravel bed.
    for j,i in zip(*np.nonzero(allow>.001)):
        rock,wash,talus,bar = paint[j,i]
        x,y = (i+rng.random())*1.5,(j+rng.random())*1.5
        if not keep((x,y)):
            continue
        if wash>.1 and rng.random()<wash*(.12+.85*bar):
            for _ in range(1+int(bar*3)):
                px,py=x+rng.uniform(-.48,.48),y+rng.uniform(-.48,.48)
                if not (0 <= px < 192 and 0 <= py < 192) or allow[int(py/1.5),int(px/1.5)]<=0:
                    continue
                r = 2.+(19.+18.*bar)*rng.random()**2.2
                gravel['stones'].append([px,py,r,rng.uniform(.6,.97),min(8.8,r*.37),
                                         rng.uniform(0.,360.),int(rng.integers(13))])
        elif .04<wash<.32 and rng.random()<.08:
            gravel['grass'].append([x,y,rng.uniform(.82,1.65),float(rng.uniform(0,360))])
        elif rng.random()<.0015*rock:
            radius = rng.uniform(.35,1.45)
            plates.append([x,y,radius,radius*rng.uniform(.5,.82),rng.uniform(.045,.115),
                           rng.uniform(-29,32),int(rng.integers(1<<30))])
        elif rng.random()<.024*(.2+rock+talus)*(1.-wash):
            chips.append([x,y,rng.uniform(0,math.tau),rng.uniform(.74,1.14),int(rng.integers(9))])
        elif rng.random()<.003*(.3+rock):
            grass.append([x,y,rng.uniform(.33,.84),rng.uniform(0,360)])
    return dict(canyon_plants=plants,wash_gravel=gravel,plates=plates,chip_patches=chips,grass=grass)


def eligible_words(control):
    """Include a block when any non-road, non-volcanic land texel can receive canyon."""
    polygon, _ = region()
    low = np.floor(polygon.min(axis=0)/192).astype(int)
    high = np.floor(polygon.max(axis=0)/192).astype(int)
    edges = np.roll(polygon,-1,axis=0)-polygon
    lengths = (edges*edges).sum(axis=1)
    offset = (np.arange(128)+.5)*1.5
    for x in range(low[0],high[0]+1):
        for y in range(low[1],high[1]+1):
            center = np.array([x*192+96,y*192+96])
            delta = center-polygon
            along = np.clip((delta*edges).sum(axis=1)/lengths,0.,1.)
            near_edge = np.linalg.norm(delta-edges*along[:,None],axis=1).min() <= math.hypot(96,96)
            if not near_edge and not footprint(*center)[0]:
                continue
            word = x*256+y
            permitted = block_weights(control,word)[2]>0
            roads = np.frombuffer(control.decode(word)[1],np.uint8).reshape(128,128,2)[:,:,1]
            permitted &= roads<255
            if near_edge:
                permitted &= footprint(*np.meshgrid(x*192+offset,y*192+offset))[1]>0
            if permitted.any():
                yield word


def bake(assets, dest, words):
    elevations = Elevations(assets/'terrain_world.bin')
    routes = regional_routes(elevations)
    boxes = np.array([[*r[:,:2].min(axis=0),*r[:,:2].max(axis=0)] for r in routes])
    control = read_terrain_control(assets/'terrain_control.bin')
    shore_distance = shoreline_sampler(control)
    footprints = scenery_footprints_v1.read(assets/'biome_scenery_footprints_v1.acbf',
                                            required_targets=tuple(sorted(words)))
    for word in sorted(words):
        bx,by = divmod(word,256)
        hit = ((boxes[:,0] < (bx+1)*192+25) & (boxes[:,2] > bx*192-25) &
               (boxes[:,1] < (by+1)*192+25) & (boxes[:,3] > by*192-25))
        paint,banks,weight,allow = tile_fields(elevations,[routes[n] for n in np.flatnonzero(hit)],
                                              word,control,footprints)
        scenery = placements(word,paint,banks,allow)
        encoded_weight = np.rint(255*weight).astype('u1')
        distance = shore_distance(word)
        if distance is not None:
            offset = (np.arange(128)+.5)*1.5
            x,y = np.meshgrid(bx*192+offset,(by+1)*192-offset)
            width = 33.+22.*noise(x,y,62.,834)
            inland = np.maximum(smooth(0.,width,distance), smooth(2.,11.,elevations.sample(x,y)))
            encoded_weight = np.rint(encoded_weight*inland).astype('u1')
            thin_shore_scenery(word,scenery,inland)
        chunk = dest/f'{bx//17*17:02x}{by//17*17:02x}'
        chunk.mkdir(exist_ok=True,parents=True)
        # A single file owns material, eligibility and placements for this
        # block. Replace atomically so an interrupted rebake is safe to retry.
        target = chunk/f'{word:04x}.npz'
        with NamedTemporaryFile(dir=chunk, prefix=target.stem+'-', suffix='.tmp', delete=False) as output:
            temporary = Path(output.name)
        try:
            with temporary.open('wb') as output:
                np.savez_compressed(output,paint=np.rint(255*paint).astype('u1'),
                                    banks=np.rint(255*banks).astype('u1'),weight=encoded_weight,
                                    scenery=np.frombuffer(json.dumps(scenery,separators=(',',':')).encode(),np.uint8))
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)
    return len(words)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path)
    parser.add_argument('corners',nargs='*',type=lambda value:int(value,16))
    parser.add_argument('--region',action='store_true',help='Bake every eligible Northern Direlands landblock')
    parser.add_argument('--jobs', type=int, default=1, help='Number of independent bake workers')
    parser.add_argument('--assets',type=Path,default=Path('ue/Content/AcAssets'))
    args = parser.parse_args()
    if args.region == bool(args.corners) or len(args.corners)%2:
        parser.error('Supply southwest and northeast landblock for each rectangle')
    words = set()
    for sw,ne in zip(args.corners[::2],args.corners[1::2]):
        if not (0<=sw>>8<=ne>>8<255 and 0<=(sw&255)<=(ne&255)<255):
            parser.error('Invalid landblock rectangle')
        words.update((x<<8)|y for x in range(sw>>8,(ne>>8)+1) for y in range(sw&255,(ne&255)+1))
    if args.region:
        words = set(eligible_words(read_terrain_control(args.assets/'terrain_control.bin')))
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    jobs = min(args.jobs, len(words))
    if jobs > 1:
        ordered = sorted(words)
        count = 0
        with ProcessPoolExecutor(max_workers=jobs) as workers:
            tasks = [workers.submit(bake, args.assets, args.output, ordered[i::jobs]) for i in range(jobs)]
            for task in as_completed(tasks):
                count += task.result()
                print(f'Baked {count}/{len(words)} landblocks', flush=True)
    else:
        print('Baked', bake(args.assets,args.output,words), 'landblocks')
