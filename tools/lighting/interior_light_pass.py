#!/usr/bin/env python3
"""Generate the first lighting pass for every building interior (#3091).

Room geometry is retail's: remastering replaces a building's surfaces and props, never its EnvCell
shapes. So a pass written per cell shape lights every building that uses the shape, remastered or
not. This writes, for every building family (EnvCell environment) that has no hand-authored slots:

  * rooms -- the family's cells joined across wall openings on one floor level (stairs and floor
    openings part levels), from the cell portals (datpipe export-building-cells);
  * each room's light slots, by tools/lighting/interior_light_recipe.json: a minimum from its floor
    area; wall lights on the wall spans its furniture leaves free in every copy, away from doors and
    windows; above grade a hanging lantern for a medium room and one chandelier for a large room
    with a ceiling; below grade or in a natural (cavern) room the torch kit only, at half the count.
    A tall room adds a tier of wall lights up its walls for every recipe tiers.spacing_cm of height.
    The wall lights are the slots a gloomy copy lights (interior_light_moods_v1.json). A copy whose
    furniture blocks a wall slot it needs gets a fallback slot, ranked last, on a wall it leaves clear;
  * generated mood entries: every copy the server populates with creatures and no NPCs is gloomy.

It keeps hand-authored prefabs and hand mood entries, and rewrites only what it generated. Every
copy of every room is then resolved offline as the runtime would, in its mood, and the report
(ue/Saved/InteriorLightPass/report.json and .md) lists the rooms that stay short.

Inputs: the runtime exports (ue/Content/AcAssets), the cell portals and model bounds (datpipe, run
on demand; needs the player's DATs: --dat, AC_DAT_DIR, default <repo>/dat), and with --art-lab the
ACE extract of what the server places in buildings.

    py tools\\lighting\\interior_light_pass.py --art-lab <art-lab checkout>
"""
from __future__ import annotations

import argparse
import collections
import json
import math
import os
import sys
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from ue.Tools.manifest_io import write_json_atomic  # noqa: E402
from tools.lighting import building_cells  # noqa: E402
from tools.lighting import interior_light_moods as moods  # noqa: E402
from tools.lighting import prefab_light_inventory as inventory  # noqa: E402
from tools.lighting import prefab_light_slots as slots  # noqa: E402
from tools.lighting import prefab_markup as markup  # noqa: E402
# Re-exported: callers and tests read these off interior_light_pass.
from tools.lighting.interior_light_rooms import (  # noqa: E402,F401
    CEILING_MAX_NZ, Copy, DOORWAY_MAX_CM, HEADROOM_FLOOR_CM, LEDGE_MIN_NZ, LIT_CHAMBER_SHARE, ROOF_MIN_ABS_NZ,
    ROOF_MIN_NZ, Room,
    SHELL_FRAME_M, SKY_SAMPLE_CM, TERRAIN_CELL_M, Terrain, _clear_share, _height_at, _kit_flame,
    _main_floor, _triangle_contains, below_grade, ceiling_above, chambers, floor_samples, group_rooms,
    headroom_share, holders, in_cells, kit_lights, landblock_point, lit_share, load_copies, measure_room, natural,
    open_above, read_cells, room_items, room_openings, server_lights, shell_underside, shells_of,
    sky_share,
)
from tools.lighting.interior_light_writers import (  # noqa: E402,F401
    _json_string, _normalized_yaw, _number, _slot_line, _vector, write_moods, write_table,
)

REPO = Path(__file__).resolve().parents[2]
RECIPE = Path(__file__).with_name("interior_light_recipe.json")
RECIPE_SCHEMA = "mattekar.interior-light-recipe.v1"
TILESETS = REPO / "tools" / "music" / "interior_tilesets.json"
DEFAULT_OUT = REPO / "ue" / "Saved" / "InteriorLightPass"


# --- slots -----------------------------------------------------------------------------------------

def _half_up(value: float) -> int:
    return int(math.floor(value + 0.5))


def wall_stations(room: Room, openings: list, walls: dict) -> list[dict]:
    """Every spot along the room's standing walls a wall light may take, clear of the wall's ends and
    of openings."""
    result = []
    for wall in room.walls:
        (fx, fy), (tx, ty), (nx, ny) = wall["from"], wall["to"], wall["normal"]
        length = math.dist((fx, fy), (tx, ty))
        if not length:
            continue
        ux, uy = (tx - fx) / length, (ty - fy) / length
        along = walls["end_clearance_cm"]
        while along <= length - walls["end_clearance_cm"]:
            x, y = fx + ux * along, fy + uy * along
            if not any(math.dist((x, y), (ox, oy)) <= half + walls["opening_clearance_cm"] for ox, oy, half in openings):
                result.append({"x": x, "y": y, "normal": (nx, ny), "top": wall["z"][1]})
            along += walls["station_cm"]
    return result


# How far into the room the mount ray starts (a wall may lean in by a metre at a mount's height),
# and how far behind the station it may find the wall.
MOUNT_RAY_CM = (200.0, 120.0)
# A face leaning more than 30 degrees off vertical is a slope, not a wall: no light mounts on it or
# is backed by it (a cave's rock leans at most MAX_LEAN_DEGREES).
MOUNT_MAX_NZ = 0.5
# A wall light keeps this much open space under its kit over every ledge (Room.ledges): it never
# hangs over a slope, a ramp or a step (#3117).
LEDGE_CLEAR_CM = 60.0


def _wall_face(normal, nx: float, ny: float) -> bool:
    """Whether a face is a wall facing along (nx, ny)."""
    return normal[0] * nx + normal[1] * ny > 0.5 and abs(normal[2]) <= MOUNT_MAX_NZ


def _ray_hits(origin, direction, points) -> float | None:
    """The distance along a ray to a triangle (Moller-Trumbore), or None."""
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = points
    e1, e2 = (bx - ax, by - ay, bz - az), (cx - ax, cy - ay, cz - az)
    dx, dy, dz = direction
    p = (dy * e2[2] - dz * e2[1], dz * e2[0] - dx * e2[2], dx * e2[1] - dy * e2[0])
    det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2]
    if abs(det) < 1e-9:
        return None
    t_vec = (origin[0] - ax, origin[1] - ay, origin[2] - az)
    u = (t_vec[0] * p[0] + t_vec[1] * p[1] + t_vec[2] * p[2]) / det
    q = (t_vec[1] * e1[2] - t_vec[2] * e1[1], t_vec[2] * e1[0] - t_vec[0] * e1[2], t_vec[0] * e1[1] - t_vec[1] * e1[0])
    v = (dx * q[0] + dy * q[1] + dz * q[2]) / det
    if u < 0 or v < 0 or u + v > 1:
        return None
    distance = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det
    return distance if distance >= 0 else None


def wall_slot(room: Room, station: dict, kit: dict, height_cm: float | None = None) -> dict:
    """A wall light at a station: off the wall by the kit's bracket, facing out (as the slot editor
    mounts one), at the kit's height under the wall's top. A station lies on the wall's foot, so the
    mount finds the wall where it actually is at the mount height (a wall that leans in, or a tower's
    battered wall, stands elsewhere there): a ray from inside the room back along the normal."""
    nx, ny = station["normal"]
    z = min(room.floor_z + (kit["height_cm"] if height_cm is None else height_cm), station["top"] - 30.0)
    x, y = station["x"], station["y"]
    inside, behind = MOUNT_RAY_CM
    origin = (x + nx * inside, y + ny * inside, z)
    hits = [distance for points, normal in room.faces if _wall_face(normal, nx, ny)
            for distance in [_ray_hits(origin, (-nx, -ny, 0.0), points)] if distance is not None and distance <= inside + behind]
    if hits:
        # Of the faces the ray meets, the wall is the one nearest the station's foot line.
        distance = min(hits, key=lambda hit: abs(hit - inside))
        x, y = origin[0] - nx * distance, origin[1] - ny * distance
    rock = kit["kind"] == "wall_torch" and room.rock
    off = kit["off_wall_cm"] + (ROCK_STANDOFF_CM if rock else 0.0)
    slot = {"kind": kit["kind"], "location": [x + nx * off, y + ny * off, z],
            "yaw": round(math.degrees(math.atan2(ny, nx)) - 90.0)}
    if kit["kind"] == "fixture":
        slot["setup"] = kit["setup"]
    if "fixing" in kit:
        slot["fixing"] = kit["fixing"]
    if rock:
        slot["rock"] = True
    return slot


# A wall light's clearance pulled in this far, so the wall it mounts on (and a neighbour it only
# grazes) does not count as cutting it.
FIT_MARGIN_CM = 5.0


def _triangle_hits_box(points, low, high) -> bool:
    """Whether a triangle meets an axis-aligned box: the separating-axis test (box faces, the
    triangle's plane, and the nine edge cross products)."""
    centre = [(low[i] + high[i]) / 2 for i in range(3)]
    half = [(high[i] - low[i]) / 2 for i in range(3)]
    v = [[p[i] - centre[i] for i in range(3)] for p in points]
    for i in range(3):
        if min(p[i] for p in v) > half[i] or max(p[i] for p in v) < -half[i]:
            return False
    edges = [[v[(k + 1) % 3][i] - v[k][i] for i in range(3)] for k in range(3)]

    def separated(axis) -> bool:
        if not any(abs(a) > 1e-9 for a in axis):
            return False
        projections = [sum(p[i] * axis[i] for i in range(3)) for p in v]
        radius = sum(half[i] * abs(axis[i]) for i in range(3))
        return min(projections) > radius or max(projections) < -radius

    for edge in edges:
        for unit in ((1, 0, 0), (0, 1, 0), (0, 0, 1)):
            axis = (unit[1] * edge[2] - unit[2] * edge[1], unit[2] * edge[0] - unit[0] * edge[2],
                    unit[0] * edge[1] - unit[1] * edge[0])
            if separated(axis):
                return False
    a, b = edges[0], edges[1]
    normal = (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    return not separated(normal)


def fits(room: Room, slot: dict, hang_cm: float | None = None) -> bool:
    """Whether a light's kit fits in the room: its clearance (the space the kit needs, in its own
    frame) meets none of the room's faces, and it stays under the building's roof. A station on a
    gable wall near a sloped roof, or tucked into a corner, would bury the kit in the geometry; a
    cell wall standing taller than the roof drawn over it would put the kit on the shingles. A
    hanging light (hang_cm below the ceiling it hangs from) is checked up to that ceiling, which it
    is meant to touch."""
    parsed = slots.parse_slot({"id": "fit", **slot})
    low = tuple(value + FIT_MARGIN_CM for value in parsed.clearance[0])
    high = tuple(value - FIT_MARGIN_CM for value in parsed.clearance[1])
    if hang_cm is not None:
        high = (high[0], high[1], min(high[2], hang_cm - FIT_MARGIN_CM))
    # A kit wholly above a roof plane meets none of its faces either, so the roof is tested against
    # the clearance box run down to the floor: any roof under any part of the kit's footprint,
    # higher than the floor yet lower than the kit's top, means it stands (partly) outside.
    to_floor = (low[0], low[1], min(low[2], room.floor_z + HEADROOM_FLOOR_CM - parsed.location[2]))
    for faces, box_low in ((room.faces, low), (room.roofs, to_floor)):
        for points, normal in faces:
            local = [slots.rotate_yaw((p[0] - parsed.location[0], p[1] - parsed.location[1], p[2] - parsed.location[2]),
                                      -parsed.yaw) for p in points]
            if parsed.rock and faces is room.faces and _host_rock(local, slots.rotate_yaw(normal, -parsed.yaw)):
                continue
            if _triangle_hits_box(local, box_low, high):
                return False
    return True


# A torch held from rock (a slot's rock flag, in a recipe cave; wall decor's torch_rock) has no
# backplate. It stands ROCK_STANDOFF_CM off the stone so an overhang clears its flame, and its arm
# reaches ROCK_ARM_BEHIND_CM behind the mount, into the rock. So the rock it hangs on does not cut its
# clearance as a building's wall would: a face facing within HOST_FACING_DEGREES of the torch and
# leaning by at most MAX_LEAN_DEGREES, whose plane the arm reaches by ROCK_GRIP_CM or more, and which
# leaves the whole visible torch (TORCH_ENVELOPE_CM) ROCK_CLEAR_CM on the room side.
ROCK_STANDOFF_CM = 12.0
ROCK_ARM_BEHIND_CM = 20.0
ROCK_GRIP_CM = 3.0
HOST_FACING_DEGREES = 30.0
MAX_LEAN_DEGREES = 20.0
ROCK_CLEAR_CM = 1.0
# The visible torch in its own frame, as discs (height, radius) about its axis at y 21: wood, twine and
# rings 5 cm from 8 to 51 cm, and the flame 7.5 cm from 46 to its tip at 85 cm (the flame shader's
# widest reach: body, bend and tongue, ue/Tools/wall_decor_flame.py). A plane clears a solid between two
# discs when it clears both.
TORCH_AXIS_Y_CM = 21.0
TORCH_ENVELOPE_CM = ((8.0, 5.0), (51.0, 5.0), (46.0, 7.5), (85.0, 7.5))


def _host_rock(local_points, local_normal) -> bool:
    """Whether a face (in the torch's frame: +Y out of the wall, origin at the mount, normal into the
    room) is the rock a torch held from rock hangs on."""
    nx, ny, nz = local_normal
    across = math.hypot(nx, ny)
    if not across or ny < across * math.cos(math.radians(HOST_FACING_DEGREES)):
        return False
    if math.degrees(math.atan2(abs(nz), across)) > MAX_LEAN_DEGREES:
        return False
    offset = nx * local_points[0][0] + ny * local_points[0][1] + nz * local_points[0][2]
    if offset < ROCK_GRIP_CM - ROCK_ARM_BEHIND_CM:
        return False
    light = slots.WALL_TORCH_FLAME_CM
    if nx * light[0] + ny * light[1] + nz * light[2] - offset < ROCK_CLEAR_CM:
        return False
    # A disc's nearest point to the plane lies radius * across nearer than its centre.
    return all(ny * TORCH_AXIS_Y_CM + nz * z - offset - radius * across >= ROCK_CLEAR_CM for z, radius in TORCH_ENVELOPE_CM)


# A wall light is mounted only where the wall backs it (#3279). The mount ray (wall_slot) finds the
# wall at the mount height only, and empty space cuts no clearance, so a station under an opening or a
# shorter stretch of wall would otherwise hang its light in the air. Probed behind the light, the wall
# must lie (distances behind the mount, cm; negative is toward the room):
#   plated torch -- at its plate's bottom, middle and top (PLATE_HEIGHTS_CM): no further toward the
#                   room than the plate's thickness plus PLATE_LEAN_TOWARD per cm of height (a wall
#                   leaning in by up to about 4 deg sinks the plate's top edge a few cm, as some
#                   retail walls do by 2.6 cm), and no further back than PLATE_GAP_CM plus
#                   PLATE_LEAN_AWAY per cm (a wall leaning away by up to about 8.5 deg, as the retail
#                   walls whose plate tops sit 5 to 7.5 cm off do);
#   wall lantern -- at its hook, within PLATE_GAP_CM of its bracket's length (off_wall_cm);
#   rock torch   -- at its arm, behind the mount and within the arm's reach with ROCK_GRIP_CM to spare.
PLATE_THICKNESS_CM = 2.0
PLATE_GAP_CM = 2.0
PLATE_LEAN_AWAY = 0.15
PLATE_LEAN_TOWARD = 0.07
PLATE_HEIGHTS_CM = (2.0, 21.5, 41.0)
ROCK_ARM_HEIGHT_CM = 14.0
BACK_PROBE_CM = 10.0


def backed(room: Room, slot: dict, kit: dict) -> bool:
    """Whether a wall holds the light: at each probe height, a wall face facing the light lies behind
    it within the kit's interval."""
    parsed = slots.parse_slot({"id": "backed", **slot})
    if parsed.rock:
        probes = [(ROCK_ARM_HEIGHT_CM, 0.0, ROCK_ARM_BEHIND_CM - ROCK_GRIP_CM)]
    elif kit["kind"] == "wall_torch":
        probes = [(height, -PLATE_THICKNESS_CM - height * PLATE_LEAN_TOWARD, PLATE_GAP_CM + height * PLATE_LEAN_AWAY)
                  for height in PLATE_HEIGHTS_CM]
    else:
        probes = [(0.0, kit["off_wall_cm"] - PLATE_GAP_CM, kit["off_wall_cm"] + PLATE_GAP_CM)]
    ox, oy, _ = slots.rotate_yaw((0.0, 1.0, 0.0), parsed.yaw)
    x, y, z = parsed.location
    for height, near, far in probes:
        origin = (x + ox * BACK_PROBE_CM, y + oy * BACK_PROBE_CM, z + height)
        hits = [distance - BACK_PROBE_CM for points, normal in room.faces if _wall_face(normal, ox, oy)
                for distance in [_ray_hits(origin, (-ox, -oy, 0.0), points)] if distance is not None]
        if not any(near <= hit <= far for hit in hits):
            return False
    return True


def clear_below(room: Room, slot: dict) -> bool:
    """Whether no ledge comes within LEDGE_CLEAR_CM under the light's kit (or into it)."""
    parsed = slots.parse_slot({"id": "below", **slot})
    low = tuple(value + FIT_MARGIN_CM for value in parsed.clearance[0])
    high = tuple(value - FIT_MARGIN_CM for value in parsed.clearance[1])
    below = (low[0], low[1], low[2] - LEDGE_CLEAR_CM)
    for points, _ in room.ledges:
        local = [slots.rotate_yaw((p[0] - parsed.location[0], p[1] - parsed.location[1], p[2] - parsed.location[2]),
                                  -parsed.yaw) for p in points]
        if _triangle_hits_box(local, below, high):
            return False
    return True


# How much higher than its height a wall light may mount to clear a ramp or a step under it.
RAISE_MAX_CM = 100.0


def mount(room: Room, station: dict, kit: dict, height_cm: float | None = None, lowest_cm: float | None = None) -> dict | None:
    """The kit's slot at a station, at its height (or height_cm) or, under a low sloped roof, as much
    lower (in 10 cm steps, down to the kit's min_height_cm, or lowest_cm) as it needs to fit and to
    have the wall behind it; failing that, over a ramp or a step (a height is measured from the main
    floor), as much higher as it needs, up to RAISE_MAX_CM; None if it never does."""
    height = kit["height_cm"] if height_cm is None else height_cm
    lowest = kit.get("min_height_cm", height) if lowest_cm is None else lowest_cm
    lower = [height - 10.0 * step for step in range(int((height - lowest) // 10.0) + 1)]
    # Higher only to clear a ledge: not to find a wall above an opening.
    over_ledge = not clear_below(room, wall_slot(room, station, kit, height))
    higher = [height + 10.0 * step for step in range(1, int(RAISE_MAX_CM // 10.0) + 1)] if over_ledge else []
    for candidate in lower + higher:
        slot = wall_slot(room, station, kit, candidate)
        if fits(room, slot) and backed(room, slot, kit) and clear_below(room, slot):
            return slot
    return None


def face_stations(room: Room) -> list[dict]:
    """The fallback for a room no standing wall serves (a stair cell, a narrow passage, a door on every
    wall): the middle of each near-vertical face, largest first, one per 50 cm."""
    result: list[dict] = []
    for points, normal in sorted(room.wall_triangles, key=lambda t: -markup._area_m2(t[0])):
        x, y = sum(p[0] for p in points) / 3, sum(p[1] for p in points) / 3
        length = math.hypot(normal[0], normal[1]) or 1.0
        if all(math.dist((x, y), (s["x"], s["y"])) >= 50.0 for s in result):
            result.append({"x": x, "y": y, "normal": (normal[0] / length, normal[1] / length),
                           "top": max(p[2] for p in points)})
    return result


def pick_spread(stations: list[dict], count: int, avoid: list[tuple], spacing: float) -> list[dict]:
    """Up to count stations, each as far as possible from those already taken (and from avoid), none
    closer than spacing to another."""
    chosen: list[dict] = []
    taken = list(avoid)
    pool = sorted(stations, key=lambda s: (round(s["x"], 1), round(s["y"], 1)))

    def gap(station):
        return min((math.dist((station["x"], station["y"]), p) for p in taken), default=math.inf)

    while pool and len(chosen) < count:
        best = max(pool, key=gap)
        if chosen and gap(best) < spacing:
            break
        chosen.append(best)
        taken.append((best["x"], best["y"]))
        pool.remove(best)
    return chosen


# How many floor points, nearest the room's centre first, a hanging light tries before giving up.
HANGING_CANDIDATES = 400


def hanging_light(room: Room, recipe: dict, heritage: dict, blocked_share, limit: float) -> dict | None:
    """One chandelier in a large room with a high enough ceiling, else a lantern in a medium one,
    hung as near the room's centre as it fits: an L-shaped hall's centre can fall under an arch,
    so the nearest point (on the main floor) whose ceiling suits the kit and whose space is clear
    takes it."""
    x0, y0 = room.centroid
    spots = sorted(floor_samples(room) | {room.centroid}, key=lambda p: (math.dist(p, (x0, y0)), p))[:HANGING_CANDIDATES]
    chandelier, lantern = heritage.get("chandelier"), heritage.get("lantern")
    kits = []
    if chandelier and room.area_m2 >= recipe["large_room_m2"]:
        kits.append(("chandelier", chandelier, lambda height: height >= chandelier["min_ceiling_cm"]))
    if lantern and room.area_m2 >= recipe["medium_room_m2"]:
        kits.append(("lantern", lantern, lambda height: lantern.get("min_ceiling_cm", 0) <= height <= lantern["max_ceiling_cm"]))
    for name, kit, suits in kits:
        for x, y in spots:
            ceiling = ceiling_above(room, x, y)
            if ceiling is None or not suits(ceiling - room.floor_z):
                continue
            slot = {"id": name, "kind": "fixture", "setup": kit["setup"], "priority": 1,
                    "location": [x, y, ceiling - kit["below_ceiling_cm"]], "yaw": 0}
            if "clearance" in kit:
                slot["clearance"] = kit["clearance"]
            if "fixing" in kit:
                slot["fixing"] = kit["fixing"]
            if fits(room, slot, kit["below_ceiling_cm"]) and blocked_share(slot) <= limit:
                return slot
    return None


def hand_lantern(room: Room, recipe: dict) -> dict | None:
    """The room's lantern the recipe places by hand (hand_lanterns), or None."""
    for entry in recipe.get("hand_lanterns", ()):
        if int(entry["shape"], 16) in room.shapes:
            return {"id": "lantern", "kind": "fixture", "priority": 1, **{key: value for key, value in entry.items() if key != "shape"}}
    return None


def hand_torches(room: Room, recipe: dict) -> list[dict]:
    """The room's wall torches the recipe places by hand (hand_torches), in its order."""
    return [{"kind": "wall_torch", **{key: value for key, value in entry.items() if key != "shape"}}
            for entry in recipe.get("hand_torches", ()) if int(entry["shape"], 16) in room.shapes]


def ceiling_height(room: Room) -> float:
    """How high the room's ceiling stands over its main floor, the median over the floor (a stair's
    underside or a low corner does not make a tower short); 0 when nothing roofs it."""
    heights = sorted(ceiling - room.floor_z for x, y in floor_samples(room)
                     for ceiling in [ceiling_above(room, x, y)] if ceiling is not None)
    return heights[len(heights) // 2] if heights else 0.0


def tier_slots(room: Room, stations: list[dict], kit: dict, count: int, recipe: dict, blocked_share,
               avoid: list[tuple], name: str) -> list[dict]:
    """Up to count wall lights, one per tier, each recipe tiers.spacing_cm over the one below it
    (the first that far over the kit's own height), spread around the room. A tier takes a station
    whose wall stands that high and holds the kit there, or as much as tiers.slack_cm lower."""
    tiers, limit = recipe["tiers"], recipe["walls"]["max_cover_share"]
    result, taken = [], list(avoid)
    for tier in range(1, count + 1):
        height = kit["height_cm"] + tier * tiers["spacing_cm"]
        lowest = height - tiers["slack_cm"]
        mounts = {}
        for index, station in enumerate(stations):
            if station["top"] - 30.0 < room.floor_z + lowest:
                continue
            slot = mount(room, station, kit, height, lowest)
            if slot and blocked_share(slot) <= limit:
                mounts[index] = slot
        chosen = pick_spread([dict(stations[index], index=index) for index in mounts], 1, taken, 0.0)
        if not chosen:
            break  # a tier with no wall to hold it: none above it either
        slot = mounts[chosen[0]["index"]]
        taken.append((slot["location"][0], slot["location"][1]))
        result.append({"id": f"tier-{tier}-{name}", **slot})
    return result


def tier_count(room: Room, recipe: dict, kit_height_cm: float) -> int:
    """How many light tiers a tall room adds over its ground lights: one per tiers.spacing_cm over a
    wall light's height that stays tiers.below_ceiling_cm under its ceiling."""
    tiers = recipe["tiers"]
    room_top = ceiling_height(room) - tiers["below_ceiling_cm"]
    return max(0, int((room_top - kit_height_cm) // tiers["spacing_cm"]))


def propose(room: Room, stations: list[dict], gloomy_room: bool, recipe: dict, blocked_share,
            lights: int | None = None, heritage: str | None = None) -> dict | None:
    """The room's slot table entry, or None when it gets no slots (too small, open to the sky, or no light fits).
    blocked_share(slot) is the share of the room's copies whose furniture blocks a slot there; a slot
    furniture blocks in more than walls.max_cover_share of them is not proposed. lights (a hand rule,
    room_lights) is the room's count in every copy, lived in or gloomy. heritage (heritage_of) picks
    the hanging and wall-lantern kits; none, or a gloomy room, lights torches only."""
    if room.area_m2 < recipe["minimum_floor_m2"] or room.ceiling_share < recipe["open_air_ceiling_share"]:
        return None
    limit = recipe["walls"]["max_cover_share"]
    standing_m2 = room.area_m2 * room.headroom_share
    base = min(max(1, _half_up(standing_m2 / recipe["density_m2_per_light"])), recipe["maximum_minimum"])
    gloomy = max(1, _half_up(base * recipe["gloom_factor"]))
    if lights is not None:
        base = gloomy = lights
    entry_slots: list[dict] = []
    for torch in recipe["legacy_torches"]:
        shape = int(torch["shape"], 16)
        if shape in room.shapes:
            entry_slots.append({"id": f"legacy-torch-{shape & 0xFFFF:04X}", "kind": "wall_torch", "priority": 0,
                                "location": torch["location"], "yaw": torch["yaw"], "required": True, "gloomy": True})
    kits = {} if gloomy_room or heritage is None else recipe["heritages"][heritage]
    centre = []
    if kits:
        hanging = hand_lantern(room, recipe) or hanging_light(room, recipe, kits, blocked_share, limit)
        if hanging:
            entry_slots.append(hanging)
            centre.append((hanging["location"][0], hanging["location"][1]))
    minimum = gloomy if gloomy_room else base
    spare, spacing = recipe["spare_wall_slots"], recipe["walls"]["min_spacing_cm"]
    avoid = centre or [room.centroid]
    lantern_kit, torch_kit = kits.get("wall_lantern"), recipe["torch"]

    def free(kit) -> dict[int, dict]:
        """Each station whose kit fits and that the copies' furniture rarely blocks, with its slot."""
        found = {}
        for index, station in enumerate(stations):
            slot = mount(room, station, kit)
            if slot and blocked_share(slot) <= limit:
                found[index] = slot
        return found

    def spread(mounts: dict[int, dict], count: int, avoid_points: list) -> list[dict]:
        """Up to count slots spread min_spacing_cm apart; when that holds fewer than the room's count
        (count less its spares), closer, down to one station apart (#3271)."""
        pool = [dict(stations[index], index=index) for index in mounts]
        chosen = pick_spread(pool, count, avoid_points, spacing)
        step, pitch = spacing, recipe["walls"]["station_cm"]
        while len(chosen) < count - spare and step > pitch:
            step = max(step / 2, pitch)
            chosen = pick_spread(pool, count - spare, avoid_points, step)
        return [mounts[station["index"]] for station in chosen]

    lanterns = []
    if lantern_kit:
        # A lived copy lights its heritage's wall lanterns.
        lanterns = spread(free(lantern_kit), max(minimum - len(centre), gloomy) + spare, avoid)
        for index, slot in enumerate(lanterns):
            entry_slots.append({"id": f"wall-{index + 1}", "priority": 2 + index, **slot})
    # A gloomy copy lights torches only, about half the count. With lanterns they rank after every
    # one, on walls the lanterns leave free where the room has them, so a lived copy reaches a torch
    # only when its lanterns are blocked. Without (no heritage kit, or below grade) the torches are
    # the room's lights, lived in or gloomy.
    wanted = gloomy + spare if lantern_kit else max(minimum - len(centre), gloomy) + spare
    torch_mounts = free(torch_kit)
    by_hand = hand_torches(room, recipe)
    torches = by_hand or spread(torch_mounts, wanted, avoid + [(s["location"][0], s["location"][1]) for s in lanterns])
    if not by_hand and len(torches) < wanted:
        torches = spread(torch_mounts, wanted, avoid)
    for index, slot in enumerate(torches):
        entry_slots.append({"id": f"torch-{index + 1}", "priority": 2 + len(lanterns) + index, **slot, "gloomy": True})
    if lights is None:
        # A tall room (a tower, a high hall) lights its height too: a tier of wall lights up the walls
        # every tiers.spacing_cm, on top of the count its floor asks for. Each tier ranks right after
        # the room's first ground light, in the kit its mood lights (#3640).
        count = tier_count(room, recipe, max(kit["height_cm"] for kit in (lantern_kit, torch_kit) if kit))
        # Around the room from the ground lights of the same mood, not stacked over them.
        under = {kind: avoid + [(s["location"][0], s["location"][1]) for s in entry_slots if (s["kind"] == "wall_torch") == kind]
                 for kind in (False, True)}
        tier_lanterns = tier_slots(room, stations, lantern_kit, count, recipe, blocked_share, under[False], "wall") if lantern_kit and count else []
        tier_torches = [{**slot, "gloomy": True}
                        for slot in tier_slots(room, stations, torch_kit, count, recipe, blocked_share, under[True], "torch")] if count else []
        if tier_lanterns or tier_torches:
            ground = [slot for slot in entry_slots if not slot.get("required")]
            first, rest = ground[:1], ground[1:]
            fixtures = [slot for slot in rest if slot["kind"] != "wall_torch"]
            wall_torches = [slot for slot in rest if slot["kind"] == "wall_torch"]
            # A lived copy lights its heritage's tier lanterns (its tier torches where none mounts); a
            # gloomy one, which lights only torches, its tier torches after its first.
            lived_tiers = tier_lanterns or tier_torches
            lead = 0
            if lived_tiers is tier_torches and first and first[0]["kind"] != "wall_torch":
                # The lived first light is a fixture a gloomy copy skips: its first torch ranks before the
                # tiers, so a gloomy copy keeps a light near the floor, and the lived count takes it too.
                lead = len(wall_torches[:1])
                ranked = first + wall_torches[:1] + tier_torches + fixtures + wall_torches[1:]
            elif lived_tiers is tier_torches:
                ranked = first + tier_torches + fixtures + wall_torches
            elif first and first[0]["kind"] == "wall_torch":
                ranked = first + tier_lanterns + fixtures + tier_torches + wall_torches
            else:
                ranked = first + tier_lanterns + fixtures + wall_torches[:1] + tier_torches + wall_torches[1:]
            for priority, slot in enumerate(ranked, start=1):
                slot["priority"] = priority
            entry_slots = [slot for slot in entry_slots if slot.get("required")] + ranked
            base += lead + len(lived_tiers)
            gloomy += len(tier_torches)
            minimum = gloomy if gloomy_room else base
    if not entry_slots:
        return None  # nowhere to mount a light: the report counts the room under rooms_no_mount
    entry = {"name": room.name, "cells": [f"0x{shape:08X}" for shape in room.shapes], "minimum": minimum,
             "slots": entry_slots}
    if not gloomy_room:
        entry["gloomy_minimum"] = gloomy
    return entry


# --- the pass --------------------------------------------------------------------------------------

# How often furniture blocks a slot is a share of the room's copies; a family with hundreds samples
# this many (the first, by place).
BLOCKING_SAMPLE_COPIES = 64


def taken_over(copy: Copy, contents: dict) -> bool:
    """The server populates the copy with creatures and no NPCs (#2917's occupancy)."""
    rows = [row for cell in copy.cells for row in contents.get(cell, ())]
    return any(row["occupant"] == "creature" for row in rows) and not any(row["occupant"] == "npc" for row in rows)


def to_slot_room(entry: dict) -> slots.Room:
    table = json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "pass", "rooms": [entry]}]})
    return slots.load_table(table)[0]


def wall_kit(slot: dict, recipe: dict, kits: dict) -> dict | None:
    """The kit a generated wall slot was mounted with (the torch, or the heritage's wall lantern); None
    for a hanging light or a required legacy torch, which no other spot stands in for."""
    if slot.get("required"):
        return None
    if slot["kind"] == "wall_torch":
        return recipe["torch"]
    lantern = kits.get("wall_lantern")
    return lantern if lantern and slot.get("setup") == lantern["setup"] else None


def stand_in(room: Room, stations: list[dict], slot: dict, kit: dict, blocking: list, lit=(),
             height_cm: float | None = None, lowest_cm: float | None = None) -> dict | None:
    """The kit's slot at a station where the kit fits and none of blocking (one copy's furniture) cuts
    its clearance: the one farthest from lit (the lights that copy already has, prefab-local), so the
    side of the building already lit does not take the stand-in too; with none lit, the one nearest the
    blocked slot. height_cm and lowest_cm mount it as mount does (a tier's height), never lower."""
    x, y = slot["location"][0], slot["location"][1]

    def rank(station):
        spot = (station["x"], station["y"], room.floor_z + (kit["height_cm"] if height_cm is None else height_cm))
        away = min((math.dist(spot, light) for light in lit), default=0.0)
        return (-round(away), math.dist((station["x"], station["y"]), (x, y)), round(station["x"], 1), round(station["y"], 1))

    for station in sorted(stations, key=rank):
        candidate = mount(room, station, kit, height_cm, lowest_cm)
        if candidate is None or (lowest_cm is not None and candidate["location"][2] < room.floor_z + lowest_cm):
            continue
        clearance = slots.parse_slot({"id": "probe", **candidate}).prefab_clearance()
        if not any(slots.intersects(prop, clearance) for prop in blocking):
            return candidate
    return None


def add_fallbacks(room: Room, entry: dict, stations: list[dict], recipe: dict, kits: dict, copies: list) -> None:
    """Fallback slots for the copies a proposal leaves short because their furniture blocks a wall slot
    (#3259). propose spreads its slots apart and judges them on a sample of the copies, so a room with
    one good wall spot gets no spare and a copy outside the sample can find its only slot blocked.
    Each fallback takes the blocked slot's kit and gloomy flag, so the room's moods keep their kits, at
    the station that copy leaves clear farthest from its lit lights (stand_in), and ranks after every
    other slot: it lights only where the slots before it cannot. copies are (lights, props, mood, lit
    elsewhere: the copy's lights in the rooms already lit), prefab-local."""
    for lights, props, mood, elsewhere in copies:
        gloomy = mood == "gloomy"
        blocking = [prop for prop in props if slots.is_blocking_prop(prop)]
        tried: set[str] = set()
        while True:
            slot_room = to_slot_room(entry)
            minimum = slot_room.gloomy_minimum if gloomy and slot_room.gloomy_minimum is not None else slot_room.minimum
            states, count = slots.resolve(slot_room, lights, props, gloomy)
            if count >= minimum:
                break
            added = None
            for slot in sorted(entry["slots"], key=lambda s: (s.get("priority", 0), s["id"])):
                if states[slot["id"]] != "blocked" or slot["id"] in tried:
                    continue
                tried.add(slot["id"])
                kit = wall_kit(slot, recipe, kits)
                lit = [*elsewhere, *lights, *(s.light_location() for s in slot_room.slots if states[s.id] == "lit")]
                height = lowest = None
                if slot["id"].startswith("tier-"):
                    # A tier stands in at its own height, not down at the kit's ground one.
                    height = slot["location"][2] - room.floor_z
                    lowest = height - recipe["tiers"]["slack_cm"]
                added = stand_in(room, stations, slot, kit, blocking, lit, height, lowest) if kit else None
                if added:
                    number = sum(s["id"].startswith("fallback-") for s in entry["slots"]) + 1
                    priority = max(s.get("priority", 0) for s in entry["slots"]) + 1
                    added = {"id": f"fallback-{number}", "priority": priority, **added}
                    if slot.get("gloomy"):
                        added["gloomy"] = True
                    entry["slots"].append(added)
                    break
            if not added:
                break


def dark_chambers(room: Room, entry: dict, resolutions: list, inputs: dict, recipe: dict) -> list[tuple]:
    """The parts of a joined room behind a doorway (chambers) that some copy leaves without a light of its
    own or one shining in (lit_share). The joined room counts its lights as one, so its count can be reached
    with every one of them on the other side of a wall (#10452). resolutions are its copies as (copy, lights,
    props, mood). A chamber is parted only when no slot of the entry lights in it in any copy, and every slot
    keeps its state in every copy without the chamber's cells, so no lamp the room already has is moved,
    added, doubled or put out."""
    parts = chambers(room, [copy for copy, *_ in resolutions], inputs["cell_records"], inputs["triangles"], recipe)
    if len(parts) < 2:
        return []
    slot_room = to_slot_room(entry)
    dark, used = [], set()
    for copy, lights, props, mood in resolutions:
        states, _count = slots.resolve(slot_room, lights, props, mood == "gloomy")
        lit = [slot.light_location() for slot in slot_room.slots if states[slot.id] == "lit"]
        for part in parts:
            if any(in_cells(part, inputs["triangles"], light) for light in lit):
                used.add(part)
            elif (part not in dark and any(shape in part for shape in copy.cells.values())
                    and not room_facts(Room(room.family, part), copy, inputs, recipe)[0]
                    and lit_share(part, room, inputs["triangles"], [*lights, *lit]) < LIT_CHAMBER_SHARE):
                dark.append(part)
    kept = []
    for part in dark:
        if part in used:
            continue
        gone = {shape for other in kept + [part] for shape in other}
        rest = Room(room.family, tuple(shape for shape in room.shapes if shape not in gone))
        if rest.shapes and all(
                slots.resolve(slot_room, lights, props, mood == "gloomy")[0] ==
                slots.resolve(slot_room, *room_facts(rest, copy, inputs, recipe), mood == "gloomy")[0]
                for copy, lights, props, mood in resolutions):
            kept.append(part)
    return kept


def room_facts(room: Room, copy: Copy, inputs: dict, recipe: dict) -> tuple[list, list]:
    """The lights a copy already has in the room and its furniture's boxes, prefab-local."""
    items = room_items(room, copy, inputs["lit_models"], inputs["bounds"])
    lights = [item.origin for item in items if item.lit]
    lights += server_lights(room, copy, inputs["contents"], inputs["setup_lights"])
    lights += kit_lights(room, copy, recipe)
    return lights, [(i.low, i.high) for i in items]


def light_family(family: int, copies: list[Copy], inputs: dict, recipe: dict, report: dict) -> list[dict]:
    """The family's generated rooms; tallies what it did into report."""
    triangles = inputs["triangles"]
    rule = family_rule(family, recipe)
    if rule == "unlit":
        report["families_unlit"] += 1
        return []
    rooms = group_rooms(family, copies, inputs["cell_records"], triangles, recipe["same_level_cm"])
    # Each copy's lights in the rooms lit so far: a fallback stands away from them (stand_in).
    lit_by_copy: dict[tuple, list] = collections.defaultdict(list)
    heritage = None if rule == "torches" else heritage_of(copies, recipe)
    report["heritages"][heritage or "none (torches only)"] += 1
    entries = []
    # A room, then its dark chambers, each with the index of the entry it was parted from.
    pending = [(room, None) for room in rooms]
    while pending:
        room, parent = pending.pop(0)
        mine = holders(room, copies)
        overhead = [t for shape in open_above(room, copies, inputs["cell_records"], triangles) for t in triangles(shape)]
        fullest = max(mine, key=lambda c: len(c.cells))
        shell = [t for model in inputs["shells"].get((fullest.word, fullest.position), ()) for t in inputs["model_triangles"](model)]
        building = [t for shape in sorted(set(fullest.cells.values())) for t in triangles(shape)] + shell
        measure_room(room, [t for shape in room.shapes for t in triangles(shape)], recipe, overhead, building, shell)
        room.rock = rule in ("caves", "rock")
        gloomy_room = (rule == "caves" or
                       below_grade(room, mine, inputs["terrain"], recipe["below_grade_margin_m"]) or
                       natural(room, mine, inputs["cavern"], recipe["natural_surface_share"]))
        sample = sorted(mine, key=lambda c: (c.word, c.position))[:BLOCKING_SAMPLE_COPIES]
        props_by_copy = [[(i.low, i.high) for i in room_items(room, c, inputs["lit_models"], inputs["bounds"])
                          if slots.is_blocking_prop((i.low, i.high))] for c in sample]

        def blocked_share(slot: dict) -> float:
            clearance = slots.parse_slot({"id": "probe", **slot}).prefab_clearance()
            return sum(any(slots.intersects(prop, clearance) for prop in props) for props in props_by_copy) / len(props_by_copy)

        reference = max(mine, key=lambda c: len(c.cells))
        # Doors on every wall: relax them before mounting on any face of the room.
        on_walls = (wall_stations(room, room_openings(room, reference, inputs["cell_records"]), recipe["walls"])
                    or wall_stations(room, [], recipe["walls"]))
        stations = on_walls or face_stations(room)
        # Too small or open to the sky: propose() places nothing, wherever it looks.
        small = room.area_m2 < recipe["minimum_floor_m2"] or room.ceiling_share < recipe["open_air_ceiling_share"]
        entry = propose(room, stations, gloomy_room, recipe, blocked_share, room_lights(room, recipe), heritage)
        if entry is None and on_walls and not small:
            # No wall station holds a light (a round wall of short facets, an opening behind every
            # spot): try every wall face, as a room without standing walls does.
            stations = face_stations(room)
            entry = propose(room, stations, gloomy_room, recipe, blocked_share, room_lights(room, recipe), heritage)
        elif entry is not None and on_walls and len(entry["slots"]) < entry["minimum"]:
            # Its walls hold fewer lights than its count: add every wall face (#3271).
            wider = on_walls + face_stations(room)
            retry = propose(room, wider, gloomy_room, recipe, blocked_share, room_lights(room, recipe), heritage)
            if retry and len(retry["slots"]) > len(entry["slots"]):
                stations, entry = wider, retry
        if entry is None:
            report["rooms_skipped" if small else "rooms_no_mount"] += 1
            if parent is not None:
                # A chamber no light fits stays a part of its room.
                entries[parent]["cells"] = sorted(entries[parent]["cells"] + [f"0x{shape:08X}" for shape in room.shapes])
            continue
        resolutions = []
        for copy in sorted(mine, key=lambda c: min(c.cells)):
            mood = moods.mood_of(inputs["moods"], copy.word, copy.cells)
            resolutions.append((copy, *room_facts(room, copy, inputs, recipe), mood))
        kits = {} if gloomy_room or heritage is None else recipe["heritages"][heritage]
        add_fallbacks(room, entry, stations, recipe, kits,
                      [(lights, props, mood, lit_by_copy[copy.word, copy.position, copy.rotation]) for copy, lights, props, mood in resolutions])
        if (parent is None and rule != "caves" and room_lights(room, recipe) is None
                and not natural(room, mine, inputs["cavern"], recipe["natural_surface_share"])):
            dark = dark_chambers(room, entry, resolutions, inputs, recipe)
            pending[:0] = [(Room(family, chamber, part="chamber"), len(entries)) for chamber in dark]
            parted = {shape for chamber in dark for shape in chamber}
            entry["cells"] = [cell for cell in entry["cells"] if int(cell, 16) not in parted]
        entries.append(entry)
        report["rooms"] += 1
        if parent is not None:
            report["chambers"].append({"family": f"0x{family:04X}", "room": room.name, "of": entries[parent]["name"]})
        report["gloomy_rooms"] += gloomy_room
        for slot in entry["slots"]:
            report["slots"][slot.get("setup") or slot["kind"]] += 1
            report["fallback_slots"] += slot["id"].startswith("fallback-")
        slot_room = to_slot_room(entry)
        for copy, lights, props, mood in resolutions:
            states, count = slots.resolve(slot_room, lights, props, mood == "gloomy")
            minimum = slot_room.gloomy_minimum if mood == "gloomy" and slot_room.gloomy_minimum is not None else slot_room.minimum
            lit_by_copy[copy.word, copy.position, copy.rotation] += [*lights, *(s.light_location() for s in slot_room.slots if states[s.id] == "lit")]
            report["copies_resolved"] += 1
            report["blocked_slots"] += sum(state == "blocked" for state in states.values())
            if count < minimum:
                report["short"].append({"family": f"0x{family:04X}", "room": room.name, "copy": f"0x{min(copy.cells):08X}",
                                        "mood": mood, "lights": count, "minimum": minimum})
    return sorted(entries, key=lambda entry: entry["name"])


def run(assets: Path, dat: Path, art_lab: Path | None, recipe: dict,
        cells_dir: Path = building_cells.DEFAULT_DIR) -> tuple[str, str, dict]:
    """The new slot table text, the new mood table text, and the report."""
    copies = load_copies(assets)
    table_text = slots.TABLE.read_text(encoding="ascii")
    # The strict loaders refuse a malformed table (a "generated" marker that is not a boolean
    # included) before anything is rewritten over a hand edit.
    slots.load_table(table_text)
    moods.load_table(moods.TABLE.read_text(encoding="ascii"))
    table = json.loads(table_text)
    hand = [prefab for prefab in table["prefabs"] if prefab.get("generated") is not True]
    # A dungeon room (finish_cells, #3356) names no building family.
    hand_families = {int(cell, 16) >> 16 for prefab in hand for room in prefab["rooms"] for cell in room.get("cells", ())}
    contents = inventory.load_contents(art_lab / inventory.CONTENTS) if art_lab else {}

    mood_table = json.loads(moods.TABLE.read_text(encoding="ascii"))
    mood_entries = [entry for entry in mood_table["entries"] if entry.get("source") != "generated"]
    if art_lab:
        # One marker per copy: every room of a copy shares its frame, and the runtime counts a cell
        # in that frame as the copy's (UAcPrefabLightService::IsGloomy), as mood_of does with copy.cells.
        mood_entries += [{"cell": f"0x{min(copy.cells):08X}", "mood": "gloomy", "source": "generated", "note": "taken over"}
                         for copy in sorted(copies, key=lambda c: min(c.cells)) if taken_over(copy, contents)]
    else:
        mood_entries += [entry for entry in mood_table["entries"] if entry.get("source") == "generated"]
    moods_text = write_moods(mood_table["about"], mood_entries)

    setup_lights = {int(k, 16) for k in json.loads((assets / "setup_lights.json").read_text())["setups"]}
    authored = {int(k, 16) for k in json.loads(inventory.PREFABS.read_text(encoding="ascii"))["authored_light_props"]}
    cells_document = building_cells.ensure(cells_dir, sorted({c.word for c in copies}), dat)
    cache: dict[int, list] = {}

    def triangles(shape: int) -> list:
        if shape not in cache:
            path = assets / f"envcell_0x{shape:08X}.gltf"
            cache[shape] = markup.read_cell_mesh(path) if path.is_file() else []
        return cache[shape]

    def model_path(model: int) -> Path:
        return assets / f"{'gfxobj' if model >> 24 == 0x01 else 'setup'}_0x{model:08X}.gltf"

    def model_triangles(model: int) -> list:
        if model not in cache:
            cache[model] = markup.read_cell_mesh(model_path(model))
        return cache[model]

    shells = shells_of(inventory.placement_records(assets / "landblock_objects.bin"), copies,
                       lambda model: model_path(model).is_file())
    inputs = {
        "triangles": triangles,
        "cell_records": {(int(word, 16) << 16) | int(record["cell"], 16): record
                         for word, block in cells_document["blocks"].items() for record in block["cells"]},
        "bounds": building_cells.model_bounds(cells_document),
        "terrain": Terrain(assets / "terrain_world.bin"),
        "cavern": {int(s, 16) for s in json.loads(TILESETS.read_text(encoding="ascii"))["classes"]["cavern"]},
        "lit_models": setup_lights | authored,
        "setup_lights": setup_lights,
        "contents": contents,
        "moods": moods.load_table(moods_text),
        "shells": shells,
        "model_triangles": model_triangles,
    }
    report = {"families": 0, "rooms": 0, "rooms_skipped": 0, "gloomy_rooms": 0, "copies_resolved": 0,
              "blocked_slots": 0, "fallback_slots": 0, "families_unlit": 0, "rooms_no_mount": 0, "chambers": [], "slots": collections.Counter(), "heritages": collections.Counter(), "short": []}
    by_family: dict[int, list[Copy]] = collections.defaultdict(list)
    for copy in copies:
        if copy.family not in hand_families:
            by_family[copy.family].append(copy)
    generated = []
    for family in sorted(by_family):
        rooms = light_family(family, by_family[family], inputs, recipe, report)
        if rooms:
            generated.append({"name": f"family-{family:04X}", "generated": True, "rooms": rooms})
            report["families"] += 1
    report["slots"] = dict(report["slots"])
    report["heritages"] = dict(report["heritages"])
    report["hand_families"] = [f"0x{family:04X}" for family in sorted(hand_families)]
    report["mood_entries"] = len(mood_entries)
    # In the table's own order (the slot editor appends hand prefabs anywhere), a new one after it, so
    # a regeneration diffs as the rooms it moved.
    order = {prefab["name"]: index for index, prefab in enumerate(table["prefabs"])}
    prefabs = sorted(hand + generated, key=lambda prefab: (order.get(prefab["name"], len(order)), prefab["name"]))
    return write_table(table["about"], prefabs), moods_text, report


def report_markdown(report: dict) -> str:
    lines = ["# Interior light pass", "",
             f"- Families lit: {report['families']} (hand-authored, left alone: {', '.join(report['hand_families']) or '-'}); "
             f"{report['families_unlit']} left unlit by hand rule",
             f"- Rooms: {report['rooms']} ({report['gloomy_rooms']} below grade or natural); "
             f"{report['rooms_skipped']} skipped (too small or open to the sky), {report['rooms_no_mount']} with nowhere a light fits",
             f"- Chambers behind a doorway given lights of their own: {len(report['chambers'])}",
             f"- Heritages: " + ", ".join(f"{name} {count}" for name, count in sorted(report["heritages"].items())),
             f"- Slots: " + ", ".join(f"{kind} {count}" for kind, count in sorted(report["slots"].items())),
             f"- Fallback slots (a copy's furniture blocks a wall slot): {report['fallback_slots']}",
             f"- Copies resolved: {report['copies_resolved']}; blocked slots: {report['blocked_slots']}; "
             f"short of their minimum: {len(report['short'])}",
             f"- Mood entries: {report['mood_entries']}", "",
             "## Short copies", "", "| Family | Room | Copy (a cell) | Mood | Lights / minimum |", "|---|---|---|---|---|"]
    for row in report["short"][:200]:
        lines.append(f"| {row['family']} | {row['room']} | {row['copy']} | {row['mood']} | {row['lights']} / {row['minimum']} |")
    if len(report["short"]) > 200:
        lines.append(f"| ... | {len(report['short']) - 200} more in report.json | | | |")
    return "\n".join(lines) + "\n"


def load_recipe(path: Path = RECIPE) -> dict:
    recipe = json.loads(path.read_text(encoding="ascii"))
    if recipe.get("schema") != RECIPE_SCHEMA:
        raise ValueError(f"{path.name}: not an interior light recipe")
    for shape, override in recipe.get("room_overrides", {}).items():
        lights = override.get("lights")
        if isinstance(lights, bool) or not isinstance(lights, int) or lights < 1:
            raise ValueError(f"{path.name}: room_overrides {shape}: lights must be a whole number, at least 1")
    seen: set[str] = set()
    for rule in FAMILY_RULES:
        for family in recipe.get(rule, {}):
            if len(family) != 6 or not family.startswith("0x") or family != f"0x{int(family, 16):04X}":
                raise ValueError(f"{path.name}: {rule} {family}: a family is 0xEEEE (upper-case hex)")
            if family in seen:
                raise ValueError(f"{path.name}: {rule} {family}: a family takes one hand rule")
            seen.add(family)
    return recipe


def heritage_of(copies: list[Copy], recipe: dict) -> str | None:
    """The building's heritage: the one whose signature native lamps (heritages.*.lamps) its copies
    carry most, so a Gharundim terrace takes Gharundim kits and a Holtburg barn Aluvian ones. None
    when it carries none of them (it lights wall torches only)."""
    signatures = {int(lamp, 16): name for name, heritage in recipe["heritages"].items() for lamp in heritage["lamps"]}
    votes = collections.Counter(signatures[model] for copy in copies for statics in copy.statics.values()
                                for model, _position, _rotation in statics if model in signatures)
    if not votes:
        return None
    return min(votes, key=lambda name: (-votes[name], name))


# Hand rules by building family (EnvCell environment), each a recipe list keyed 0xEEEE:
#   caves  -- a building cave: every room, its entrance above grade included, lights torches only,
#             held from the rock (a building cave's rock is not a dungeon's cavern tileset);
#   rock   -- walls of rock, stone or ice: wall torches are held from them, the count unchanged;
#   unlit  -- no generated light at all (a creature's skull, a small tent);
#   torches -- wall torches only, at the full count, whatever its heritage (a fortification tower).
FAMILY_RULES = ("caves", "rock", "unlit", "torches")


def family_rule(family: int, recipe: dict) -> str | None:
    """The hand rule listing the family, or None."""
    key = f"0x{family:04X}"
    return next((rule for rule in FAMILY_RULES if key in recipe.get(rule, {})), None)


def room_lights(room: Room, recipe: dict) -> int | None:
    """A hand rule's light count for the room (room_overrides, keyed by any of its cell shapes)."""
    overrides = {int(shape, 16): override["lights"] for shape, override in recipe.get("room_overrides", {}).items()}
    return next((overrides[shape] for shape in room.shapes if shape in overrides), None)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--assets", type=Path, default=inventory.DEFAULT_ASSETS, help="runtime exports")
    parser.add_argument("--dat", type=Path, default=Path(os.environ.get("AC_DAT_DIR", REPO / "dat")))
    parser.add_argument("--art-lab", type=Path, help="mattekar-art-lab checkout: occupancy and lit server objects")
    parser.add_argument("--recipe", type=Path, default=RECIPE)
    parser.add_argument("--cells-dir", type=Path, default=building_cells.DEFAULT_DIR,
                        help="where building_cells.json is cached (datpipe export-building-cells)")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="report folder")
    args = parser.parse_args()
    table_text, moods_text, report = run(args.assets, args.dat, args.art_lab, load_recipe(args.recipe), args.cells_dir)
    slots.TABLE.write_text(table_text, encoding="ascii", newline="\n")
    moods.TABLE.write_text(moods_text, encoding="ascii", newline="\n")
    args.out.mkdir(parents=True, exist_ok=True)
    write_json_atomic(args.out / "report.json", report, indent=1, encoding="ascii", trailing_newline=True)
    (args.out / "report.md").write_text(report_markdown(report), encoding="ascii", newline="\n")
    print(f"{report['families']} families, {report['rooms']} rooms, {sum(report['slots'].values())} slots; "
          f"{len(report['short'])} of {report['copies_resolved']} copies short -> {args.out}")


if __name__ == "__main__":
    main()
