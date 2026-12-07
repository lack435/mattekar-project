"""Install-local Olthoi surface fitting for editor look development.

Native patch outlines are fit inputs, never authored payloads. The result must
stay under an ignored local output directory. Selection uses actual patch
finishes; cell/shape identities are only labels for binding a preview.
"""
import math

from tools.world_art.envcell_profile import along

GROUND, WALL, ROOF = 0x080004C6, 0x080004C7, 0x080004C9
FINISHES = {GROUND: "floor", WALL: "wall", ROOF: "crown"}


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def rotate(point, quaternion):
    w, x, y, z = quaternion
    length = math.sqrt(w*w+x*x+y*y+z*z)
    if not math.isfinite(length) or length < 1e-8:
        raise ValueError("Invalid cell rotation")
    w, x, y, z = (c/length for c in (w,x,y,z))
    q = (x, y, z)
    twice = tuple(2*v for v in cross(q, point))
    return tuple(a + w*b + c for a, b, c in zip(point, twice, cross(q, twice)))


def clip(polygon, border):
    """Clip one convex polygon without joining disconnected native patches."""
    for a, b in zip(border, border[1:] + border[:1]):
        if not polygon:
            break
        def distance(p):
            return (b[0]-a[0])*(p[1]-a[1]) - (b[1]-a[1])*(p[0]-a[0])
        result = []
        previous = polygon[-1]
        before = distance(previous)
        for current in polygon:
            after = distance(current)
            if (before >= -1e-8) != (after >= -1e-8):
                alpha = before / (before-after)
                result.append(tuple(x + (y-x)*alpha for x, y in zip(previous, current)))
            if after >= -1e-8:
                result.append(current)
            previous, before = current, after
        polygon = result
    return polygon


def area(polygon):
    return sum(a[0]*b[1]-a[1]*b[0] for a, b in zip(polygon, polygon[1:]+polygon[:1]))*.5


def describe(rows, ramp_cells=()):
    """Resolve finishes, allowing cave ramp surfaces only in explicit preview scope.

    Ramp selection is a review choice, not a global cave-finish replacement rule.
    A runtime owner must derive the equivalent adjacency context before admission.
    """
    result = []
    for row in rows:
        for slot, normal, distance, outline in row["patches"]:
            finish = int(row["surfaces"][slot], 0)
            role = FINISHES.get(finish)
            if row["cell"] in ramp_cells and finish in (0x08000112, 0x08000113):
                role = "floor" if normal[2] > .7 else "crown" if normal[2] < -.4 else "wall"
            if not role:
                continue
            if (len(outline) < 3 or area(outline) <= 1e-8 or
                not all(math.isfinite(c) for p in outline for c in p) or
                any((b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0]) < -1e-5
                    for a,b in zip(outline,outline[1:]+outline[:1]) for p in outline)):
                raise ValueError("Expected a convex inward patch")
            if not math.isfinite(distance) or abs(dot(normal,normal)-1.) > .001:
                raise ValueError("Invalid native patch plane")
            u = along(normal)
            v = cross(normal, u)
            def world(point, row=row):
                return tuple((a+b)*100 for a, b in zip(rotate(point, row["rotation"]), row["position"]))
            local = [tuple(normal[i]*distance + u[i]*a + v[i]*b for i in range(3)) for a, b in outline]
            result.append(dict(cell=row["cell"], slot=slot, role=role, normal=normal, distance=distance,
                               rotation=row["rotation"], ramp=row["cell"] in ramp_cells,
                               outline=[tuple(c*100 for c in p) for p in outline], u=u, v=v,
                               world=world, world_normal=rotate(normal, row["rotation"]),
                               world_outline=[world(p) for p in local]))
    return result


def exposed_edges(patch, patches):
    """Keep relief through coplanar joins; taper at sharp edges and apertures."""
    result = []
    for a, b in zip(patch["world_outline"], patch["world_outline"][1:]+patch["world_outline"][:1]):
        middle = tuple((x+y)*.5 for x, y in zip(a, b))
        tangent = tuple(y-x for x, y in zip(a, b))
        inward = cross(patch["world_normal"], tangent)
        length = math.sqrt(dot(inward, inward))
        probe = tuple(x-y/length*.1 for x, y in zip(middle, inward))
        shared = False
        for other in patches:
            if other is patch or other["role"] != patch["role"] or dot(other["world_normal"], patch["world_normal"]) < .99999:
                continue
            vertices = other["world_outline"]
            if abs(dot(other["world_normal"], tuple(x-y for x, y in zip(probe, vertices[0])))) > .05:
                continue
            if all(dot(cross(tuple(y-x for x, y in zip(c, d)), tuple(y-x for x, y in zip(c, probe))), other["world_normal"]) >= -1e-5
                   for c, d in zip(vertices, vertices[1:]+vertices[:1])):
                shared = True
                break
        result.append(not shared)
    return result


def build(patch, step, sample, boundaries):
    """Tessellate one native convex face and add shallow original relief (cm)."""
    border = patch["outline"]
    low = [min(p[i] for p in border) for i in range(2)]
    high = [max(p[i] for p in border) for i in range(2)]
    data = dict(vertices=[], triangles=[], uvs=[], colors=[])
    shared = {}
    normal, u, v = patch["normal"], patch["u"], patch["v"]
    role = patch["role"]
    direction = rotate(u, patch["rotation"])
    def mapping(point):
        if role == "wall":
            return (dot(point,direction)/750, -point[2]/280)
        repeat = 300 if role == "floor" else 450
        # The descending vault includes upright returns. Projecting them onto
        # XY collapses a texture axis and stretches both the colour and relief.
        if role == "crown" and abs(patch["world_normal"][2]) < .01:
            return (dot(point,direction)/repeat, -point[2]/repeat)
        return (point[0]/repeat, -point[1]/repeat)
    # Keep interpolation continuous, but avoid large UV magnitudes in the GPU's
    # half-precision buffer. Whole repeats preserve phase across adjacent owners.
    phase = tuple(math.floor(value) for value in mapping(patch["world"]((0,0,0))))
    for ix in range(math.floor(low[0]/step), math.ceil(high[0]/step)):
        for iy in range(math.floor(low[1]/step), math.ceil(high[1]/step)):
            x, y = ix*step, iy*step
            cut = clip([(x,y),(x+step,y),(x+step,y+step),(x,y+step)], border)
            cut = [p for i, p in enumerate(cut) if math.dist(p, cut[i-1]) > 1e-6]
            if len(cut) < 3 or area(cut) < 1e-6:
                continue
            indices = []
            for a, b in cut:
                local = tuple(normal[i]*patch["distance"]*100 + u[i]*a + v[i]*b for i in range(3))
                world = patch["world"](tuple(c/100 for c in local))
                uv = mapping(world)
                stone = sample(role, *uv)
                margin = 1.
                for index, (c, d) in enumerate(zip(border, border[1:]+border[:1])):
                    if boundaries[index]:
                        distance = ((d[0]-c[0])*(b-c[1])-(d[1]-c[1])*(a-c[0]))/math.dist(c,d)
                        margin = min(margin, max(0., min(1., distance/20)))
                margin = margin*margin*(3-2*margin)
                bank = role == "floor" and normal[2] < .95 and not patch["ramp"]
                depth = .7 + margin*((1+11*stone) if bank else (.25+4.5*stone) if role == "floor" else (1.5+28.5*stone) if role == "crown" else (1.5+9*stone))
                # Walk relief is shallow; banks and crown stay inside the native volume.
                point = tuple(local[i] + normal[i]*depth for i in range(3))
                point = (point[0], -point[1], point[2])
                key = (round(a,6), round(b,6))
                if key not in shared:
                    shared[key] = len(data["vertices"])
                    data["vertices"].append(point)
                    data["uvs"].append(tuple(value-origin for value,origin in zip(uv,phase)))
                    data["colors"].append((stone, 0., 0., .4 if bank else 1. if role == "crown" else 0.))
                indices.append(shared[key])
            for index in range(1, len(indices)-1):
                # AC -> UE reflection supplies Unreal's clockwise inward faces.
                data["triangles"].extend((indices[0], indices[index], indices[index+1]))
    return data


def combine(parts):
    result = dict(vertices=[], triangles=[], uvs=[], colors=[])
    for part in parts:
        start = len(result["vertices"])
        result["triangles"].extend(i+start for i in part["triangles"])
        for key in ("vertices", "uvs", "colors"):
            result[key].extend(part[key])
    return result
