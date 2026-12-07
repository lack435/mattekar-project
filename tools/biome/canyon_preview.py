"""Prepare baked regional tiles for the live canyon art study in PIE."""
import argparse
import hashlib
from pathlib import Path

import numpy as np
from PIL import Image

from tools.biome.canyon_drainage import Elevations
from ue.Tools.manifest_io import write_json_atomic


def grass_exclusion(banks, weight):
    """Fade meadow cover from 28 to 40 degrees within the canyon material.

    The two encoded horizontal components of the unit normal have length
    sin(slope). The native placement planner indexes rows from the south.
    """
    normal_xy = banks[:, :, :2].astype(np.float32) * (2 / 255) - 1
    low, high = np.sin(np.radians([28., 40.]))
    t = np.clip((np.linalg.norm(normal_xy, axis=2) - low) / (high - low), 0., 1.)
    return np.rint(weight * t*t*(3-2*t)).astype('u1')[::-1].tobytes()


def prepare(tiles, output, elevations, sw, ne, *, chunk=None, eligible=None, window_name=None):
    x0,y0 = divmod(sw,256)
    x1,y1 = divmod(ne,256)
    width,height = x1-x0+1,y1-y0+1
    arrays = {name:np.zeros((128*height,128*width)+channels,'u1')
              for name,channels in [('paint',(4,)),('banks',(4,)),('weight',())]}
    prefix = f'Canyon{sw:04X}{ne:04X}' if chunk is None else f'Canyon{chunk:04X}'
    if window_name:
        prefix = window_name
    dest = output/prefix
    dest.mkdir(parents=True,exist_ok=True)
    owned = []
    for x in range(x0,x1+1):
        for y in range(y0,y1+1):
            word = x*256+y
            if eligible is not None and word not in eligible:
                continue
            tile_chunk = (x//17*17)*256+y//17*17
            with np.load(tiles/f'{tile_chunk:04x}'/f'{word:04x}.npz',allow_pickle=False) as data:
                l,b = (x-x0)*128,(y1-y)*128
                for name,values in arrays.items():
                    values[b:b+128,l:l+128] = data[name]
                if chunk is None or tile_chunk == chunk:
                    owned.append(word)
                    (dest/f'{word:04x}.json').write_bytes(data['scenery'].tobytes())
    bounds = [0,width*192,0,height*192]
    origin = [x0*19200,-(y1+1)*19200,0]
    extra = {}
    # Only the temporary inspection window has an outer rim. Neighbouring
    # baked chunks meet at full strength in the original tier files.
    if chunk is None:
        j,i = np.indices(arrays['weight'].shape)
        distance = 1.5*np.minimum.reduce((i+.5,j+.5,width*128-i-.5,height*128-j-.5))
        fade = np.clip(distance/78.,0.,1.)
        fade *= fade*(3.-2.*fade)
        arrays['weight'] = np.rint(arrays['weight']*fade).astype('u1')
    if chunk is not None or window_name:
        # The approved east-rim projection is shared across chunk boundaries.
        regional_origin = [595200,-2438400,0]
        ox,oy = [(origin[i]-regional_origin[i])//100 for i in (0,1)]
        origin = regional_origin
        bounds = [ox,ox+width*192,oy,oy+height*192]
        extra = dict(offset_m=[ox,oy],landblocks=owned)
    for word in owned:
        x,y = divmod(word,256)
        col,row = (x-x0)*128,(y1-y)*128
        block = np.s_[row:row+128,col:col+128]
        (dest/f'{word:04x}.grass').write_bytes(grass_exclusion(arrays['banks'][block],arrays['weight'][block]))
    material = dict(bounds=bounds)
    for name,key,revision in [('paint','texture','revision'),('banks','slope_texture','slope_revision'),
                              ('weight','region_texture','region_revision')]:
        pixels = arrays[name]
        material[key] = prefix+name
        material[revision] = hashlib.blake2s(pixels.tobytes()).hexdigest()[:10]
        Image.fromarray(pixels).save(dest/(material[key]+'.png'))
    # A one-cell halo lets fitted geometry sample both sides of a block edge.
    yy = np.clip(np.arange(y0*8-1,(y1+1)*8+2),0,elevations.grid.shape[0]-1)
    xx = np.clip(np.arange(x0*8-1,(x1+1)*8+2),0,elevations.grid.shape[1]-1)
    grid = elevations.grid[np.ix_(yy,xx)]
    scene = dict(sw=sw,ne=ne,bounds=bounds,origin_absolute_ue_cm=origin,grass_masks=True,
                 pavement_region=material,heights=grid.tolist(),**extra)
    write_json_atomic(dest/'scene.json',scene)
    (dest/'weight.bin').write_bytes(arrays['weight'].tobytes())


def prepare_chunks(tiles, output, assets, chunks=None):
    from tools.biome.canyon_bake import eligible_words, read_terrain_control
    eligible = set(eligible_words(read_terrain_control(assets/'terrain_control.bin')))
    elevations = Elevations(assets/'terrain_world.bin')
    owners = {(w>>8)//17*17*256+(w&255)//17*17 for w in eligible}
    if chunks is None:
        chunks = sorted(owners)
    for chunk in chunks:
        if chunk not in owners:
            raise ValueError(f'No eligible landblocks in chunk {chunk:04X}')
        x,y = divmod(chunk,256)
        prepare(tiles,output,elevations,max(0,x-1)*256+max(0,y-1),
                min(254,x+17)*256+min(254,y+17),chunk=chunk,eligible=eligible)
        print(f'Prepared Canyon{chunk:04X}', flush=True)


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tiles',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('sw',nargs='?',type=lambda v:int(v,16))
    parser.add_argument('ne',nargs='?',type=lambda v:int(v,16))
    parser.add_argument('--chunk',action='store_true',help='Prepare one 17-block chunk with neighboring samples')
    parser.add_argument('--region',action='store_true',help='Prepare every eligible chunk for packaging')
    args = parser.parse_args()
    assets = Path('ue/Content/AcAssets')
    if args.region:
        if args.chunk or args.sw is not None:
            parser.error('--region takes no block coordinates')
        prepare_chunks(args.tiles,args.output,assets)
    elif args.chunk:
        if args.sw is None:
            parser.error('--chunk needs a chunk origin')
        x,y = divmod(args.sw,256)
        if args.ne is not None or x%17 or y%17 or not (0<=min(x,y)<=max(x,y)<255):
            parser.error('Supply a single 17-block chunk origin')
        prepare_chunks(args.tiles,args.output,assets,[args.sw])
    elif args.ne is None:
        parser.error('Supply a northeast landblock or use --chunk')
    else:
        prepare(args.tiles,args.output,Elevations(assets/'terrain_world.bin'),args.sw,args.ne)
