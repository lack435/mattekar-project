"""Reuse the accepted gallery jambs at matching install-local hive entrances.

Only the existing original gallery payload supplies geometry. Measurements choose
the local fit/owners; derived results stay in the ignored audition output.
"""
import collections
import hashlib
import json
import math
from pathlib import Path

from tools.world_art import olthoi_patch_fit as fit
from tools.world_art import olthoi_spine_fit as spines

SOURCE = Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery"


def risers(mesh):
    """Keep the two connected climbing tubes, separate from the flat floor run."""
    neighbors = collections.defaultdict(set)
    for offset in range(0,len(mesh["triangles"]),3):
        a,b,c = mesh["triangles"][offset:offset+3]
        neighbors[a].update((b,c))
        neighbors[b].update((a,c))
        neighbors[c].update((a,b))
    remaining = set(neighbors)
    selected = set()
    climbing = 0
    while remaining:
        pending = [next(iter(remaining))]
        component = set()
        while pending:
            index = pending.pop()
            if index in component:
                continue
            component.add(index)
            pending.extend(neighbors[index]-component)
        remaining.difference_update(component)
        if max(mesh["vertices"][i][2] for i in component) > 300.:
            selected.update(component)
            climbing += 1
    if climbing != 2:
        raise ValueError("Expected two complete original gallery jamb risers")
    indices = sorted(selected)
    remap = {index:i for i,index in enumerate(indices)}
    result = {key:[mesh[key][i] for i in indices] for key in ("vertices","uvs","colors")}
    result["triangles"] = [remap[index] for offset in range(0,len(mesh["triangles"]),3)
                           if mesh["triangles"][offset] in selected for index in mesh["triangles"][offset:offset+3]]
    return result


def yaw_point(point, yaw):
    c,s = math.cos(yaw),math.sin(yaw)
    x,y,z = point
    return (c*x-s*y,s*x+c*y,z)


def entrances(rows, slopes=()):
    by_cell = {row["cell"]:row for row in rows}
    result = []
    for room in rows:
        actual = {face[0] for face in room["faces"]}
        if not room["room"] or not {fit.GROUND,fit.WALL}.issubset(actual):
            continue
        for finish,normal,distance,_area in room["faces"]:
            if finish != fit.WALL or abs(normal[2])>.0001 or abs(distance+5.)>.001:
                continue
            yaw = math.atan2(-normal[1],normal[0])
            bank = (normal[0]*.5144957,normal[1]*.5144957,.8574929)
            if not any(face[0]==fit.GROUND and max(abs(a-b) for a,b in zip(face[1],bank))<.0001 for face in room["faces"]):
                continue
            matches = []
            for portal in room["portals"]:
                tunnel = by_cell.get(portal["other"])
                if not tunnel or tunnel["room"] or not {0x08000110,0x08000112}.issubset({face[0] for face in tunnel["faces"]}):
                    continue
                if not any(p["other"]==room["cell"] for p in tunnel.get("portals",())):
                    continue
                if tunnel["cell"] not in slopes:
                    if not any(f[0]==0x08000112 and f[1][2]>.9999 and abs(f[2])<.001 for f in tunnel["faces"]):
                        continue
                    if not any(f[0] in (0x08000111,0x08000113) and f[1][2]<-.9999 and abs(f[2]+3.75)<.001 for f in tunnel["faces"]):
                        continue
                points = [yaw_point((x*100,-y*100,z*100),-yaw)
                          for x in (portal["bounds"][0][0],portal["bounds"][1][0])
                          for y in (portal["bounds"][0][1],portal["bounds"][1][1])
                          for z in (portal["bounds"][0][2],portal["bounds"][1][2])]
                minimum = tuple(min(p[i] for p in points) for i in range(3))
                maximum = tuple(max(p[i] for p in points) for i in range(3))
                if max(abs(a-b) for actual,expected in ((minimum,(-500.,-233.928,300.)),(maximum,(-500.,233.928,375.)))
                       for a,b in zip(actual,expected)) < .2:
                    matches.append(tunnel)
            if len(matches) > 1:
                raise ValueError("Ambiguous reciprocal tunnel at a gallery entrance")
            if matches:
                result.append((room,matches[0],yaw))
    return result


def converted(mesh, transform):
    triangles = mesh["triangles"]
    return dict(vertices=[transform(p) for p in mesh["vertices"]],uvs=mesh["uvs"],colors=mesh["colors"],
                triangles=[v for i in range(0,len(triangles),3) for v in (triangles[i],triangles[i+2],triangles[i+1])])


def throat_transform(room,tunnel,yaw):
    q=spines.rotation(tunnel)
    inverse=(q[0],-q[1],-q[2],-q[3])
    origin=spines.world_point(tunnel,(0,0,0))
    def transform(point):
        x,y,z=point
        pos=spines.world_point(room,yaw_point((-1000.+y,-x,z),yaw))
        return fit.rotate(spines.subtract(pos,origin),inverse)
    return transform


def canopy_fits(match, corners):
    transform=throat_transform(*match)
    low,high=match[1]["bounds"]
    return all(low[i]*100-.2 <= p[i] <= high[i]*100+.2 for corner in corners for p in [transform(corner)] for i in (0,1))


def attach(owners, rows, original, slopes=()):
    matches = entrances(rows, slopes)
    if not matches:
        return owners
    jambs = [risers(level) for level in original["floor_spines_MouthB"]]
    return fit_ports(owners, matches, jambs, original["floor_spines_CeilingB"], slopes)


def fit_ports(owners, matches, jambs, canopy, slopes=()):
    for room,tunnel,yaw in matches:
        owner = owners[room["cell"]]
        owner.setdefault("spines",{})["jambs"] = [converted(level,lambda p:yaw_point(p,yaw)) for level in jambs]
        transform = throat_transform(room,tunnel,yaw)
        floor = next((f for f in tunnel["faces"] if f[0]==0x08000112), None) if tunnel["cell"] in slopes else None
        def throat_point(point):
            # The accepted arm ceiling starts at +500, in a frame one tile out.
            x,y,z = point
            tx,ty,tz = transform(point)
            if floor:
                # The flat donor is at the room elevation. Follow the measured
                # slope from that lip, in the tunnel's reflected UE local frame.
                nx,ny,nz = floor[1]
                tz = z + (100*floor[2]-nx*tx+ny*ty)/nz
            return tx,ty,tz
        levels = [converted(level,throat_point) for level in canopy]
        if any(p[i]<tunnel["bounds"][0][i]*100-.2 or p[i]>tunnel["bounds"][1][i]*100+.2
               for level in levels for p in level["vertices"] for i in (0,1)):
            raise ValueError("The accepted ceiling continuation leaves its adjoining tunnel")
        target = owners.setdefault(tunnel["cell"],dict(shape=tunnel["shape"],position=tunnel["position"],rotation=tunnel["rotation"],
                                   bounds=tunnel["bounds"],groups={},reuse_group=None,central_roof=False))
        target.setdefault("spines",{})["throat"] = levels
    return owners


def extend(owners, rows, source=SOURCE, *, slopes=()):
    if not entrances(rows, slopes):
        return owners
    path = Path(source)/"geometry.mesh.json"
    payload = json.loads((Path(source)/"payload.json").read_text(encoding="ascii"))
    if payload["schema"] != "mattekar.olthoi-gallery.payload.v1" or payload["spdx_license"] != "MIT":
        raise ValueError("Expected the original MIT gallery payload")
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != payload["files"][path.name]:
        raise ValueError("Original gallery geometry does not match its payload")
    return attach(owners,rows,json.loads(data),slopes)
