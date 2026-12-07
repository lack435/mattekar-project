"""Seat original floor growth on the matched room's generated floor, in each surface owner's frame."""
import json
import math

from tools.world_art import olthoi_spine_fit as spine


def lip_clearance(outline):
    """Refit the inward tips from the opposite opening, leaving outer roots fixed."""
    planes = []
    for a, b in zip(outline, outline[1:] + outline[:1]):
        nx, ny = b[1]-a[1], a[0]-b[0]
        offset = nx*a[0] + ny*a[1]
        planes.append((nx/offset, ny/offset))
    anchor = 1.5 * max(math.hypot(*p[:2]) for p in outline)

    def seat(x, y):
        radius = math.hypot(x, y)
        if radius >= anchor or radius == 0:
            return x, y
        # Both convex openings surround the room centre. Intersect the ray
        # with each lip to find how much farther this side extends.
        dots = [(nx*x+ny*y)/radius for nx,ny in planes]
        old_edge, new_edge = -1/min(dots), 1/max(dots)
        t = min(1., max(0., (anchor-radius)/(anchor-old_edge)))
        factor = 1 + max(0., new_edge-old_edge)*t*t*(3-2*t)/radius
        return x*factor, y*factor
    return seat


def fit_level(level, floor, frame, owners, scale, clearance=None):
    points = []
    for x, y, above, *_ in level["points"]:
        x *= scale[0]
        y *= scale[1]
        if clearance:
            x, y = clearance(x, y)
        hit = floor.sample("floor", x, y)
        if not hit:
            raise ValueError(f"Olthoi growth has no floor at ({x:.2f}, {y:.2f})")
        points.append(((x, y, hit[0][2] + above), hit[2]))

    parts = {}
    indices = level["indices"]
    for offset in range(0, len(indices), 3):
        face = indices[offset:offset+3]
        a, b, c = (points[k] for k in face)
        owner = a[1]
        if b[1] != owner or c[1] != owner:
            x, y = (sum(point[0][axis] for point in (a,b,c))/3 for axis in (0,1))
            middle = floor.sample("floor", x, y)
            if not middle:
                raise ValueError("Olthoi growth crosses an unsupported floor opening")
            owner = middle[2]
        if owner not in parts:
            parts[owner] = spine.empty(), {}
        mesh, remap = parts[owner]
        for k in face:
            if k not in remap:
                remap[k] = len(mesh["vertices"])
                mesh["vertices"].append(frame.owner_point(owners[owner], points[k][0]))
                field = level["points"][k]
                mesh["uvs"].append(field[3:5])
                mesh["colors"].append(field[5:9])
            mesh["triangles"].append(remap[k])
    return {owner: mesh for owner, (mesh, _) in parts.items()}


def fit(owners, rows):
    frame = spine.room_frame(rows)
    from tools.world_art import olthoi_ramp_spine_fit as ramp
    clearance = None
    if selected := ramp.context(rows):
        slope, _, outlet = selected
        a, tip, b, forward = ramp.ledge(slope, outlet, frame)
        if forward[0] < 0:
            end = ramp.tail_end(slope, b, tip, frame)
            clearance = lip_clearance([a, tip, b, end])
    fit_to_floor(owners, frame, clearance)


def fit_to_floor(owners, frame, clearance=None, *, fallback=None):
    floor = spine.Surfaces(fallback)
    for owner, record in owners.items():
        if levels := record["groups"].get("floor"):
            floor.append(owner,"floor",levels[0],lambda p,r=record:frame.local(spine.world_point(r,p)))
    with (spine.SOURCE/"floor_growth.json").open(encoding="ascii") as stream:
        template = json.load(stream)
    scale = tuple(half/template["half_cm"] for half in frame.half)
    for finish, levels in template["groups"].items():
        fitted = [fit_level(level, floor, frame, owners, scale, clearance) for level in levels]
        for owner in fitted[0]:
            # An isolated sliver on a cell boundary can collapse out of the coarsest level.
            meshes = [fitted[0][owner]]
            for lower in fitted[1:]:
                meshes.append(lower.get(owner, meshes[-1]))
            owners[owner].setdefault("growth", {})["growth_"+finish] = meshes
