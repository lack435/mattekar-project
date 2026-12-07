"""Build a seamless packed surface of overlapping, chipped volcanic glass flakes."""
import math
import numpy as np
from PIL import Image

def fragments():
    n=1024
    rng=np.random.default_rng(3428)
    def noise(cells):
        grid=rng.random((cells,cells))
        uv=np.arange(n)*cells/n
        base=uv.astype(int)
        frac=uv-base
        t=frac*frac*(3-2*frac)
        i=base[None,:]; j=base[:,None]
        a=grid[j,i]*(1-t)+grid[j,(i+1)%cells]*t
        b=grid[(j+1)%cells,i]*(1-t)+grid[(j+1)%cells,(i+1)%cells]*t
        return a*(1-t[:,None])+b*t[:,None]
    fine=noise(310)
    soil=noise(31)*.47+noise(97)*.32+fine*.21
    height=soil*2.1+fine*.62
    tint=.12+.27*soil
    rough=.74+.19*fine
    for count,low,high in ((7500,2.2,10),(2300,6,23),(350,16,48),(50,32,70)):
        for _ in range(count):
            x,y=rng.integers(0,n,size=2)
            size=math.exp(rng.uniform(math.log(low),math.log(high)))
            width=size*rng.uniform(.27,.84)
            angle=rng.uniform(-math.pi,math.pi)
            # Conchoidal splinters have an asymmetric heel and a scalpel-like thin end.
            radius=math.ceil(size*1.3)
            coords=np.arange(-radius,radius+1)
            dx,dy=np.meshgrid(coords,coords)
            xx=(dx*math.cos(angle)+dy*math.sin(angle))/size
            yy=(dy*math.cos(angle)-dx*math.sin(angle))/width
            sides=rng.integers(5,9)
            phi=(np.arange(sides)+rng.uniform(-.27,.27,sides))*2*math.pi/sides
            r=rng.uniform(.71,1.13,sides)
            poly=np.stack([np.cos(phi)*r,np.sin(phi)*r],axis=1)
            edge=np.full(xx.shape,3.0)
            for a,b in zip(poly,np.roll(poly,-1,axis=0)):
                ex,ey=b-a
                edge=np.minimum(edge,(ex*(yy-a[1])-ey*(xx-a[0]))/math.hypot(ex,ey))
            if not np.any(edge>0):
                continue
            ix=(x+coords)%n; iy=(y+coords)%n
            index=np.ix_(iy,ix)
            under=height[index]
            protrusion=width*rng.uniform(.26,.64)
            base=height[y,x]*rng.uniform(.48,.84)
            slant=.83+rng.uniform(-.49,.49)*xx+rng.uniform(-.31,.31)*yy
            shell=np.hypot((xx+rng.uniform(-.55,.55))*.63,yy+rng.uniform(-1.15,.28))
            rings=np.sin(shell*14.6+.7*np.sin(xx*5))
            pale=rng.uniform(.13,.78)**1.12
            fres=rng.uniform(.19,.75)
            crown=protrusion*(slant+.065*rings+.055*shell*shell)
            lip=np.minimum(1,np.maximum(0,edge*(4.2+rng.uniform(0,4))))
            z=base+lip*crown+(.16+.10*protrusion)*fine[index]
            keep=(edge>0)&(z>under)
            height[index]=np.where(keep,z,under)
            tint[index]=np.where(keep,pale*(.89+.13*rings+.19*fine[index])*(.84+.16*lip),tint[index])
            rough[index]=np.where(keep,np.clip(fres+.21*(1-lip)+.08*rings,0,1),rough[index])
    # The only baked darkening is local occlusion. Lighting direction comes from Unreal.
    occ=np.zeros_like(height)
    for scale in (2,6,15):
        for dx,dy in ((scale,0),(-scale,0),(0,scale),(0,-scale)):
            occ+=np.clip((np.roll(height,(dy,dx),axis=(0,1))-height)/scale,0,1)
    tint=np.clip(tint*(1-.67*occ/12),0,1)
    sx=(np.roll(height,1,axis=1)-np.roll(height,-1,axis=1))*.50
    sy=(np.roll(height,1,axis=0)-np.roll(height,-1,axis=0))*.50
    mag=np.sqrt(1+sx*sx+sy*sy)
    packed=np.stack([.5+.5*sx/mag,.5+.5*sy/mag,tint,rough],axis=-1)
    return Image.fromarray(np.rint(packed*255).astype(np.uint8))


def crest_flags(terrain_path, sites):
    from tools.map.p0_spike import TerrainWorld
    from tools.terrain_conformance.terrain_model import ac_split_dir

    world=TerrainWorld(terrain_path)
    step=world.cell_size
    boxes=[]
    for key in ("obsidian_rim","singularity_bore"):
        x,y,_=sites[key]["centre_m"]
        r=sites[key]["terrain_radii_m"][1]
        boxes.append((x-r,-y-r,x+r,-y+r))
    x0,y0=[math.floor(min(b[i] for b in boxes)/step)-2 for i in (0,1)]
    x1,y1=[math.ceil(max(b[i] for b in boxes)/step)+2 for i in (2,3)]
    heights={}
    for bx in range(x0//8,(x1//8)+1):
        for by in range(y0//8,(y1//8)+1):
            rec=world.record(bx*256+by)
            if rec is None:
                continue
            z=world.height_table[rec[0]]
            for vy in range(9):
                for vx in range(9):
                    heights[bx*8+vx,by*8+vy]=float(z[vy,vx])
    # Classify each shared edge by both adjoining faces. The steep face's
    # opposite vertex must lie below the edge, so valley bottoms stay clear.
    edges={}
    lips=set()
    for y in range(y0,y1):
        for x in range(x0,x1):
            a,b,c,d=(x,y),(x+1,y),(x,y+1),(x+1,y+1)
            if any(k not in heights for k in (a,b,c,d)):
                continue
            tris=((a,b,c),(b,d,c)) if ac_split_dir(x//8,y//8,x%8,y%8) else ((a,b,d),(c,a,d))
            for tri in tris:
                p,q,r=tri
                dx=q[0]-p[0]; dy=q[1]-p[1]; ex=r[0]-p[0]; ey=r[1]-p[1]
                h=heights[q]-heights[p]; k=heights[r]-heights[p]
                up=step/math.sqrt(step*step+(dy*k-ey*h)**2+(ex*h-dx*k)**2)
                for i in range(3):
                    p,q,r=tri[i],tri[(i+1)%3],tri[(i+2)%3]
                    edge=tuple(sorted((p,q)))
                    sx,sy=q[0]-p[0],q[1]-p[1]
                    t=((r[0]-p[0])*sx+(r[1]-p[1])*sy)/(sx*sx+sy*sy)
                    drop=heights[p]+t*(heights[q]-heights[p])-heights[r]
                    kind=1 if up>.88 else (-1 if up<.70 and drop>step*.55 else 0)
                    if kind and edges.get(edge)==-kind:
                        lips.add(edge)
                    edges[edge]=kind
    tips={p for edge in lips for p in edge}
    atlas=Image.new("RGB",(x1-x0,y1-y0))
    pixels=atlas.load()
    for y in range(y0,y1):
        for x in range(x0,x1):
            a,b,c,d=(x,y),(x+1,y),(x,y+1),(x+1,y+1)
            spans=((a,c),(b,d),(a,b),(c,d),(a,d),(c,b))
            flags=sum(1<<i for i,pair in enumerate(spans) if tuple(sorted(pair)) in lips)
            ends=sum(1<<i for i,p in enumerate((a,b,c,d)) if p in tips)
            pixels[x-x0,y-y0]=(flags,ends,0)
    if not lips:
        raise ValueError("No convex ledges found inside the trial sites")
    if (x0, y0) != (264, 336) or step != 24:
        raise ValueError("Crest field does not match the terrain shader coordinates")
    return atlas


def packed_surface(terrain_path, sites):
    atlas = fragments().copy()
    flags = crest_flags(terrain_path, sites)
    if flags.size != (158, 204) or atlas.width < flags.width * 3 or atlas.height < flags.height:
        raise ValueError("The crest field and flake atlas do not match the shader layout")
    pixels = atlas.load()
    for y in range(flags.height):
        for x in range(flags.width):
            edges, faces, _ = flags.getpixel((x, y))
            if edges > 63 or faces > 63:
                raise ValueError("Crest flags exceed the two six-bit masks")
            encoded = edges | (faces << 6)
            for texel in range(3):
                at = (3 * x + texel, y)
                pixels[at] = tuple((channel & 254) | ((encoded >> (4 * texel + k)) & 1)
                                   for k, channel in enumerate(pixels[at]))
    return atlas
