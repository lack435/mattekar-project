"""Seat the Vault's floor growth at the timber feet and pit lips of a matched hall."""
import json
import runpy

from tools.world_art import olthoi_spine_fit as spine

# Kind, landing grid key (metres), root offset (cm), local X and Y axes,
# size, and the adjoining landing where a long branch continues.
# The first four placements are the approved two-cell landing.
PLACEMENTS = (
    ("rim", (10, 20), (-90, 500), (1, 0), (0, 1), 1., None),
    ("fork", (0, 20), (210, -500), (1, 0), (0, 1), 1., (10, 20)),
    ("sweep", (10, 20), (500, -187), (1, 0), (0, 1), 1., None),
    ("edge", (0, 20), (155, 500), (1, 0), (0, 1), 1., (10, 20)),
    ("sweep", (0, 0), (500, -187), (1, 0), (0, 1), .75, None),
    ("sweep", (20, 0), (-500, 187), (-1, 0), (0, -1), .84, None),
    ("sweep", (30, 20), (187, 500), (0, 1), (-1, 0), .78, None),
    ("fork", (30, 40), (-210, -500), (1, 0), (0, 1), .65, None),
    ("fork", (40, 0), (-500, 210), (0, 1), (1, 0), .92, (40, 10)),
)


def cut(face, axis, boundary, direction):
    """Clip one triangle to a cell half-plane, interpolating UVs at the seam."""
    result = []
    previous = face[-1]
    for current in face:
        a = direction * (previous[axis] - boundary)
        b = direction * (current[axis] - boundary)
        if a * b < 0:
            t = a/(a-b)
            result.append(tuple(v+(w-v)*t for v, w in zip(previous, current)))
        if b >= 0:
            result.append(current)
        previous = current
    return result


def append(mesh, vertices, triangles, plane, frame, owner, colour, mirrored):
    indices = {}
    for off in range(0, len(triangles), 3):
        face = [vertices[i] for i in triangles[off:off+3]]
        if plane:
            face = cut(face, *plane)
        if len(face) < 3:
            continue
        corners = []
        for vertex in face:
            key = tuple(round(v, 8) for v in vertex)
            if key not in indices:
                indices[key] = len(mesh["vertices"])
                mesh["vertices"].append(frame.owner_point(owner, vertex[:3]))
                mesh["uvs"].append(vertex[3:])
                mesh["colors"].append(colour)
            corners.append(indices[key])
        for i in range(1, len(corners)-1):
            b, c = corners[i:i+2]
            if len({corners[0], b, c}) == 3:
                mesh["triangles"].extend((corners[0], c, b) if mirrored else (corners[0], b, c))


def dress(source, owners, grid, axes, curve):
    guides = json.loads((source/"platform_fans.json").read_bytes())
    surface = runpy.run_path(str(source/"platform_fan.py"))["surface"]
    origin = spine.world_point(owners[grid[0, 0, 0]], (0., 0., 0.))
    frame = spine.Frame(origin, axes[0], (1., 1.))
    donors = {}
    for kind, cell, offset, x_axis, y_axis, scale, neighbor in PLACEMENTS:
        origin_x, origin_y = (100*v+d for v, d in zip(cell, offset))
        targets = [(cell, None)]
        if neighbor:
            axis = 0 if cell[0] != neighbor[0] else 1
            boundary = 50*(cell[axis]+neighbor[axis])
            direction = 1 if neighbor[axis] > cell[axis] else -1
            targets = [(cell, (axis, boundary, -direction)), (neighbor, (axis, boundary, direction))]
        mirrored = x_axis[0]*y_axis[1]-x_axis[1]*y_axis[0] < 0
        for index, blade in enumerate(guides[kind]):
            for stripe in ([False, True] if blade["stripe"] else [False]):
                name = "platform_stripe" if stripe else "platform_chitin"
                for lod in range(4):
                    key = kind, index, stripe, lod
                    if key not in donors:
                        donors[key] = surface(blade, kind, curve, stripe, lod)
                    donor = donors[key]
                    vertices = [(origin_x+scale*(x*x_axis[0]+y*y_axis[0]),
                                 origin_y+scale*(x*x_axis[1]+y*y_axis[1]), scale*z, *uv)
                                for (x, y, z), uv in zip(donor["vertices"], donor["uvs"])]
                    for xy, plane in targets:
                        owner = owners[grid[*xy, 0]]
                        if name not in owner["groups"]:
                            owner["groups"][name] = [spine.empty() for _ in range(4)]
                        append(owner["groups"][name][lod], vertices, donor["triangles"], plane, frame,
                               owner, donor["colors"][0], mirrored)
