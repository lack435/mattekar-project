"""Fit the hive kit along galleries that share an asymmetric corner bank."""
import json
import math
import runpy
from pathlib import Path

from tools.world_art import audition_olthoi_room as surfaces
from tools.world_art import olthoi_entrance_fit as entrances, olthoi_floor_growth as growth
from tools.world_art import olthoi_patch_fit as fit, olthoi_single_mouth_gallery as gallery
from tools.world_art import olthoi_spine_fit as spine, olthoi_wide_room_profile as profile
from tools.world_art import olthoi_gallery_floors

PROFILE = Path(__file__).with_suffix(".json")
STEPPED_PROFILE = PROFILE.with_name("olthoi_stepped_gallery.json")
DESCENDING_PROFILE = PROFILE.with_name("olthoi_descending_gallery.json")


def dressed_gallery(profile_path):
    layout = json.loads(profile_path.read_bytes())
    dressing = json.loads((spine.SOURCE / "Sanctuary" / profile_path.name).read_bytes())
    return layout | dressing


def candidate(patches, finishes):
    return len(patches) == 12 and fit.WALL in finishes and any(
        finishes[slot] == fit.GROUND and abs(normal[0] + .457496) < .0001
        and abs(normal[1] - .457496) < .0001 and abs(normal[2] - .762493) < .0001
        for slot, normal, _, _ in patches)


def match(rows, seed, specifications):
    bank = next(row for row in rows if int(row["cell"], 0) == seed)
    frame = gallery.bank_frame(bank)
    specifications = [s for s in specifications if len(s["layout"]["cells"]) == len(rows)]
    if not specifications:
        return frame, None
    layout = gallery.layout(rows, frame)
    return frame, next((spec for spec in specifications if spec["layout"] == layout), None)


def shell_support(patches, frame):
    # Adjacent displaced facets can diverge at a ridge. Only fill ray misses
    # above the actual shell there; a real opening has no polygon underneath.
    support = spine.Surfaces()
    for patch in patches:
        if patch["role"] not in ("floor", "crown"):
            continue
        points = [frame.local((x, -y, z)) for x, y, z in patch["world_outline"]]
        triangles = [v for i in range(1, len(points)-1) for v in (0, i, i+1)]
        support.append(patch["cell"], patch["role"], dict(vertices=points, triangles=triangles))
    return support


def organ_seat(mesh, target):
    vertices = mesh["vertices"]
    index = min(range(len(vertices)), key=lambda i: math.dist(vertices[i], target))
    point = vertices[index]
    normal = (0., 0., 0.)
    indices = mesh["triangles"]
    for start in range(0, len(indices), 3):
        face = indices[start:start+3]
        if index in face:
            a, b, c = (vertices[i] for i in face)
            normal = spine.add(normal, fit.cross(spine.subtract(c, a), spine.subtract(b, a)))
    return point, spine.unit(normal)


def fit_wall_organs(owners, positions, mounts, preset):
    # A higher wall mount reveals the plates. Its smaller partner lights the
    # bank from the other end, where the neighboring corner is self-shadowed.
    cells = {positions[cell]: cell for cell, owner in owners.items() if "wall" in owner["groups"]}
    for mount in mounts:
        owner = owners[cells[tuple(mount["position"])]]
        for role, target, scale, power, reach, offset in (
            ("wall", mount["wall"], .88, 130., 805., 104.),
            ("floor", mount["bank"], .72, 88., 685., 32.),
        ):
            point, normal = organ_seat(owner["groups"][role][0], target)
            owner.setdefault("spine_lights", []).append(dict(
                point=point, normal=normal, kind=role, colour=preset["colour"],
                scale=scale, power=power, reach=reach, falloff=1.45, emitter_offset=offset))


def generate(rows, frame, specification):
    positions = {r["cell"]: tuple(profile.rounded(frame.local(spine.world_point(r, (0, 0, 0))))) for r in rows}
    donors = {tuple(item["position"]): item["group"] for item in specification["corners"]}
    crossing = tuple(specification.get("crossing", ()))
    # The four ramp cheeks in the descending gallery use the tunnel's soffit
    # finish on a vertical wall. Only reinterpret them inside its matched layout.
    cheeks = {tuple(p) for p in specification.get("ramp_cheeks", ())}
    rows = [dict(r, room=True, surfaces=[hex(fit.WALL) if int(s, 0) == 0x08000111 else s
                                        for s in r["surfaces"]])
            if positions[r["cell"]] in cheeks else r for r in rows]
    slopes = {r["cell"] for r in rows if not r["room"] and any(
        finish == 0x08000112 and .8 < normal[2] < .9 for finish, normal, _, _ in r["faces"])}
    selected = [r for r in rows if (r["room"] and positions[r["cell"]] != crossing) or r["cell"] in slopes]
    # The sloping arm has the same hive cross-section as the straight tunnel.
    # Fit both halves of its side walls as well as the slanted floor and vault.
    fit_rows = [dict(r, surfaces=[{0x08000110: hex(fit.WALL), 0x08000111: hex(fit.ROOF)}.get(int(s, 0), s)
                                  for s in r["surfaces"]]) if r["cell"] in slopes else r for r in rows]
    owners = surfaces.fit_surfaces(fit_rows, selected, slopes)
    for cell, owner in owners.items():
        owner["reuse_group"] = donors.get(positions[cell])
        owner["central_roof"] = list(positions[cell]) in specification.get("central_gills", ())
    # The two trunk ends follow the original threshold; side branches seat in
    # the open bays around the independently owned crossing.
    routes = dict(specification["spines"])
    routes["light_preset"] = json.loads((spine.SOURCE / "network.json").read_bytes())["light_preset"]
    # Sample heights above the lowest room floor. A bank at the upper landing
    # can be several storeys above the hall, with its own continuous sloped roof.
    bottom = min(r["position"][2] * 100 for r in selected if r["room"]
                 and any(face[0] == fit.GROUND for face in r["faces"]))
    frame = spine.Frame((*frame.origin[:2], bottom), frame.x[:2], (1000., 1000.))
    # The strand centers stop on our side of the crossing. Their outer rings
    # can sample its original floor where they meet its three existing strands.
    patches = fit.describe([r for r in rows if r["room"]])
    owners = spine.generate(owners, rows, routes, runpy.run_path(str(spine.SOURCE / "section.py")),
                            frame=frame, fallback=shell_support(patches, frame))
    fit_wall_organs(owners, positions, specification["wall_organs"], routes["light_preset"])
    for bay in specification["growth_bays"]:
        growth_frame = spine.Frame(frame.world((*bay["center"], 0.)), frame.x[:2], bay["half"])
        growth.fit_to_floor(owners, growth_frame, fallback=shell_support(patches, growth_frame))
    if specification.get("crossing_mound"):
        olthoi_gallery_floors.mound(owners, frame)
    owners = entrances.extend(owners, rows, slopes=slopes)
    bank_seats = {tuple(c['position']):c['gel_seat'] for c in specification['corners'] if 'gel_seat' in c}
    for cell, owner in owners.items():
        owner['sanctuary_canopy'] = True
        if positions[cell] in bank_seats:
            owner['bank_gel_seat'] = bank_seats[positions[cell]]
    return owners
