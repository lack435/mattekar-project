"""Seat a connected spine on the displayed bank, wall panels and roof join."""
import json
import math
from pathlib import Path

from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spine

HIVE = Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive"


class WallField:
    def __init__(self, direction, minimum):
        self.direction = spine.unit((*direction,0.))
        self.side = (self.direction[1],-self.direction[0],0.)
        self.minimum = minimum
        self.surfaces = spine.Surfaces()

    def chart(self, point):
        return (fit.dot(point,self.side),point[2],-fit.dot(point,self.direction))

    def unchart(self, point):
        return spine.add(tuple(a*point[0]-b*point[2] for a,b in zip(self.side,self.direction)),(0,0,point[1]))

    def add(self, cell, mesh, transform):
        vertices = [self.chart(transform(p)) for p in mesh["vertices"]]
        triangles = []
        for offset in range(0,len(mesh["triangles"]),3):
            indices = mesh["triangles"][offset:offset+3]
            a,b,c = (vertices[i] for i in indices)
            normal = fit.cross(spine.subtract(c,a),spine.subtract(b,a))
            if normal[2] <= .02*math.sqrt(fit.dot(normal,normal)):
                continue
            # Limit rays to this wall's band, excluding distant roof folds.
            polygon = [a,b,c]
            clipped = []
            for previous,current in zip(polygon[-1:]+polygon[:-1],polygon):
                before,after = previous[2]<=-self.minimum,current[2]<=-self.minimum
                if before != after:
                    t = (-self.minimum-previous[2])/(current[2]-previous[2])
                    clipped.append(tuple(p+(q-p)*t for p,q in zip(previous,current)))
                if after:
                    clipped.append(current)
            start = len(vertices)
            vertices.extend(clipped)
            for i in range(1,len(clipped)-1):
                triangles.extend((start,start+i,start+i+1))
        self.surfaces.append(cell,"wall",dict(vertices=vertices,triangles=triangles))

    def sample(self, across, height):
        hit = self.surfaces.sample("wall",across,height)
        if not hit:
            raise ValueError(f"Wall spine leaves its displayed support at {across:.1f}, {height:.1f}")
        point,normal,cell = hit
        return self.unchart(point),self.unchart(normal),cell

    def seat(self, point):
        return self.sample(fit.dot(point,self.side),point[2])


def build_field(owners, frame, direction, floor, crown, source=HIVE):
    axis = spine.unit((*direction,0.))
    minimum = min(fit.dot(route["points"][-1][0],axis) for route in (floor,crown))-100.
    field = WallField(direction,minimum)
    groups = json.loads((Path(source)/"modules.json").read_text(encoding="ascii"))["groups"]
    across = [fit.dot(route["points"][-1][0],field.side) for route in (floor,crown)]
    for cell,record in owners.items():
        corners = [frame.local(spine.world_point(record,(x*100,y*100,z*100)))
                   for x in (record["bounds"][0][0],record["bounds"][1][0])
                   for y in (record["bounds"][0][1],record["bounds"][1][1])
                   for z in (record["bounds"][0][2],record["bounds"][1][2])]
        extent = [fit.dot(p,field.side) for p in corners]
        if max(extent)<min(across)-100. or min(extent)>max(across)+100.:
            continue
        meshes = [levels[0] for role,levels in record["groups"].items()
                  if role in ("floor","crown") or (role=="wall" and not record.get("reuse_group"))]
        if record.get("reuse_group"):
            for piece in groups[record["reuse_group"]]["pieces"]:
                if piece["finish"] in ("wall","join","lower"):
                    mesh = json.loads((Path(source)/"Meshes"/(piece["name"]+".json")).read_text(encoding="ascii"))["levels"][0]
                    t = mesh["triangles"]
                    mesh["triangles"] = [v for i in range(0,len(t),3) for v in (t[i],t[i+2],t[i+1])]
                    meshes.append(mesh)
        for mesh in meshes:
            field.add(cell,mesh,lambda p,r=record:frame.local(spine.world_point(r,p)))
    return field


def guide_offset(guide, height):
    for (a,x),(b,y) in zip(guide,guide[1:]):
        if height <= b:
            t = max(0.,min(1.,(height-a)/(b-a)))
            return x+(y-x)*t*t*(3.-2.*t)
    return guide[-1][1]


def route_samples(field, floor, crown, guide, half):
    first,last = floor["points"][-1],crown["points"][-1]
    a,b = field.chart(first[0]),field.chart(last[0])
    count = max(16,math.ceil(math.dist(a,b)/10.))
    samples = []
    for index in range(count+1):
        t = index/count
        shift = guide_offset(guide,t)*max(half)
        samples.append(field.sample(a[0]+(b[0]-a[0])*t+shift,a[1]+(b[1]-a[1])*t))
    samples[0],samples[-1] = first,last
    distances = [0.]
    for a,b in zip(samples,samples[1:]):
        distances.append(distances[-1]+math.dist(a[0],b[0]))
    chunks = []
    start = 0
    for index in range(1,len(samples)):
        if index == len(samples)-1 or samples[index][2] != samples[start][2]:
            chunks.append((samples[start][2],start,index))
            start = index
    return samples,distances,chunks


def append_chunk(mesh, record, frame, field, spec, samples, distances, start, end, level, floor, crown, section):
    sides = (18,14,10,8)[level]
    rings = [start,*range(start+(1,2,4,8)[level],end,(1,2,4,8)[level]),end]
    offset = len(mesh["vertices"])
    first_uv = floor["rings"][level]["uvs"][0][0]
    end_uv = crown["rings"][level]["uvs"][0][0]
    phase = end_uv-(first_uv+distances[-1]/24.)
    phase -= round(phase)
    for index in rings:
        centre,normal,_ = samples[index]
        t = distances[index]/distances[-1]
        tangent = spine.unit(spine.subtract(samples[min(index+1,len(samples)-1)][0],samples[max(0,index-1)][0]))
        lateral = spine.unit(fit.cross(normal,tangent))
        radius = floor["spec"]["radius"]*(1-t)+crown["spec"]["radius"]*t
        for side in range(sides):
            if index in (0,len(samples)-1):
                ring = (floor if index==0 else crown)["rings"][level]
                at = side if index==0 else (-side)%sides
                point,uv,colour = (ring[key][at] for key in ("vertices","uvs","colors"))
                if index == len(samples)-1:
                    uv = (uv[0]+round(first_uv+distances[-1]/24.+phase-end_uv),uv[1])
            else:
                angle = math.tau*side/sides
                across,outward,colour = section(radius,distances[index],angle,spec["seed"])
                contact,seat_normal,_ = field.seat(spine.add(centre,tuple(v*across for v in lateral)))
                point = spine.add(contact,tuple(v*outward for v in seat_normal))
                turn = t*t*(3-2*t)
                uv = (first_uv+distances[index]/24.+phase*turn,.5+.48*math.sin(angle+math.pi*turn))
            mesh["vertices"].append(frame.owner_point(record,point))
            mesh["uvs"].append(uv)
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
        mesh["uvs"].append((mesh["uvs"][indices[0]][0],.5))
        mesh["colors"].append((0.,.12,1.,1.))
        for side in range(sides):
            a,b = indices[side],indices[(side+1)%sides]
            mesh["triangles"].extend((middle,b,a) if row==0 else (middle,a,b))


def append(owners, frame, routes, climbs, form):
    for spec in climbs:
        floor,crown = routes["floor",spec["floor"]],routes["crown",spec["crown"]]
        field = build_field(owners,frame,spec["direction"],floor,crown)
        points,distances,chunks = route_samples(field,floor,crown,spec["guide"],frame.half)
        for cell,start,end in chunks:
            record = owners[cell]
            levels = record.setdefault("spines",{}).setdefault("wall",[spine.empty() for _ in range(4)])
            for level,mesh in enumerate(levels):
                append_chunk(mesh,record,frame,field,spec,points,distances,start,end,level,floor,crown,form["section"])
