"""Regional footprint in AC world metres. Preview extents are a separate input."""
import json
from functools import lru_cache
from pathlib import Path

import numpy as np
from tools.biome import family_v1 as families


@lru_cache(maxsize=1)
def recipe():
    return json.loads((Path(__file__).with_name('data') / 'northern_direlands.json').read_text())


def region():
    spec=recipe()
    points=spec['boundary']
    points=points[:5]+spec['north_headland_between_points_5_and_6']+points[5:]
    return (np.array(points)+101.95)*240., spec['inside_feather_m']


def footprint(east,north):
    vertices,feather=region()
    inside=False
    distance2=np.inf
    for (x,y),(xx,yy) in zip(vertices,np.roll(vertices,-1,axis=0)):
        dx,dy=xx-x,yy-y
        if dy:
            inside=inside ^ (((north>y)!=(north>yy)) & (east<x+(north-y)*dx/dy))
        t=np.clip(((east-x)*dx+(north-y)*dy)/(dx*dx+dy*dy),0.,1.)
        distance2=np.minimum(distance2,(east-x-t*dx)**2+(north-y-t*dy)**2)
    transition=recipe()['southeast_transition']
    cx,cy=vertices[transition['center_point']-1]
    near,far=transition['full_width_for_m'],transition['taper_to_default_by_m']
    reach=np.clip((far-np.hypot(east-cx,north-cy))/(far-near),0.,1.)
    width=feather+(transition['inside_feather_m']-feather)*reach**2*(3.-2.*reach)
    t=np.clip(np.sqrt(distance2)/width,0.,1.)
    return inside,t*t*(3.-2.*t)*inside


def block_weights(control,word):
    """Read only this block's two retail layers. Any contributing water wins."""
    idx,wgt=(np.frombuffer(b,np.uint8).reshape(control.resolution,control.resolution,2)
             for b in control.decode(word))
    a,b=idx[:,:,0],idx[:,:,1]
    wb=wgt[:,:,0]
    wet=np.isin(a,list(families.WATER_TERRAIN_TYPES)) & (wb!=255)
    wet|=np.isin(b,list(families.WATER_TERRAIN_TYPES)) & (wb!=0)
    types=set(families.FAMILY_TERRAIN_TYPES[families.OBSIDIAN])
    if (np.any(np.isin(a,list(families.VOLCANIC_CONTEXT_TERRAIN_TYPES)) & (wb!=255)) or
        np.any(np.isin(b,list(families.VOLCANIC_CONTEXT_TERRAIN_TYPES)) & (wb!=0))):
        types.update(k for k,v in families.VOLCANIC_CONTEXT_FAMILY.items() if v==families.OBSIDIAN)
    volcanic=(np.isin(a,list(types))*(255-wb)+np.isin(b,list(types))*wb)/255.
    t=np.clip((volcanic-.035)/(.5-.035),0.,1.)
    return wet,volcanic,(1.-t*t*(3.-2.*t))*(~wet)
