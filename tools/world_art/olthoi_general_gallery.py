"""Fit remaining multi-bay chambers from their installed hive surfaces and openings."""
from tools.world_art import audition_olthoi_room as fitter, olthoi_patch_fit as fit


def drawn_finishes(patches, surfaces):
    return frozenset(surfaces[slot] for slot, *_ in patches)


def spans_floor(positions):
    """Three non-collinear floor bays distinguish a chamber from a passage."""
    if len(positions) < 3:
        return False
    origin, second, *others = sorted(positions)
    dx, dy = (b-a for a, b in zip(origin, second))
    return any(abs(dx*(y-origin[1])-dy*(x-origin[0])) > 1. for x, y in others)


def chambers(data):
    blocks, bindings, boxes, patches, adjacency = data
    profiles = {}
    for cells in blocks.values():
        eligible = {}
        for cell in cells:
            shape, surfaces = bindings[cell]
            key = shape, tuple(surfaces)
            if key not in profiles:
                finishes = drawn_finishes(patches.get(shape, ()), surfaces)
                profiles[key] = finishes if finishes.issubset(fit.FINISHES) else None
            if profiles[key]:
                eligible[cell] = profiles[key]
        # A wide reciprocal opening also joins an upper vault to its floor bay.
        links = {}
        for cell in eligible:
            openings = boxes[cells[cell]["shape"]]
            links[cell] = {other for polygon, other in adjacency.get(cell, ()) if other in eligible
                           and (box := openings.get(polygon))
                           and max(box[1][i]-box[0][i] for i in (0, 1)) >= 9.5}
        remaining = set(eligible)
        while remaining:
            # The lowest cell seeds each room, so rooms come out in a fixed order.
            seed = min(remaining)
            remaining.remove(seed)
            room = [seed]
            for cell in room:
                for other in links[cell] & remaining:
                    if cell in links[other]:
                        room.append(other)
                        remaining.remove(other)
            floors = {tuple(round(x, 2) for x in cells[cell]["position"][:2]) for cell in room
                      if fit.GROUND in eligible[cell]}
            if spans_floor(floors) and set().union(*(eligible[cell] for cell in room)) == fit.FINISHES.keys():
                yield sorted(room)


def fitted_owner(patches, borders, sample):
    groups = {}
    for role in fit.FINISHES.values():
        faces = [(p, edges) for p, edges in zip(patches, borders) if p["role"] == role]
        if faces:
            groups[role] = [fit.combine([fit.build(p, step, sample, edges) for p, edges in faces])
                            for step in (50., 80., 125., 200.)]
    result = dict(groups=groups, gallery_fallback=True)
    # Use the broadest upright plate as a seat for an existing lilac organ.
    # All coordinates belong to this shell, so walls can face any direction.
    walls = [p for p in patches if p["role"] == "wall" and abs(p["world_normal"][2]) < .25
             and fit.area(p["outline"]) >= 40000.]
    if walls:
        wall = max(walls, key=lambda p: fit.area(p["outline"]))
        outline = wall["outline"]
        a, b = (sum(v[i] for v in outline)/len(outline) for i in (0, 1))
        normal = wall["normal"]
        point = [normal[i]*(100*wall["distance"]+6.) + a*wall["u"][i] + b*wall["v"][i] for i in range(3)]
        result["spine_lights"] = [dict(point=(point[0], -point[1], point[2]), normal=(normal[0], -normal[1], normal[2]),
                                      colour=(.56, .37, .67), scale=.88, power=130., reach=805.,
                                      falloff=1.45, emitter_offset=104.)]
    return result


def add_rooms(data, cells, records, body, groups, pack):
    blocks, bindings, _, outlines, portals = data
    samples = None
    shared = {}
    for room in chambers(data):
        # A bespoke layout can deliberately leave some bays to the runtime kit.
        if any(str(cell) in cells for cell in room):
            continue
        patches = {}
        for cell in room:
            shape, surfaces = bindings[cell]
            row = dict(blocks[cell >> 16][cell], cell=cell, surfaces=[hex(s) for s in surfaces], patches=outlines[shape])
            patches[cell] = fit.describe([row])
        for cell in room:
            pose = blocks[cell >> 16][cell]
            shape, surfaces = bindings[cell]
            local = patches[cell]
            near = list(local)
            for other in sorted({other for _, other in portals.get(cell, ()) if other != cell}):
                near.extend(patches.get(other, ()))
            borders = tuple(tuple(fit.exposed_edges(p, near)) for p in local)
            key = (shape, tuple(surfaces[p[0]] for p in outlines[shape]), tuple(pose["position"]), tuple(pose["rotation"]), borders)
            if key not in shared:
                if samples is None:
                    samples = fitter.height_sampler()
                shared[key] = len(records)
                records.append(pack(fitted_owner(local, borders, samples), groups, body))
            cells[str(cell)] = dict(pose, record=shared[key], surfaces=surfaces,
                                    neighbors=sorted(other & 65535 for _, other in portals.get(cell, ())))
