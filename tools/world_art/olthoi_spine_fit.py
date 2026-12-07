"""Fit the original spine network to install-local room surfaces for audition.

Only normalized paths/section code are authored payloads. Surface triangles,
derived tube meshes, and cell bindings stay in the ignored local fit output.
"""
import collections
import math
from pathlib import Path
import runpy
import statistics

from tools.world_art import olthoi_patch_fit as fit

SOURCE = Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines"


def unit(vector):
    length = math.sqrt(fit.dot(vector,vector))
    if length < 1e-9:
        raise ValueError("Degenerate spine frame")
    return tuple(v/length for v in vector)


def add(a,b):
    return tuple(x+y for x,y in zip(a,b))


def subtract(a,b):
    return tuple(x-y for x,y in zip(a,b))


def rotation(record):
    w,x,y,z = record["rotation"]
    return (w,-x,y,-z)


def world_point(record, point):
    return add(fit.rotate(point,rotation(record)),(record["position"][0]*100,-record["position"][1]*100,record["position"][2]*100))


class Frame:
    def __init__(self, origin, axis, half):
        self.origin = origin
        self.x = (*unit((*axis,0.))[:2],0.)
        self.y = (-self.x[1],self.x[0],0.)
        self.half = half

    def local(self, point):
        delta = subtract(point,self.origin)
        return (fit.dot(delta,self.x),fit.dot(delta,self.y),delta[2])

    def world(self, point):
        return add(self.origin,add(tuple(v*point[0] for v in self.x),add(tuple(v*point[1] for v in self.y),(0,0,point[2]))))

    def owner_point(self, record, point):
        q = rotation(record)
        return fit.rotate(subtract(self.world(point),world_point(record,(0,0,0))),(q[0],-q[1],-q[2],-q[3]))

    def owner_normal(self, record, normal):
        q = rotation(record)
        world = add(tuple(v*normal[0] for v in self.x),add(tuple(v*normal[1] for v in self.y),(0,0,normal[2])))
        return fit.rotate(world,(q[0],-q[1],-q[2],-q[3]))


def room_frame(rows):
    room = [r for r in rows if r["room"]]
    corners = [world_point(r,(x*100,y*100,z*100)) for r in room
               for x in (r["bounds"][0][0],r["bounds"][1][0])
               for y in (r["bounds"][0][1],r["bounds"][1][1])
               for z in (r["bounds"][0][2],r["bounds"][1][2])]
    centre = tuple((min(p[i] for p in corners)+max(p[i] for p in corners))*.5 for i in range(2))
    entries = [r for r in rows if not r["room"] and any(f[0]==fit.WALL for f in r["faces"])
               and any(f[0]==0x08000112 and f[1][2]>.95 for f in r["faces"])]
    if len(entries) != 1:
        raise ValueError("The spine audition needs one mixed hive entrance to orient its network")
    entry = world_point(entries[0],(0,0,0))
    axis = unit((centre[0]-entry[0],centre[1]-entry[1],0.))
    base = statistics.median(r["position"][2]*100 for r in room if any(f[0]==fit.GROUND for f in r["faces"]))
    frame = Frame((*centre,base),axis[:2],(1,1))
    frame.half = tuple(max(abs(frame.local(p)[i]) for p in corners) for i in range(2))
    return frame


class Surfaces:
    """An XY ray index over the already fitted surfaces, preserving their holes."""
    def __init__(self, fallback=None, *, minimum_z=None):
        self.bins = collections.defaultdict(list)
        self.cache = {}
        self.fallback = fallback
        self.minimum_z = {"floor":-20, "crown":400} if minimum_z is None else minimum_z

    def append(self, owner, kind, mesh, transform=lambda p:p):
        vertices = [transform(p) for p in mesh["vertices"]]
        for offset in range(0,len(mesh["triangles"]),3):
            a,b,c = (vertices[i] for i in mesh["triangles"][offset:offset+3])
            normal = fit.cross(subtract(c,a),subtract(b,a))
            denominator = (b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
            if abs(denominator) < 1e-8:
                continue
            normal = unit(normal)
            triangle = (a,b,c,normal,owner,denominator)
            for x in range(math.floor(min(p[0] for p in (a,b,c))/50),math.floor(max(p[0] for p in (a,b,c))/50)+1):
                for y in range(math.floor(min(p[1] for p in (a,b,c))/50),math.floor(max(p[1] for p in (a,b,c))/50)+1):
                    self.bins[kind,x,y].append(triangle)

    def sample(self, kind, x, y):
        key = (kind,round(x,5),round(y,5))
        if key not in self.cache:
            found = []
            for a,b,c,normal,owner,denominator in self.bins.get((kind,math.floor(x/50),math.floor(y/50)),()):
                u = ((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/denominator
                v = ((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/denominator
                if min(u,v,1-u-v) < -1e-6:
                    continue
                z = u*a[2]+v*b[2]+(1-u-v)*c[2]
                if z < self.minimum_z.get(kind, -math.inf):
                    continue
                found.append(((x,y,z),normal,owner))
            self.cache[key] = (min(found,key=lambda p:p[0][2]) if kind=="crown" else max(found,key=lambda p:p[0][2])) if found else None
            if not found and self.fallback is not None:
                self.cache[key] = self.fallback.sample(kind, x, y)
        return self.cache[key]


def path_samples(spec, frame, surfaces, curve):
    controls = [(p[0]*frame.half[0],p[1]*frame.half[1]) for p in spec["points"]]
    length = sum(math.dist(a,b) for a,b in zip(controls,controls[1:]))
    count = max(8,math.ceil(length/12.5))
    points = []
    distances = [0.]
    for i in range(count+1):
        x,y = curve(controls,i/count)
        hit = surfaces.sample(spec["kind"],x,y)
        if not hit:
            raise ValueError(f"Spine {spec['name']} leaves its {spec['kind']} support at {x:.1f}, {y:.1f}")
        points.append(hit)
        if i:
            distances.append(distances[-1]+math.dist(points[-2][0],hit[0]))
    owners = []
    for a,b in zip(points,points[1:]):
        middle = surfaces.sample(spec["kind"],(a[0][0]+b[0][0])*.5,(a[0][1]+b[0][1])*.5)
        if not middle:
            raise ValueError("Spine crosses an unsupported opening")
        owners.append(middle[2])
    chunks = []
    start = 0
    for index in range(1,len(owners)+1):
        if index == len(owners) or owners[index] != owners[start]:
            chunks.append((owners[start],start,index))
            start = index
    return points,distances,chunks


def append_chunk(mesh, spec, samples, distances, start, end, level, surfaces, frame, record, section):
    rings = [start,*range(start+(1,2,4,8)[level],end,(1,2,4,8)[level]),end]
    sides = (18,14,10,8)[level]
    offset = len(mesh["vertices"])
    phase = math.floor(distances[start]/24.)
    for index in rings:
        centre,normal,_ = samples[index]
        tangent = unit(subtract(samples[min(len(samples)-1,index+1)][0],samples[max(0,index-1)][0]))
        lateral = unit(fit.cross(normal,tangent))
        fade = min(1.,distances[index]/90. if spec.get("bury_start") else 1.,
                   (distances[-1]-distances[index])/90. if spec.get("bury_end") else 1.)
        fade = fade*fade*(3.-2.*fade)
        for side in range(sides):
            across,outward,colour = section(spec["radius"],distances[index],math.tau*side/sides,spec["seed"],fade)
            x,y = centre[0]+lateral[0]*across,centre[1]+lateral[1]*across
            hit = surfaces.sample(spec["kind"],x,y)
            if not hit:
                raise ValueError(f"Spine {spec['name']} is too close to an opening at {x:.1f}, {y:.1f}")
            point = add(hit[0],tuple(v*outward for v in hit[1]))
            mesh["vertices"].append(frame.owner_point(record,point))
            mesh["uvs"].append((distances[index]/24.-phase,.5+.48*math.sin(math.tau*side/sides)))
            mesh["colors"].append(colour)
    for ring in range(len(rings)-1):
        for side in range(sides):
            a = offset+ring*sides+side
            d = offset+ring*sides+(side+1)%sides
            b,c = a+sides,d+sides
            # Clockwise outward faces in UE, for both upward and downward seating.
            mesh["triangles"].extend((a,c,b,a,d,c))
    for ring in (0,len(rings)-1):
        indices = [offset+ring*sides+i for i in range(sides)]
        middle = len(mesh["vertices"])
        mesh["vertices"].append(tuple(sum(mesh["vertices"][i][axis] for i in indices)/sides for axis in range(3)))
        mesh["uvs"].append((distances[rings[ring]]/24.-phase,.5))
        mesh["colors"].append((0.,.12,1.,1.))
        for side in range(sides):
            a,b = indices[side],indices[(side+1)%sides]
            mesh["triangles"].extend((middle,b,a) if ring==0 else (middle,a,b))
    last = offset+(len(rings)-1)*sides
    return {key:mesh[key][last:last+sides] for key in ("vertices","uvs","colors")}


def empty():
    return dict(vertices=[],triangles=[],uvs=[],colors=[])


def seat_gill(owners, frame, spec, points, distances, section):
    # Gills2 is authored in its donor cell frame. Its hood follows a line
    # 33.6 degrees off local X; its throat sits directly below the hood.
    fraction, scale = spec["gill"]["at"], spec["gill"]["scale"]
    at = min(range(len(points)), key=lambda i: abs(distances[i] - fraction*distances[-1]))
    point, normal, cell = points[at]
    owner = owners[cell]
    if owner.get("central_roof") or "gill_mount" in owner:
        raise ValueError(f"Duplicate ceiling gill in {cell}")
    _, crest, _ = section(spec["radius"], distances[at], 0., spec["seed"])
    seat = frame.owner_point(owner, add(point, tuple(v*(crest-3.) for v in normal)))
    # Fit to the branch over the hood's length. On a banked vault the two
    # ends can differ by almost a metre even when the local relief is shallow.
    start = points[max(0,at-7)][0]
    end = points[min(at+7,len(points)-1)][0]
    tangent = frame.owner_normal(owner, subtract(end,start))
    heading = math.atan2(tangent[1],tangent[0])
    yaw = (heading + math.radians(33.6))*.5
    pitch = -.5*math.atan2(tangent[2],math.hypot(*tangent[:2]))
    # Turn the donor in plan, then pitch about the transverse horizontal axis.
    x = -math.sin(heading)*math.sin(pitch)
    y = math.cos(heading)*math.sin(pitch)
    cosine, sine = math.cos(yaw), math.sin(yaw)
    rotation = (math.cos(pitch)*cosine, x*cosine+y*sine, y*cosine-x*sine, math.cos(pitch)*sine)
    anchor = fit.rotate(tuple(v*scale for v in (-51.763,-108.121,284.)),rotation)
    throat = fit.rotate((0.,0.,(213.732-284.)*scale),rotation)
    owner["gill_mount"] = dict(translation=subtract(seat,anchor), rotation=(*rotation[1:],rotation[0]),
                               scale=scale, emitter=add(seat,throat))


def generate(owners, rows, network, form, *, frame=None, fallback=None):
    if frame is None:
        frame = room_frame(rows)
    surfaces = Surfaces(fallback)
    for cell,record in list(owners.items()):
        for kind,levels in record["groups"].items():
            if kind in ("floor","crown"):
                surfaces.append(cell,kind,levels[0],lambda p,r=record:frame.local(world_point(r,p)))
    # A narrow hive entrance can share a built floor with its tunnel. Fit only
    # the spine to that floor; never replace its independent finish or shell.
    for row in rows:
        if row["room"] or row["cell"] in owners:
            continue
        native = [p for p in row["patches"] if int(row["surfaces"][p[0]],0)==0x08000112 and p[1][2]>.95]
        if not native:
            continue
        record = dict(shape=row["shape"],position=row["position"],rotation=row["rotation"],bounds=row["bounds"],
                      groups={},reuse_group=None,central_roof=False)
        owners[row["cell"]] = record
        selected = dict(row,patches=native)
        for patch in fit.describe([selected],(row["cell"],)):
            mesh = fit.build(patch,100,lambda *_:0.,[False]*len(patch["outline"]))
            surfaces.append(row["cell"],"floor",mesh,lambda p,r=record:frame.local(world_point(r,p)))
    routes = {}
    closed_entry_corner = any(record.get("reuse_group") == "CornerARoof" for record in owners.values())
    for kind in ("floor","crown"):
        for path in network[kind]:
            spec = dict(path,kind=kind)
            if closed_entry_corner and spec["name"] == "upper_west_vault":
                # The closed corner cuts diagonally across the original endpoint.
                # Bury this unpaired branch on the same bank as its last control.
                spec["points"] = spec["points"][:-1] + [[-.80,-.79]]
            points,distances,chunks = path_samples(spec,frame,surfaces,form["curve"])
            route = dict(spec=spec,points=points,distances=distances,rings={})
            routes[kind,spec["name"]] = route
            for cell,start,end in chunks:
                record = owners[cell]
                levels = record.setdefault("spines",{}).setdefault(kind,[empty() for _ in range(4)])
                for level,mesh in enumerate(levels):
                    ring = append_chunk(mesh,spec,points,distances,start,end,level,surfaces,frame,record,form["section"])
                    if end == len(points)-1:
                        ring["vertices"] = [frame.local(world_point(record,p)) for p in ring["vertices"]]
                        route["rings"][level] = ring
            if "gill" in spec:
                seat_gill(owners, frame, spec, points, distances, form["section"])
            for fraction in spec["lights"]:
                at = min(range(len(distances)),key=lambda i:abs(distances[i]-fraction*distances[-1]))
                point,normal,cell = points[at]
                _,crest,_ = form["section"](spec["radius"],distances[at],0.,spec["seed"])
                location = add(point,tuple(v*(crest+1.5) for v in normal))
                preset = network["light_preset"]
                owners[cell].setdefault("spine_lights",[]).append(dict(point=frame.owner_point(owners[cell],location),
                    normal=frame.owner_normal(owners[cell],normal),colour=preset["colour"],power=preset["power"],
                    reach=preset[kind+"_reach"],scale=preset["scale"],falloff=preset["falloff"],kind=kind))
    if network.get("climbs"):
        from tools.world_art.olthoi_wall_spine_fit import append
        append(owners,frame,routes,network["climbs"],form)
    return {cell:r for cell,r in owners.items() if r["groups"] or r.get("spines")}


def extend(owners, rows):
    import json
    network = json.loads((SOURCE/"network.json").read_text(encoding="ascii"))
    form = runpy.run_path(str(SOURCE/"section.py"))
    result = generate(owners,rows,network,form)
    print("SPINE_NETWORK",sum(len(r.get("spines",{})) for r in result.values()),"owned meshes;",
          sum(len(r.get("spine_lights",[])) for r in result.values()),"light organs",flush=True)
    from tools.world_art.olthoi_entrance_fit import extend as entrances
    result = entrances(result,rows)
    from tools.world_art.olthoi_ramp_spine_fit import extend as ramp
    return ramp(result,rows,network,form)
