"""Fit an original ledge lip and underside feed to a scoped hive ramp.

Native envelopes supply the local fitting frame only. The authored controls and
section are public original source; derived meshes remain install-local.
"""
import bisect
import json
import math
import runpy
from pathlib import Path

from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spine

TUNNEL = Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel"
ENTRY_LENGTH = 20.


def context(rows):
    by_cell = {r["cell"]:r for r in rows}
    found = []
    for ramp in rows:
        if ramp["room"] or not any(f[0]==0x08000112 and .7<f[1][2]<.95 for f in ramp["faces"]):
            continue
        adjacent = [by_cell[p["other"]] for p in ramp["portals"] if p["other"] in by_cell]
        if not any(any(f[0]==fit.GROUND and f[1][2]>.999 for f in r["faces"]) for r in adjacent):
            continue
        outlets = [r for r in adjacent if any(f[0]==0x08000112 and f[1][2]>.999 for f in r["faces"])
                   and any(f[0]==0x08000113 and f[1][2]<-.999 for f in r["faces"])
                   and r["position"][2]<ramp["position"][2]-3.]
        caps = [r for r in adjacent if r["faces"] and all(f[0]==0x08000113 and f[1][2]<-.5 for f in r["faces"])]
        if len(outlets)==1 and len(caps)==1:
            outlet,cap = outlets[0],caps[0]
            if all(any(p["other"]==ramp["cell"] for p in r["portals"]) for r in (outlet,cap)):
                found.append((ramp,cap,outlet))
    if len(found)>1:
        raise ValueError("Scope one ramp-to-tunnel connection for audition")
    return found[0] if found else None


def record(row):
    return dict(shape=row["shape"],position=row["position"],rotation=row["rotation"],bounds=row["bounds"],
                groups={},reuse_group=None,central_roof=False)


def patch_points(row, patch, frame):
    _slot,n,d,outline = patch
    from tools.world_art.envcell_profile import along
    u = along(n)
    v = fit.cross(n,u)
    points = [tuple(100*(n[i]*d+u[i]*a+v[i]*b) for i in range(3)) for a,b in outline]
    return [frame.local(spine.world_point(row,(p[0],-p[1],p[2]))) for p in points]


def ledge(ramp, outlet, frame):
    direction = spine.subtract(frame.local(spine.world_point(outlet,(0,0,0))),frame.local(spine.world_point(ramp,(0,0,0))))
    direction = spine.unit((direction[0],direction[1],0.))
    side = (-direction[1],direction[0],0.)
    edges = []
    for patch in ramp["patches"]:
        if int(ramp["surfaces"][patch[0]],0)!=0x08000113 or patch[1][2]>-.5:
            continue
        points = patch_points(ramp,patch,frame)
        edge = [p for p in points if abs(p[2])<.2]
        if len(edge)==2:
            edges.append(edge)
    vertices = {tuple(round(c,3) for c in p) for edge in edges for p in edge}
    if len(edges)!=2 or len(vertices)!=3:
        raise ValueError("Expected the two rear ledge edges of the scoped ramp")
    tip = max(vertices,key=lambda p:fit.dot(p,direction))
    ends = sorted((p for p in vertices if p!=tip),key=lambda p:fit.dot(p,side),reverse=True)
    return ends[0],tip,ends[1],direction


def tail_end(ramp, start, tip, frame):
    """Continue the left lip through its shallower roof panel to the ramp mouth."""
    candidates = []
    for patch in ramp["patches"]:
        if int(ramp["surfaces"][patch[0]],0)!=0x08000113:
            continue
        edge = [p for p in patch_points(ramp,patch,frame) if abs(p[2])<.2]
        if len(edge)==2 and min(math.dist(p,start) for p in edge)<.2 and all(math.dist(p,tip)>.2 for p in edge):
            candidates.extend(p for p in edge if math.dist(p,start)>.2)
    unique = {tuple(round(v,3) for v in p) for p in candidates}
    if len(unique)!=1:
        raise ValueError("Expected one continuation of the left ramp lip")
    return next(iter(unique))


class Field:
    def __init__(self, underside=False):
        self.underside = underside
        self.surfaces = spine.Surfaces()

    def chart(self, p):
        return (p[0],-p[1],-p[2]) if self.underside else tuple(p)

    def add(self, cell, mesh, transform):
        vertices = [self.chart(transform(p)) for p in mesh["vertices"]]
        triangles = []
        for offset in range(0,len(mesh["triangles"]),3):
            indices = mesh["triangles"][offset:offset+3]
            a,b,c = (vertices[i] for i in indices)
            normal = fit.cross(spine.subtract(c,a),spine.subtract(b,a))
            if normal[2]>.1*math.sqrt(fit.dot(normal,normal)):
                triangles.extend(indices)
        self.surfaces.append(cell,"underside" if self.underside else "floor",dict(vertices=vertices,triangles=triangles))

    def sample(self, x, y):
        hit = self.surfaces.sample("underside" if self.underside else "floor",x,-y if self.underside else y)
        if not hit:
            raise ValueError(f"Ramp feed leaves its {'ceiling' if self.underside else 'floor'} support at {x:.1f}, {y:.1f}")
        p,n,cell = hit
        return self.chart(p),self.chart(n),cell


def original_tunnel(outlet, fraction):
    def matches(expected):
        return all(abs(a-b)<.002 for actual,wanted in zip(outlet["bounds"],expected) for a,b in zip(actual,wanted))
    repeated_panel = matches(((-2.6667,-5.,0.),(2.6667,5.,3.75)))
    if matches(((-5.,-2.6667,0.),(-3.0199,2.6667,3.75))):
        arm = "arm_x"
        aim = (-500.+198.*fraction,0.,360.)
    elif matches(((-2.6667,3.0199,0.),(2.6667,5.,3.75))):
        # The ramp meets the single Y panel at its +500 cm end.
        arm = "arm_y"
        aim = (0.,500.-198.*fraction,360.)
    elif repeated_panel:
        # The long straight repeats five 200 cm panels. Seat the descent on
        # the first panel in the same local frame as the runtime tunnel kit.
        arm = "arm_y"
        aim = (0.,-500.+200.*fraction,360.)
    else:
        raise ValueError("Ramp audition needs the matching straight outlet donor")
    result = []
    for finish in ("bed","veins"):
        mesh = json.loads((TUNNEL/"Meshes"/f"{arm}_{finish}.json").read_text(encoding="ascii"))["levels"][0]
        if repeated_panel:
            mesh["vertices"] = [(x,-500.+(y-302.)*200./198.,z) for x,y,z in mesh["vertices"]]
        t = mesh["triangles"]
        mesh["triangles"] = [v for i in range(0,len(t),3) for v in (t[i],t[i+2],t[i+1])]
        result.append(mesh)
    veins = result[-1]
    ridge = (p for p,c in zip(veins["vertices"],veins["colors"]) if c[0]>.9 and p[2]>330.)
    return result,min(ridge,key=lambda p:math.dist(p,aim))


def contact(field, point, radius, mode="seat", fade=1.):
    p,n,cell = field.sample(point[0],point[1])
    return dict(p=p,n=n,cell=cell,radius=radius,field=field if mode=="seat" else None,fade=fade)


def curve_path(controls, field, radius, curve, free_end=False):
    length = sum(math.dist(a,b) for a,b in zip(controls,controls[1:]))
    count = max(8,math.ceil(length/8.))
    result = []
    for i in range(count+1):
        t = i/count
        point = curve(controls,t)
        r = radius[0]*(1-t)+radius[1]*t
        result.append(contact(field,point,r,"free" if free_end and length*(1-t)<90. else "seat"))
        result[-1]["n"] = (0.,0.,1.)
    return result


def rim_path(a, tip, b, floor, radius):
    incoming = spine.unit(spine.subtract(tip,a))
    outgoing = spine.unit(spine.subtract(b,tip))
    first = (-incoming[1],incoming[0],0.)
    last = (-outgoing[1],outgoing[0],0.)
    offset = radius*3.
    angle = math.atan2(first[1],first[0])
    turn = (math.atan2(last[1],last[0])-angle+math.pi)%math.tau-math.pi
    controls = []
    count = max(2,math.ceil(math.dist(a,tip)/8.))
    def reach(t):
        return radius*.65+(offset-radius*.65)*t*t*(3.-2.*t)+radius*.4*math.sin(math.pi*t)**2*math.sin(t*6.+.4)
    controls.extend(spine.add(tuple(x+(y-x)*i/count for x,y in zip(a,tip)),tuple(v*reach(i/count) for v in first)) for i in range(count))
    count = max(12,math.ceil(abs(turn)*offset/4.))
    controls.extend(spine.add(tip,(offset*math.cos(angle+turn*i/count),offset*math.sin(angle+turn*i/count),0.)) for i in range(count+1))
    count = max(2,math.ceil(math.dist(tip,b)/8.))
    controls.extend(spine.add(tuple(x+(y-x)*i/count for x,y in zip(tip,b)),tuple(v*reach(1.-i/count) for v in last)) for i in range(1,count+1))
    result = [contact(floor,p,radius,"free") for p in controls]
    for item in result:
        item["n"] = (0.,0.,1.)
    distances = arc_distances(result)
    for item,distance in zip(result,distances):
        item["fade"] = min(1.,(distances[-1]-distance)/75.)
    return result


def extend_tail(path, start, end, floor, radius):
    """Keep the saddle body, then round the seam and follow the remaining lip."""
    distances = arc_distances(path)
    body_length = distances[-1]
    incoming = spine.unit((*spine.subtract(path[-1]["p"],path[-2]["p"])[:2],0.))
    outgoing = spine.unit(spine.subtract(end,start))
    first,last = (-incoming[1],incoming[0],0.),(-outgoing[1],outgoing[0],0.)
    turn_radius = radius*2.5
    result = []
    for item,distance in zip(path,distances):
        t = max(0.,min(1.,1.-(body_length-distance)/150.))
        t = t*t*(3.-2.*t)
        point = spine.add(item["p"],tuple(v*(turn_radius-radius*.65)*t for v in first))
        result.append(contact(floor,point,radius,"free"))
    angle = math.atan2(first[1],first[0])
    turn = (math.atan2(last[1],last[0])-angle+math.pi)%math.tau-math.pi
    count = max(8,math.ceil(abs(turn)*turn_radius/5.))
    for i in range(1,count+1):
        theta = angle+turn*i/count
        point = spine.add(start,(turn_radius*math.cos(theta),turn_radius*math.sin(theta),0.))
        result.append(contact(floor,point,radius,"free"))
    endpoint = spine.add(end,tuple(v*35. for v in outgoing))
    count = max(12,math.ceil(math.dist(start,endpoint)/8.))
    for i in range(1,count+1):
        t = i/count
        offset = turn_radius+(14.-turn_radius)*t*t*(3.-2.*t)
        offset += 5.*math.sin(math.pi*t)**2*math.sin(t*5.+.8)
        point = spine.add(tuple(a+(b-a)*t for a,b in zip(start,endpoint)),tuple(v*offset for v in last))
        result.append(contact(floor,point,radius,"free"))
    return result,body_length


def append_saddle(owners, frame, path, edges, floor, width, builder, forward, body_length, tail_start, entry=None, name="ramp_saddle"):
    """Fit an original perforated strip to the scoped ledge's outer frame."""
    cells = {item["cell"] for item in path}
    if len(cells)!=1:
        raise ValueError("Scope one ledge owner for the saddle audition")
    cell = next(iter(cells))
    distances = arc_distances(path)
    support_height = max(item["p"][2] for item in path)+3.
    tangents = [spine.unit((*spine.subtract(path[min(i+1,len(path)-1)]["p"],path[max(i-1,0)]["p"])[:2],0.)) for i in range(len(path))]
    def distance_at(u):
        t = max(0.,min(1.,(u-tail_start)/(1.-tail_start)))
        return u*body_length+(distances[-1]-body_length)*t*t*(3.-2.*t)
    def place(point, upper, bounds):
        u,v,z = point
        distance = distance_at(u)
        index = max(0,min(len(path)-2,bisect.bisect_right(distances,distance)-1))
        blend = (distance-distances[index])/(distances[index+1]-distances[index])
        p = tuple(a+(b-a)*blend for a,b in zip(path[index]["p"],path[index+1]["p"]))
        tangent = spine.unit(tuple(a+(b-a)*blend for a,b in zip(tangents[index],tangents[index+1])))
        side = (-tangent[1],tangent[0],0.)
        closest = []
        for a,b in zip(edges,edges[1:]):
            delta = spine.subtract(b,a)
            t = max(0.,min(1.,fit.dot(spine.subtract(p,a),delta)/fit.dot(delta,delta)))
            q = spine.add(a,tuple(x*t for x in delta))
            closest.append(q)
        edge = min(closest,key=lambda q:math.dist(q,p))
        offset = fit.dot(spine.subtract(p,edge),side)
        hang = max(0.,min(1.,1.+fit.dot(spine.subtract(edge,edges[1]),forward)/180.))
        hang = hang*hang*(3.-2.*hang)
        spread = max(0.,min(1.,v/.8))
        spread = spread*spread*(3.-2.*spread)
        edge_v = v*(1.-hang*(1.-.2/.34)) if v<0. else v
        across = edge_v*(.5+.5*(hang+(1.-hang)*spread))+.15*(1.-hang)
        curl = max(0.,min(1.,-v/.2))
        across -= .12*(1.-hang)*curl*curl*(3.-2.*curl)
        bend = max(0.,1.-math.dist(edge,edges[1])/150.)
        bend = bend*bend*(3.-2.*bend)
        p = spine.add(p,tuple(-x*50.*bend for x in forward))
        q = spine.add(p,tuple(x*(across*width-min(offset,48.)) for x in side))
        if v<0. and hang<1.:
            # Seat the draped back lip beside the cut instead of narrowing the ramp.
            distance = fit.dot(spine.subtract(q,edge),side)
            seated = -1.+4.*math.log1p(math.exp(min(80.,(distance+1.)/4.)))
            edge_weight = max(0.,min(1.,-v/.08))
            edge_weight = edge_weight*edge_weight*(3.-2.*edge_weight)
            q = spine.add(q,tuple(x*(seated-distance)*(1.-hang)*edge_weight for x in side))
        try:
            surface,_,_ = floor.sample(*q[:2])
            follow = max(0.,min(1.,(v-.6)/.5))
            q = (q[0],q[1],support_height*(1.-follow)+surface[2]*follow)
        except ValueError:
            if v>.15:
                raise
            q = (q[0],q[1],support_height)
        q = (q[0],q[1],q[2]+z)
        if entry and u<.075:
            fraction = (v-bounds[0])/(bounds[1]-bounds[0])
            angle = math.asin(max(-.98,min(.98,2.*fraction-1.)))
            angle = angle if upper else math.pi-angle
            advance = ENTRY_LENGTH*(1.-u/.075)
            across,outward,_ = entry["section"](entry["radius"],entry["distance"]+distance+advance,angle,entry["seed"])
            target = spine.add(p,tuple(x*across+y*advance for x,y in zip(side,tangent)))
            target = (target[0],target[1],p[2]+outward)
            blend = u/.075
            weight = 1.-blend*blend*(3.-2.*blend)
            q = tuple(a+(b-a)*weight for a,b in zip(q,target))
        return frame.owner_point(owners[cell],q)
    levels = []
    for level in range(4):
        mesh = builder(level)
        original = mesh["vertices"]
        bounds = {}
        for u,v,_ in original:
            lo,hi = bounds.get(u,(v,v))
            bounds[u] = min(lo,v),max(hi,v)
        mesh["vertices"] = [place(p,i<len(original)//2,bounds[p[0]]) for i,p in enumerate(original)]
        phase = entry["distance"] if entry else 0.
        mapped = []
        for (u,v,_),uv in zip(original,mesh["uvs"]):
            across = uv[1]
            advance = 0.
            if entry and u<.075:
                advance = ENTRY_LENGTH*(1.-u/.075)
                fraction = (v-bounds[u][0])/(bounds[u][1]-bounds[u][0])
                target = .5+.48*max(-.98,min(.98,2.*fraction-1.))
                blend = u/.075
                weight = 1.-blend*blend*(3.-2.*blend)
                across += (target-across)*weight
            mapped.append(((phase+distance_at(u)+advance)/24.,across))
        mesh["uvs"] = mapped
        levels.append(mesh)
    owners[cell].setdefault("spines",{})[name] = levels


def join_entry(record, builder):
    """Replace the two internal caps with a closed loft in their shared owner."""
    for level,sides in enumerate((18,14,10,8)):
        approach = record["spines"]["ramp_approach"][level]
        saddle = record["spines"]["ramp_saddle"][level]
        original = builder(level)["vertices"]
        front = {i for i,p in enumerate(original) if p[0]==0.}
        lo,hi = min(original[i][1] for i in front),max(original[i][1] for i in front)
        phases = []
        for index in front:
            fraction = (original[index][1]-lo)/(hi-lo)
            angle = math.asin(max(-.98,min(.98,2.*fraction-1.)))
            if index>=len(original)//2:
                angle = math.pi-angle
            phase = angle%math.tau
            phases.append((0. if min(phase,math.tau-phase)<1e-8 else phase,index))
        phases.sort()
        # Tube rings precede the start and end cap centres.
        offset = len(approach["vertices"])-1
        first = list(range(len(approach["vertices"])-sides-2,len(approach["vertices"])-2))
        phase = round(saddle["uvs"][phases[0][1]][0]-approach["uvs"][first[0]][0]-ENTRY_LENGTH/24.)
        merged = spine.empty()
        for key in ("vertices","uvs","colors"):
            merged[key] = approach[key][:-1]+saddle[key]
        merged["uvs"][offset:] = [(u-phase,v) for u,v in saddle["uvs"]]
        triangles = approach["triangles"]
        merged["triangles"] = [v for i in range(0,len(triangles),3)
                               if offset not in triangles[i:i+3] for v in triangles[i:i+3]]
        triangles = saddle["triangles"]
        merged["triangles"] += [v+offset for i in range(0,len(triangles),3)
                                if not all(v in front for v in triangles[i:i+3]) for v in triangles[i:i+3]]
        second = [index+offset for _,index in phases]
        a,b = 0,0
        # The two boundary rings have unequal counts; advance in angular order.
        while a<sides or b<len(second):
            next_a = (a+1)*math.tau/sides if a<sides else math.inf
            next_b = (phases[(b+1)%len(second)][0]+(math.tau if b+1>=len(second) else 0.)) if b<len(second) else math.inf
            if next_a<=next_b:
                merged["triangles"].extend((first[a%sides],first[(a+1)%sides],second[b%len(second)]))
                a += 1
            else:
                merged["triangles"].extend((first[a%sides],second[(b+1)%len(second)],second[b%len(second)]))
                b += 1
        record["spines"]["ramp_saddle"][level] = merged
    del record["spines"]["ramp_approach"]


def apply_lod_policy(owners):
    from ue.Tools import dungeon_lod_budget as budget
    for record in owners.values():
        record.pop("spine_lods",None)
        for name,levels in record.get("spines",{}).items():
            if not name.startswith("ramp_"):
                continue
            surfaces = [[tuple(tuple(mesh["vertices"][j]) for j in mesh["triangles"][i:i+3])
                         for i in range(0,len(mesh["triangles"]),3)] for mesh in levels]
            moves = [budget.surface_move(a,b) for a,b in zip(surfaces,surfaces[1:])]
            record.setdefault("spine_lods",{})[name] = dict(moves_cm=moves,swaps_cm=budget.swap_distances(moves))
    return owners


def arc_distances(samples):
    distances = [0.]
    for a,b in zip(samples,samples[1:]):
        distances.append(distances[-1]+math.dist(a["p"],b["p"]))
    return distances


def descent_path(tip, forward, cap, roof, floor, target, spec):
    radius = spec["roll_radius"]
    start_xy = spine.add(tip,tuple(v*radius for v in forward))
    first = floor.sample(*start_xy[:2])[0]
    last = roof.sample(*start_xy[:2])[0]
    controls = [first,spine.add(first,tuple(-v*radius*1.5 for v in forward)),spine.add(last,tuple(-v*radius*1.5 for v in forward)),last]
    result = []
    for i in range(33):
        t = i/32
        p = tuple((1-t)**3*a+3*(1-t)**2*t*b+3*(1-t)*t*t*c+t**3*d for a,b,c,d in zip(*controls))
        normal = spine.unit(spine.add(tuple(-v*math.sin(math.pi*t) for v in forward),(0,0,math.cos(math.pi*t))))
        result.append(dict(p=p,n=normal,cell=cap["cell"],radius=spec["radii"][1]*(1-t)+spec["radii"][2]*t,field=None,fade=1.))
    length = math.dist(last,target)
    count = max(12,math.ceil(length/8.))
    side = (-forward[1],forward[0],0.)
    from tools.world_art.olthoi_wall_spine_fit import guide_offset
    for i in range(1,count+1):
        t = i/count
        shift = guide_offset(spec["roof_guide"],t)*145.
        p = spine.add(tuple(a+(b-a)*t for a,b in zip(last,target)),tuple(v*shift for v in side))
        fade = min(1.,length*(1-t)/65.)
        result.append(contact(roof,p,spec["radii"][2],fade=fade))
    return result


def append_tube(owners, frame, samples, name, seed, section):
    distances = arc_distances(samples)
    chunks = []
    start = 0
    for i in range(1,len(samples)):
        if i==len(samples)-1 or samples[i]["cell"]!=samples[start]["cell"]:
            chunks.append((samples[start]["cell"],start,i))
            start = i
    for cell,start,end in chunks:
        record = owners[cell]
        levels = record.setdefault("spines",{}).setdefault(name,[spine.empty() for _ in range(4)])
        for level,mesh in enumerate(levels):
            sides = (18,14,10,8)[level]
            rings = [start,*range(start+(1,2,4,8)[level],end,(1,2,4,8)[level]),end]
            offset = len(mesh["vertices"])
            phase = math.floor(distances[start]/24.)
            for index in rings:
                item = samples[index]
                tangent = spine.unit(spine.subtract(samples[min(index+1,len(samples)-1)]["p"],samples[max(index-1,0)]["p"]))
                normal = item["n"]
                normal = spine.unit(spine.subtract(normal,tuple(v*fit.dot(normal,tangent) for v in tangent)))
                lateral = spine.unit(fit.cross(normal,tangent))
                for side in range(sides):
                    angle = math.tau*side/sides
                    across,outward,colour = section(item["radius"],distances[index],angle,seed,item["fade"])
                    p = spine.add(item["p"],tuple(v*across for v in lateral))
                    n = normal
                    if item["field"]:
                        p,n,_ = item["field"].sample(p[0],p[1])
                        if not item["field"].underside:
                            n = (0.,0.,1.)
                    p = spine.add(p,tuple(v*outward for v in n))
                    mesh["vertices"].append(frame.owner_point(record,p))
                    mesh["uvs"].append((distances[index]/24.-phase,.5+.48*math.sin(angle)))
                    mesh["colors"].append(colour)
            for row in range(len(rings)-1):
                for side in range(sides):
                    a = offset+row*sides+side
                    d = offset+row*sides+(side+1)%sides
                    b,c = a+sides,d+sides
                    mesh["triangles"].extend((a,c,b,a,d,c))
            for row in (0,len(rings)-1):
                indices = [offset+row*sides+i for i in range(sides)]
                middle = len(mesh["vertices"])
                mesh["vertices"].append(tuple(sum(mesh["vertices"][i][a] for i in indices)/sides for a in range(3)))
                mesh["uvs"].append((distances[rings[row]]/24.-phase,.5))
                mesh["colors"].append((0.,.12,1.,1.))
                for side in range(sides):
                    a,b = indices[side],indices[(side+1)%sides]
                    mesh["triangles"].extend((middle,b,a) if row==0 else (middle,a,b))


def extend(owners, rows, network, form):
    spec = network.get("ramp_feed")
    selected = context(rows) if spec else None
    if not selected:
        return owners
    ramp,cap,outlet = selected
    frame = spine.room_frame(rows)
    from tools.world_art.audition_olthoi_room import height_sampler
    sample = height_sampler()
    patches = fit.describe([cap],(cap["cell"],))
    cap_record = record(cap)
    cap_record["groups"]["crown"] = [fit.combine([fit.build(p,step,sample,fit.exposed_edges(p,patches)) for p in patches]) for step in (12.5,25.,50.,100.)]
    owners[cap["cell"]] = cap_record
    owners.setdefault(outlet["cell"],record(outlet))
    floor,roof = Field(),Field(True)
    for cell,r in owners.items():
        for role,levels in r["groups"].items():
            if role=="floor" and cell!=ramp["cell"]:
                floor.add(cell,levels[0],lambda p,r=r:frame.local(spine.world_point(r,p)))
            if role=="crown" and cell in (ramp["cell"],cap["cell"]):
                roof.add(cell,levels[0],lambda p,r=r:frame.local(spine.world_point(r,p)))
    donor,target = original_tunnel(outlet,spec["tunnel_fraction"])
    for mesh in donor:
        roof.add(outlet["cell"],mesh,lambda p:frame.local(spine.world_point(outlet,p)))
    a,tip,b,forward = ledge(ramp,outlet,frame)
    rim = rim_path(a,tip,b,floor,spec["radii"][1])
    incoming = spine.unit(spine.subtract(tip,a))
    guide = spec["approach"]
    if forward[0] < 0:
        guide = [(-x,-y) for x,y in guide]
        nodes = (p for route in network["floor"] for p in route["points"])
        guide[0] = min(nodes,key=lambda p:math.dist(p,guide[0]))
    controls = [(p[0]*frame.half[0],p[1]*frame.half[1],0.) for p in guide]
    controls += [spine.add(rim[0]["p"],tuple(-v*140. for v in incoming)),rim[0]["p"]]
    approach = curve_path(controls,floor,spec["radii"][:2],form["ramp_curve"],True)
    descent = descent_path(tip,forward,cap,roof,floor,frame.local(spine.world_point(outlet,target)),spec)
    for name,path in (("ramp_approach",approach),("ramp_descent",descent)):
        append_tube(owners,frame,path,name,spec["seed"],form["section"])
    original = runpy.run_path(str(spine.SOURCE/"ramp_saddle.py"))
    end = tail_end(ramp,b,tip,frame)
    rim,body_length = extend_tail(rim,b,end,floor,spec["radii"][1])
    entry = dict(radius=approach[-1]["radius"],distance=arc_distances(approach)[-1],seed=spec["seed"],section=form["section"])
    append_saddle(owners,frame,rim,(a,tip,b,end),floor,spec["saddle_width"],original["mesh"],forward,body_length,original["TAIL_START"],entry)
    join_entry(owners[rim[0]["cell"]],original["mesh"])
    append_saddle(owners,frame,rim,(a,tip,b,end),floor,spec["saddle_width"],original["mucus"],forward,body_length,original["TAIL_START"],name="ramp_mucus")
    return apply_lod_policy(owners)
