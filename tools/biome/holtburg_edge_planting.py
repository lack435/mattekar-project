"""Authored contact-planting layout for the Holtburg composition audition.

Absolute UE centimetres; source terrain owns height and road/water identity.
This small layout is not yet part of the production biome bake.
"""
import math
import random
from tools.biome.terrain_outcrops import terrain_sample

WORD = 0xA9B4
# Short runs with deliberate gaps at entrances and the open porch.
FOUNDATIONS = (
    ((3252370,-3469854),(3252500,-3469854)),
    ((3253240,-3469604),(3253570,-3469604)),
    ((3253980,-3469604),(3254140,-3469604)),
)
WELL = (3253812,-3471779)
KEEP_CLEAR = ((3255200,-3470070,210),(3252760,-3470100,210),
              (3250550,-3470080,170),(3257640,-3471810,200),
              (3247885,-3472700,200))


def candle_fringe(source, control, scenery):
    """Refine this small prop's four-cell raster halo against its source bounds.

    The live source stand at (3253827,-3471174) has XY half-extents 23 x 74 cm.
    A padded 28 x 78 cm half-box contains it. Keep other scenery cells and roads;
    only replace the stand's verified 2x2 raster footprint with that box.
    """
    from tools.biome.holtburg_grass_study import admitted
    mask=scenery.fine_masks[128][WORD]
    for my in (100,101):
        for mx in (59,60): mask &= ~(1 << (my*128+mx))
    rng=random.Random(904244)
    cx,cy=9027,15174
    rows=[]
    for gy in range(-280,281,22):
        for gx in range(-280,281,22):
            x,y=cx+gx+rng.uniform(-12,12),cy+gy+rng.uniform(-12,12)
            distance=math.hypot(x-cx,y-cy)
            edge=240+35*math.sin(math.atan2(y-cy,x-cx)*3+1)
            if distance>edge or rng.random()>.86: continue
            radius=rng.uniform(20,32)
            clearance=math.hypot(max(abs(x-cx)-28,0),max(abs(y-cy)-78,0))
            if clearance<radius+5: continue
            if not admitted(control,mask,x,y,radius+45): continue
            if any(math.hypot(x-r['position'][0]+0xA9*19200,
                              y+r['position'][1]+0xB4*19200)<24 for r in rows): continue
            z,n=terrain_sample(source.blocks,0xA9*19200+x,-(0xB4*19200+y))
            if n<.94: continue
            if source.blocks[WORD].raw_water_mask & (1<<(int(y//2400)*8+int(x//2400))): continue
            kind='weed' if rng.random()<.16 else ('dry' if rng.random()<.12 else 'grass')
            height=12+30*min(1,max(0,(clearance-30)/170))
            rows.append(dict(position=(0xA9*19200+x,-(0xB4*19200+y),z-.5),
                             yaw=rng.uniform(-180,180),radius=radius,height=height,
                             kind=kind,group='candle'))
    return rows


def pen_grazing(x, y):
    """Grazed interior and worn entrance, in A9B4 local centimetres."""
    edge=min(x-10590,11679-x,y-15448,16108-y)
    t=max(0,min(1,edge/70))
    interior=t*t*(3-2*t)
    # The road-facing rail is missing between posts x=11025 and 11243,
    # at y=15448. Continue short grass through this actual 218 cm opening.
    center=11134+10*math.sin((y-15448)/90)
    width=80+8*math.sin((y-15448)/67)
    across=max(0,min(1,(width-abs(x-center))/35))
    along=max(0,min(1,(y-15080)/110,(15680-y)/110))
    entrance=across*across*(3-2*across)*along*along*(3-2*along)
    return max(interior,entrance)


def pen_grass(source, control, scenery):
    """Audition grass through the verified cow-pen rails and posts.

    These four runs contain only fence pieces. Do not apply this override to
    building footprints or to arbitrary scenery elsewhere in the world.
    """
    from tools.biome.holtburg_grass_study import admitted, candidates
    from tools.biome.holtburg_common import noise, smooth
    original=scenery.fine_masks[128][WORD]
    mask=original
    # The rails/posts span local (10590,15448)..(11679,16108) cm.
    # Their projected mask occupies this ring, including the conservative
    # extra cells beside the rails. The interior's clear cells stay clear.
    for my in range(102,108):
        for mx in range(70,79):
            mask &= ~(1 << (my*128+mx))
    rows=[]
    rng=random.Random(904251)
    for x,y,town_scale,town_yaw in candidates():
        if 10350<x<11950 and 15200<y<16400:
            radius=rng.uniform(45,65)
            if admitted(control,original,x,y,155): continue
            if not admitted(control,mask,x,y,radius+45): continue
            z,n=terrain_sample(source.blocks,0xA9*19200+x,-(0xB4*19200+y))
            if n<.94: continue
            if source.blocks[WORD].raw_water_mask & (1<<(int(y//2400)*8+int(x//2400))): continue
            yaw=rng.uniform(-180,180)
            # Same scale mix and spatial height field as Holtburg's streamed
            # fine grass (AcBiomeDressingTransform.cpp), not a separate tall band.
            if rng.random()<.30: town_scale*=.72
            growth=.7*noise(x/230+31,y/230+17)+.3*noise(x/73,y/73+53)
            height_factor=(.7+2.1*smooth(.36,.64,growth))*(.85+.3*noise(x/19+11,y/19))
            kind='dry' if rng.random()<.12 else 'grass'
            grazed=pen_grazing(x,y)
            patch=.5+.25*math.sin(x/95+y/130)+.25*math.sin(y/71-x/150)
            # Broad, uneven wear leaves short stubble rather than a lawn.
            if patch<.32*grazed: continue
            height_factor*=1-grazed*(.78+.12*patch)
            rows.append(dict(position=(0xA9*19200+x,-(0xB4*19200+y),z-.5),
                yaw=town_yaw,radius=radius,height=20,kind=kind,group='pen',
                town_scale=town_scale,town_height_factor=height_factor))
    return rows


def layout(source, control):
    from tools.biome import production_v1 as production
    rng = random.Random(904191)
    candidates=[]
    for a,b in FOUNDATIONS:
        for _ in range(40):
            t=rng.random()
            if .35<t<.52: continue
            candidates.append((a[0]+(b[0]-a[0])*t+rng.uniform(-30,30),
                               a[1]+(b[1]-a[1])*t+rng.uniform(-65,-20),'foundation'))
    # Leave the front and right-hand approaches to the well open.
    for _ in range(30):
        angle=rng.uniform(.2,2.8)
        radius=rng.uniform(80,115)
        candidates.append((WELL[0]+math.cos(angle)*radius,WELL[1]+math.sin(angle)*radius,'well'))
    rows=[]
    for x,y,group in candidates:
        lx,ly=x-0xA9*19200,-y-0xB4*19200
        if not (0<lx<19200 and 0<ly<19200): continue
        radius=rng.uniform(38,58)
        if any(math.hypot(x-cx,y-cy)<r+radius+2 for cx,cy,r in KEEP_CLEAR): continue
        # Source road coverage bleeds under some facades. Only the explicitly
        # authored foundation runs may touch it, outside the entrance gaps.
        # General margin/post/well scatter remains off the road.
        if group!='foundation' and any(production._temperate_control_sample(control,WORD,int((lx+dx)//150),
                int((ly+dy)//150))[3]>5 for dx,dy in ((0,0),(-60,0),(60,0),(0,-60),(0,60))): continue
        block=source.blocks[WORD]
        if block.raw_water_mask & (1<<(int(ly//2400)*8+int(lx//2400))): continue
        z,n=terrain_sample(source.blocks,x,y)
        if n<.94: continue
        if any(math.hypot(x-r['position'][0],y-r['position'][1])<radius+r['radius']+8 for r in rows): continue
        kind='weed' if rng.random()<.8 else 'dry'
        rows.append(dict(position=(x,y,z-.5),yaw=rng.uniform(-180,180),
                         radius=radius,height=rng.uniform(10,20),kind=kind,group=group))
    return rows
