"""Fit the shared hive anatomy along routes discovered on actual chamber surfaces."""
import math
from collections import defaultdict
from itertools import product

from tools.world_art import olthoi_entrance_fit as entrance, olthoi_patch_fit as fit
from tools.world_art import olthoi_ramp_spine_fit as ramp, olthoi_spine_fit as spine
from tools.world_art.olthoi_gallery_routes import GroundPlan, interpolate
from tools.world_art.olthoi_wall_spine_fit import WallField
from ue.Tools import dungeon_lod_budget as budget


def emit(owners, frame, hits, name, radius, seed, section, taper=False, bury_start=False):
    if len(hits) < 2:
        return
    samples = [dict(p=p,n=n,cell=c,radius=radius,field=None,fade=1.) for p,n,c in hits]
    distances = ramp.arc_distances(samples)
    if taper or bury_start:
        for item, distance in zip(samples, distances):
            item["fade"] = min(1., (distances[-1]-distance)/95. if taper else 1.,
                               distance/95. if bury_start else 1.)
    ramp.append_tube(owners, frame, samples, name, seed, section)
    # At every reduction the centreline error is bounded by the fine stations'
    # distance to the corresponding coarse chord, plus both section radii.
    for cell in sorted({c for _,_,c in hits}):
        start = 0
        moves = [0.,0.,0.]
        for i in range(1,len(hits)):
            if i != len(hits)-1 and hits[i][2] == hits[start][2]:
                continue
            if hits[start][2] == cell:
                for level,step in enumerate((2,4,8)):
                    for a in range(start,i,step):
                        b = min(i,a+step)
                        error = max(math.dist(hits[k][0],interpolate(hits[a][0],hits[b][0],(k-a)/(b-a)))
                                    for k in range(a,b+1))
                        moves[level] = max(moves[level], error+2*(radius*1.1+12.))
            start = i
        lods = owners[cell].setdefault("spine_lods",{}).setdefault(name,dict(swaps_cm=[0.]*3))
        lods["swaps_cm"] = list(map(max,lods["swaps_cm"],budget.swap_distances(moves)))


def supported_climb(mount, crown, tangent, walls, surfaces):
    base, inward, wall_cell = mount
    end = crown[0]
    outward = tuple(-v for v in inward)
    field = WallField(outward, fit.dot(base,outward)-80.)
    for role,mesh,cell in walls:
        if cell == wall_cell and role == "wall":
            field.add(cell,mesh,lambda p:p)
    height = end[2]-base[2]
    if height < 45.:
        return []
    hits = [(base,inward,wall_cell)]
    side = (-inward[1],inward[0],0.)
    for i in range(1,max(4,math.ceil(height/14.))):
        t = i/max(4,math.ceil(height/14.))
        probe = spine.add(interpolate(base,end,t),tuple(v*24.*math.sin(t*math.pi) for v in side))
        if end[2]-probe[2]<75.:
            break
        try:
            hit = field.seat(probe)
        except ValueError:
            continue
        if math.dist(hit[0],hits[-1][0]) > 65.:
            return []
        if math.dist(hit[0],hits[-1][0]) > 3.:
            hits.append(hit)
    if len(hits)<3 or math.dist(hits[-1][0],end)>150.:
        return []
    # Round the roll under the vault, including the change of surface normal.
    p,n,c = hits[-1]
    reach=min(66.,math.dist(p,end)*.53)
    rising=spine.unit(spine.subtract(p,hits[-2][0]))
    a=spine.add(p,tuple(v*reach for v in rising))
    b=spine.subtract(end,tuple(v*reach for v in tangent))
    for i in range(1,10):
        t=i/9.
        point=tuple((1-t)**3*x+3*(1-t)**2*t*y+3*(1-t)*t*t*z+t**3*w for x,y,z,w in zip(p,a,b,end))
        support=[]
        if roof:=surfaces.sample("crown",*point[:2]):
            support.append(roof[0])
        try:
            support.append(field.seat(point)[0])
        except ValueError:
            pass
        if not support:
            return []
        seat=min(support,key=lambda q:math.dist(point,q))
        gap=math.dist(point,seat)
        if gap>20.:
            point=interpolate(seat,point,20./gap)
        hits.append((point,spine.unit(interpolate(n,crown[1],t)),c if t<.5 else crown[2]))
    return hits


def attachments(rows, matches, fields):
    anchors = {"floor":[], "crown":[]}
    climbs = {}
    matched = {r["cell"] for r,_,_ in matches}
    for row,tunnel,yaw in matches:
        def place(point):
            return spine.world_point(row,entrance.yaw_point(point,yaw))
        # The original jamb rises from the bank to the canopy at local -495.
        # Use its shoulder rather than sending a vertical tube through the opening.
        base = place((-495.,85.,383.))
        inside = spine.unit(spine.subtract(place((0.,0.,0.)),place((-100.,0.,0.))))
        for kind,candidates in (("floor",[(-343.,201.),(-140.,285.),(0.,260.)]),
                                ("crown",[(-424.,242.),(-445.,195.)])):
            for x,y in candidates:
                xy=place((x,y,0.))[:2]
                if fields.sample(kind,*xy):
                    anchors[kind].append(xy)
                    if kind=="crown":
                        climbs[xy]=(base,inside,row["cell"])
                    break
    neighbors = {row["cell"]:row for row in rows}
    for row in rows:
        if not row["room"] or row["cell"] in matched:
            continue
        for portal in row["portals"]:
            other = neighbors.get(portal["other"])
            if not other or other["room"] or not portal["bounds"]:
                continue
            if not any(p["other"]==row["cell"] for p in other["portals"]):
                continue
            if not any(f[0] in (0x08000110,0x08000111,0x08000112,0x08000113) for f in other["faces"]):
                continue
            centre = interpolate(*portal["bounds"],.5)
            world = spine.world_point(row,(centre[0]*100,-centre[1]*100,centre[2]*100))
            origin = spine.world_point(row,(0.,0.,0.))
            for kind in anchors:
                xy = interpolate(world[:2],origin[:2],.35)
                if fields.sample(kind,*xy) and all(math.dist(xy,p)>290. for p in anchors[kind]):
                    anchors[kind].append(xy)
    return anchors,climbs


def wall_return(rows, fields, anchors):
    """Find a continuous upright plate between a visible bank and the vault."""
    candidates=[]
    for row in rows:
        if not row["room"]:
            continue
        for p in fit.describe([row]):
            if p["role"]!="wall" or abs(p["world_normal"][2])>.05:
                continue
            points=[(x,-y,z) for x,y,z in p["world_outline"]]
            nx,ny,nz=p["world_normal"]
            normal=(nx,-ny,nz)
            xy=tuple(sum(v[i] for v in points)/len(points)+normal[i]*32. for i in range(2))
            floor,crown=(fields.sample(role,*xy) for role in ("floor","crown"))
            if not floor or not crown:
                continue
            low,high=min(v[2] for v in points),max(v[2] for v in points)
            if abs(floor[0][2]-low)>65. or abs(crown[0][2]-high)>80. or high-low<130.:
                continue
            distance=min((math.dist(xy,q) for q in anchors["crown"]),default=1300.)
            if distance>400.:
                candidates.append((min(1600.,distance)*min(fit.area(p["outline"]),200000.),xy,floor,normal,row["cell"]))
    if candidates:
        _,xy,floor,normal,cell=max(candidates,key=lambda c:c[0])
        return xy,(floor[0],normal,cell)
    return None


def dress(rows, meshes, matches, form, network):
    owners={r["cell"]:dict(r,groups={}) for r in rows if r["room"]}
    frame=spine.Frame((0.,0.,0.),(1.,0.),(1.,1.))
    surfaces=spine.Surfaces(minimum_z={})
    world_meshes=[]
    for kind,mesh,cell in meshes:
        row=owners[cell]
        # A flat native lid is bound by material only, so its visible surface
        # is the measured plane, even when the cache also contains a relief skin.
        if kind=="crown" and len(row["portals"])==1 and all(
                p[1][2]<-.99999 and abs(p[2])<.001 for p in row["patches"]):
            mesh=dict(mesh,vertices=[(x,y,0.) for x,y,_ in mesh["vertices"]])
        vertices=[spine.world_point(owners[cell],p) for p in mesh["vertices"]]
        world=dict(vertices=vertices,triangles=mesh["triangles"])
        if kind in ("floor","crown"):
            surfaces.append(cell,kind,world)
        elif kind=="wall":
            world_meshes.append((kind,world,cell))
    # At a mouth the walkable throat has its own shell in the bank's bay.
    # Fit its short continuation to that floor and give it to that streaming cell.
    for row in rows:
        if row["room"] or not any(math.dist(row["position"],bank["position"])<.02 for bank,_,_ in matches):
            continue
        floors=[p for p in row["patches"] if int(row["surfaces"][p[0]],0)==0x08000112 and p[1][2]>.95]
        if floors:
            owners[row["cell"]]=dict(row,groups={})
            for patch in fit.describe([dict(row,patches=floors)],(row["cell"],)):
                mesh=fit.build(patch,125.,lambda *_:0.,[True]*len(patch["outline"]))
                surfaces.append(row["cell"],"floor",mesh,lambda p:spine.world_point(row,p))
    anchors,climbs=attachments(rows,matches,surfaces)
    if not matches and (mount:=wall_return(rows,surfaces,anchors)):
        xy,seat=mount
        anchors["floor"].append(xy)
        anchors["crown"].append(xy)
        climbs[xy]=seat
    direct={r["cell"]:{p["other"] for p in r["portals"]} for r in rows}
    links={c:neighbors.copy() for c,neighbors in direct.items()}
    # Adjoining vaults may connect solely through the floor bays below them.
    # The projected seam still has to pass the ribbon's width and height checks.
    by_cell={r["cell"]:r for r in rows}
    peers={cell:{cell}|{n for n in direct[cell] if n in by_cell and cell in direct[n] and
                        math.dist(row["position"][:2],by_cell[n]["position"][:2])<.02}
           for cell,row in by_cell.items()}
    openings=defaultdict(list)
    for row in rows:
        for portal in row["portals"]:
            other=portal["other"]
            if other not in peers or not portal["bounds"] or row["cell"] not in direct[other]:
                continue
            corners=[spine.world_point(row,(100*x,-100*y,100*z)) for x,y,z in product(*zip(*portal["bounds"]))]
            box=tuple(tuple(fn(p[i] for p in corners) for i in (0,1)) for fn in (min,max))
            for cell in peers[row["cell"]]:
                for neighbor in peers[other]:
                    links[cell].add(neighbor)
                    openings[cell,neighbor].append(box)
    stats={}
    lit, gills = [],[]
    for kind,radius in (("crown",22.),("floor",14.)):
        plan=GroundPlan(surfaces,kind,links,openings)
        routes,joined=plan.routes(anchors[kind],radius)
        stats[kind]=len(routes)
        stats[kind+"_unjoined"]=sum(p not in joined for p in anchors[kind])
        for number,hits in enumerate(routes):
            ends=set(anchors[kind])
            for other in routes:
                if other is not hits:
                    ends.update(p[:2] for p,_,_ in other)
            emit(owners,frame,hits,kind,radius,number+1.3,form["section"],
                 taper=hits[-1][0][:2] not in ends,bury_start=hits[0][0][:2] not in ends)
            distances=ramp.arc_distances([dict(p=p) for p,_,_ in hits])
            for i in range(1,len(hits)-1):
                p,n,cell=hits[i]
                if min(distances[i],distances[-1]-distances[i])<165.:
                    continue
                if kind=="crown" and distances[i]>=440. and n[2]<-.75 and cell in owners and "gill_mount" not in owners[cell] and all(math.dist(p,q)>1600 for q in gills):
                    spec=dict(radius=radius,seed=number+1.3,gill=dict(at=distances[i]/distances[-1],scale=.75))
                    spine.seat_gill(owners,frame,spec,hits,distances,form["section"])
                    gills.append(p)
                elif kind=="crown" and all(math.dist(p,q)>950 for q in lit+gills):
                    _,crest,_=form["section"](radius,distances[i],0.,number+1.3)
                    preset=network["light_preset"]
                    owners[cell].setdefault("spine_lights",[]).append(dict(
                        point=frame.owner_point(owners[cell],spine.add(p,tuple(v*(crest+1.) for v in n))),
                        normal=frame.owner_normal(owners[cell],n),colour=preset["colour"],scale=.62,
                        power=preset["power"]*.65,reach=preset["crown_reach"]*.78,falloff=preset["falloff"]))
                    lit.append(p)
            if kind=="floor":
                for fraction,sign in ((.36,1),(.72,-1)):
                    i=min(range(len(hits)),key=lambda j:abs(distances[j]-fraction*distances[-1]))
                    a=hits[i][0][:2]
                    b=hits[min(i+2,len(hits)-1)][0][:2]
                    length=math.dist(a,b)
                    if distances[-1]<650 or length<1:
                        continue
                    dx,dy=(b[0]-a[0])/length,(b[1]-a[1])/length
                    def tip(u,v):
                        return (a[0]+dx*u-dy*v*sign,a[1]+dy*u+dx*v*sign)
                    thin=plan.smooth([a,tip(70,8),tip(135,65),tip(195,155),tip(280,180)],5.)
                    if thin:
                        emit(owners,frame,thin,"tendrils",5.5,number+fraction,form["section"],taper=True)
        if kind=="crown":
            stats["climbs"]=0
            departures={}
            for route in routes:
                for run in (route,route[::-1]):
                    p=run[0][0]
                    lead=next((hit[0] for hit in run if math.dist(p,hit[0])>=45.),run[-1][0])
                    departures[p[:2]]=spine.unit(spine.subtract(lead,p))
            for xy,mount in climbs.items():
                if xy in departures and (rise:=supported_climb(mount,surfaces.sample(kind,*xy),departures[xy],world_meshes,surfaces)):
                    emit(owners,frame,rise,"rise",17.,2.,form["section"])
                    stats["climbs"]+=1
    stats.update(gills=len(gills),lilacs=len(lit))
    return owners,stats
