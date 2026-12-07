#!/usr/bin/env python3
"""Export the light markup of authored building prefabs, for placing light slots (#2928).

An agent proposing light slots for a prefab needs what no single copy shows: the rooms and their
walls in prefab-local space, where the openings are, and where furniture stands across every copy
of the prefab in the world. A wall that a bookcase covers in 40% of copies is a bad sconce position.
This writes, per prefab, ue/Saved/PrefabMarkup/<prefab>/markup.json and a plan image per room:

  * rooms -- the slot table's rooms (a cell no room claims is its own room), each with its cells,
    prefab-local bounds, floor heights and wall segments, read from the exported cell meshes
    (ue/Content/AcAssets/envcell_0x<shape>.gltf);
  * openings -- the cell portals that lead out of a room: doors out, doorways to other rooms, and
    stair and ceiling links (datpipe export-building-cells);
  * the room's slots and minimum, and how each slot resolves across the copies (lit, suppressed,
    blocked, not needed). Prop bounds come from the model geometry, so blocking here is closer to
    the runtime's than the inventory's box around each prop's origin;
  * furniture occupancy -- every static, clustered across copies, with the share of copies that
    have it there; the lit ones are the retail light sources. Each wall lists the spans that props
    cover at sconce height and in what share of copies.

The plan images draw floors, walls, openings, occupancy (stronger = more copies), retail lights,
slots and a 1 m grid in prefab-local metres, +X right and +Y down (the UE top view).

Inputs: the runtime exports (ue/Content/AcAssets), the slot table, and building_cells.json, which
this runs datpipe for when it is missing or does not cover every copy (it needs the player's DATs:
--dat, AC_DAT_DIR, default <repo>/dat). With --art-lab, lit server objects count as lights too.

    py tools\\lighting\\prefab_markup.py --prefab tavern
"""
from __future__ import annotations

import argparse
import collections
import json
import math
import os
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from ue.Tools.manifest_io import write_json_atomic  # noqa: E402
from tools.lighting import building_cells  # noqa: E402
from tools.lighting import prefab_light_inventory as inventory  # noqa: E402
from tools.lighting import prefab_light_slots as slots  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
DEFAULT_OUT = building_cells.DEFAULT_DIR
SCHEMA = "mattekar.prefab-markup.v1"
# A mesh triangle whose normal faces up this much is floor; one this close to level is wall.
FLOOR_MIN_NZ = 0.7
WALL_MAX_NZ = 0.3
# Wall triangles within this of one plane (cm, and degrees of facing) are one wall.
PLANE_SNAP_CM = 2.0
PLANE_SNAP_DEGREES = 2.0
# A standing wall: at least this tall, with its foot within FLOOR_REACH_CM of a floor of at least
# FLOOR_MIN_M2 (roof trusses, beams and rafters are vertical too, but stand on nothing).
WALL_MIN_HEIGHT_CM = 150.0
FLOOR_REACH_CM = 30.0
FLOOR_MIN_M2 = 1.0
# The same prop in different copies stands within this of itself (cm).
CLUSTER_CM = 30.0
# Wall coverage: sampled every STATION_CM along a wall, a prop covers a station when it reaches into
# the band a wall torch and its default clearance occupy: SCONCE_BAND_CM above the wall's foot and
# up to SCONCE_DEPTH_CM out from the wall.
STATION_CM = 25.0
SCONCE_BAND_CM = (100.0, 260.0)
SCONCE_DEPTH_CM = 45.0
# A room with more than one floor of at least this area gets a plan per level (a gallery over a hall).
LEVEL_MIN_M2 = 10.0
PIXELS_PER_M = 50
MAX_IMAGE_PX = 2400


@dataclass(frozen=True)
class Item:
    """One static or lit server object of a copy, prefab-local cm. A lit one lights from its origin,
    as at runtime, which need not be the middle of its box."""
    model: int
    lit: bool
    origin: tuple[float, float, float]
    low: tuple[float, float, float]
    high: tuple[float, float, float]
    server: bool = False

    @property
    def center(self):
        return tuple((a + b) / 2 for a, b in zip(self.low, self.high))


@dataclass(frozen=True)
class RoomSpec:
    name: str
    cells: tuple[int, ...]
    slot_room: slots.Room | None


def read_cell_mesh(path: Path) -> list[tuple[tuple, tuple]]:
    """A cell mesh's triangles and their unit facing, prefab-local UE cm: glTF (x, y up, z) is UE
    (x, z, y) x 100 (checked against the Holtburg tavern's walls and slots). The facing comes from
    the winding (front faces turn into the room): the exported vertex normals are smoothed at
    corners, so a small cell's walls carry diagonal ones."""
    gltf = json.loads(path.read_text(encoding="utf-8"))
    data = (path.parent / gltf["buffers"][0]["uri"]).read_bytes()

    def accessor(index):
        entry = gltf["accessors"][index]
        view = gltf["bufferViews"][entry["bufferView"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[entry["type"]]
        code = {5126: "f", 5123: "H", 5125: "I"}[entry["componentType"]]
        stride = view.get("byteStride", struct.calcsize(code) * width)
        start = view.get("byteOffset", 0) + entry.get("byteOffset", 0)
        return [struct.unpack_from("<" + code * width, data, start + stride * i) for i in range(entry["count"])]

    triangles = []
    for mesh in gltf["meshes"]:
        for primitive in mesh["primitives"]:
            positions = accessor(primitive["attributes"]["POSITION"])
            indices = [entry[0] for entry in accessor(primitive["indices"])]
            for k in range(0, len(indices) - 2, 3):
                a, b, c = (positions[i] for i in indices[k:k + 3])
                u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
                cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
                length = math.hypot(*cross)
                if length < 1e-9:
                    continue
                triangles.append((tuple((p[0] * 100.0, p[2] * 100.0, p[1] * 100.0) for p in (a, b, c)),
                                  (cross[0] / length, cross[2] / length, cross[1] / length)))
    return triangles


def _area_m2(points) -> float:
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = points
    u, v = (bx - ax, by - ay, bz - az), (cx - ax, cy - ay, cz - az)
    cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    return math.hypot(*cross) / 2 / 1e4


def bounds_of(points) -> dict:
    points = list(points)
    return {"min": [round(min(p[i] for p in points), 1) for i in range(3)],
            "max": [round(max(p[i] for p in points), 1) for i in range(3)]}


def floors_of(triangles) -> list[dict]:
    """The floor heights a room stands on, largest first."""
    area: dict[float, float] = collections.Counter()
    for points, normal in triangles:
        if normal[2] >= FLOOR_MIN_NZ:
            area[round(sum(p[2] for p in points) / 3)] += _area_m2(points)
    return [{"z_cm": z, "area_m2": round(a, 2)} for z, a in sorted(area.items(), key=lambda kv: -kv[1]) if a >= 0.1]


def walls_of(triangles, floors: list[dict]) -> list[dict]:
    """The room's standing walls: wall triangles grouped by plane, and along it the runs where the
    wall stands on one of `floors` (a lintel over a doorway stands on nothing, so the doorway splits
    the run). normal points into the room; from/to are the segment's ends (XY), z its foot and top
    (the highest wall over the run)."""
    standing = [floor["z_cm"] for floor in floors if floor["area_m2"] >= FLOOR_MIN_M2]
    planes: dict[tuple[int, int], list] = collections.defaultdict(list)
    for points, normal in triangles:
        if abs(normal[2]) > WALL_MAX_NZ:
            continue
        angle = math.degrees(math.atan2(normal[1], normal[0]))
        facing = round(angle / PLANE_SNAP_DEGREES) * PLANE_SNAP_DEGREES
        nx, ny = math.cos(math.radians(facing)), math.sin(math.radians(facing))
        offset = sum(nx * p[0] + ny * p[1] for p in points) / 3
        planes[(round(facing) % 360, round(offset / PLANE_SNAP_CM))].append(points)
    walls = []
    for (facing, _), members in planes.items():
        nx, ny = math.cos(math.radians(facing)), math.sin(math.radians(facing))
        ux, uy = -ny, nx
        offset = sum(nx * p[0] + ny * p[1] for points in members for p in points) / (3 * len(members))
        spans = sorted((min(ux * p[0] + uy * p[1] for p in points), max(ux * p[0] + uy * p[1] for p in points),
                        min(p[2] for p in points), max(p[2] for p in points)) for points in members)
        merged: list[list[float]] = []
        for low, high, foot, _ in spans:
            if high - low < 1.0 or not any(abs(foot - z) <= FLOOR_REACH_CM for z in standing):
                continue
            if merged and low <= merged[-1][1] + 1.0:
                merged[-1][1], merged[-1][2] = max(merged[-1][1], high), min(merged[-1][2], foot)
            else:
                merged.append([low, high, foot])
        for low, high, foot in merged:
            top = max(span[3] for span in spans if span[0] < high - 1.0 and span[1] > low + 1.0)
            if top - foot < WALL_MIN_HEIGHT_CM:
                continue
            walls.append({"from": [round(nx * offset + ux * low, 1), round(ny * offset + uy * low, 1)],
                          "to": [round(nx * offset + ux * high, 1), round(ny * offset + uy * high, 1)],
                          "normal": [round(nx, 3), round(ny, 3)], "z": [round(foot, 1), round(top, 1)],
                          "length_cm": round(high - low, 1)})
    walls.sort(key=lambda w: (w["from"], w["to"]))
    return walls


def static_item(model: int, lit: bool, cell_position, cell_rotation, position, rotation, bounds: dict) -> Item:
    return Item(model, lit, *building_cells.placed_box(model, cell_position, cell_rotation, position, rotation, bounds))


def room_specs(prefab: str, shapes: list[int], slot_rooms: list[slots.Room]) -> list[RoomSpec]:
    """The slot table's rooms for the prefab: its own entry's, else the rooms of the cell shapes it
    uses (a prefab whose rooms the interior light pass generated is lit by its family's entry)."""
    rooms = [RoomSpec(room.name, room.cells, room) for room in slot_rooms if room.prefab == prefab]
    if not rooms:
        rooms = [RoomSpec(room.name, room.cells, room) for room in slot_rooms if set(room.cells) & set(shapes)]
    claimed = {shape for room in rooms for shape in room.cells}
    rooms += [RoomSpec(f"cell-{shape:08X}", (shape,), None) for shape in sorted(shapes) if shape not in claimed]
    return rooms


def _opening(portal: dict, to: str, floors: list[float]) -> dict:
    points = [(x * 100.0, -y * 100.0, z * 100.0) for x, y, z in portal["vertices"]]
    # Newell's normal: the polygon's facing, sign aside.
    normal = [0.0, 0.0, 0.0]
    for (ax, ay, az), (bx, by, bz) in zip(points, points[1:] + points[:1]):
        normal[0] += (ay - by) * (az + bz)
        normal[1] += (az - bz) * (ax + bx)
        normal[2] += (ax - bx) * (ay + by)
    length = math.hypot(*normal) or 1.0
    level = abs(normal[2]) / length > FLOOR_MIN_NZ
    center = [round(sum(p[i] for p in points) / len(points), 1) for i in range(3)]
    if level:
        kind, width = "floor_link", None
    else:
        ux, uy = -normal[1], normal[0]
        scale = math.hypot(ux, uy) or 1.0
        along = [(ux * p[0] + uy * p[1]) / scale for p in points]
        width = round(max(along) - min(along), 1)
        # A way out starts at a floor; a window has a sill.
        sill = min(p[2] for p in points)
        kind = "doorway" if to != "outside" else (
            "door" if any(abs(sill - z) <= FLOOR_REACH_CM for z in floors) else "window")
    return {"kind": kind, "to": to, "center": center, "width_cm": width,
            "z": [round(min(p[2] for p in points), 1), round(max(p[2] for p in points), 1)],
            "vertices": [[round(v, 1) for v in p] for p in points]}


def openings_of(room: RoomSpec, reference: dict[int, dict], room_of: dict[int, str], floors: list[dict]) -> list[dict]:
    """The portals out of a room in the reference copy: every portal whose other side is outside
    or in another room (a portal between two cells of one room is open floor, not an opening).
    reference maps each of the copy's cell indices to its building_cells record; an opening out
    is a door when it starts at one of the room's floors, else a window."""
    heights = [floor["z_cm"] for floor in floors]
    result = []
    for record in reference.values():
        shape = int(record["shape"], 16)
        if shape not in room.cells:
            continue
        for portal in record["portals"]:
            if "vertices" not in portal:
                continue
            if portal["outside"]:
                to = "outside"
            else:
                other = reference.get(int(portal["other_cell"], 16))
                to = room_of.get(int(other["shape"], 16), "?") if other else "?"
            if to != room.name:
                result.append({**_opening(portal, to, heights), "cell": record["shape"]})
    result.sort(key=lambda o: (o["kind"], o["to"], o["center"]))
    return result


def plan_levels(floors: list[dict]) -> list[tuple[float | None, float, float]]:
    """(floor z, low, high) for each plan of a room: one per floor of LEVEL_MIN_M2 or more, covering
    from just under it to just under the next; a single plan (floor None) when there is one level."""
    levels = sorted(floor["z_cm"] for floor in floors if floor["area_m2"] >= LEVEL_MIN_M2)
    if len(levels) < 2:
        return [(None, -math.inf, math.inf)]
    bounds = [-math.inf] + [z - FLOOR_REACH_CM for z in levels[1:]] + [math.inf]
    return [(z, bounds[i], bounds[i + 1]) for i, z in enumerate(levels)]


def level_view(triangles: list, record: dict, low: float, high: float) -> tuple[list, dict]:
    """What one level's plan draws: the floors, walls, openings, props and slots based in [low, high)."""
    inside = lambda z: low <= z < high  # noqa: E731
    return ([t for t in triangles if inside(sum(p[2] for p in t[0]) / 3)],
            {**record, "walls": [w for w in record["walls"] if inside(w["z"][0])],
             "openings": [o for o in record["openings"] if inside(o["z"][0])],
             "props": [p for p in record["props"] if inside(p["min"][2])],
             "slots": [s for s in record.get("slots", ()) if inside(s["location"][2])]})


def cluster_items(entries: list[tuple[str, Item]], copies: int) -> list[dict]:
    """The same prop across copies: per model, greedy clusters within CLUSTER_CM, with the share of
    the room's copies that have one there."""
    clusters: list[dict] = []
    for label, item in sorted(entries, key=lambda e: (e[1].model, e[1].center, e[0])):
        for cluster in clusters:
            if cluster["model"] == item.model and math.dist(cluster["anchor"], item.center) <= CLUSTER_CM:
                cluster["members"].append((label, item))
                break
        else:
            clusters.append({"model": item.model, "anchor": item.center, "members": [(label, item)]})
    result = []
    for cluster in clusters:
        members = [item for _, item in cluster["members"]]
        mean = lambda values: [round(sum(v[i] for v in values) / len(values), 1) for i in range(3)]  # noqa: E731
        holders = len({label for label, _ in cluster["members"]})
        result.append({"model": f"0x{cluster['model']:08X}", "lit": members[0].lit, "server": members[0].server,
                       "center": mean([m.center for m in members]), "min": mean([m.low for m in members]),
                       "max": mean([m.high for m in members]), "copies": holders,
                       "share": round(holders / copies, 2) if copies else 0.0})
    result.sort(key=lambda c: (-c["share"], c["model"], c["center"]))
    return result


def _covers(item: Item, wall: dict, along: float) -> bool:
    if item.server or item.high[2] - item.low[2] < slots.MIN_BLOCKING_PROP_HEIGHT_CM:
        return False
    foot = wall["z"][0]
    if item.high[2] < foot + SCONCE_BAND_CM[0] or item.low[2] > foot + SCONCE_BAND_CM[1]:
        return False
    (fx, fy), (nx, ny) = wall["from"], wall["normal"]
    ux, uy = -ny, nx
    corners = [(x - fx, y - fy) for x in (item.low[0], item.high[0]) for y in (item.low[1], item.high[1])]
    alongs = [ux * x + uy * y for x, y in corners]
    depths = [nx * x + ny * y for x, y in corners]
    return (min(alongs) <= along + STATION_CM / 2 and max(alongs) >= along - STATION_CM / 2
            and min(depths) <= SCONCE_DEPTH_CM and max(depths) >= 0.0)


def wall_coverage(wall: dict, items_by_copy: dict[str, list[Item]]) -> list[dict]:
    """The spans of a wall props cover at sconce height, measured from its `from` end, and the
    share of copies covering each."""
    if not items_by_copy:
        return []
    stations = [STATION_CM / 2 + STATION_CM * i for i in range(max(1, int(wall["length_cm"] // STATION_CM)))]
    spans: list[dict] = []
    for along in stations:
        share = round(sum(any(_covers(item, wall, along) for item in items)
                          for items in items_by_copy.values()) / len(items_by_copy), 2)
        low, high = round(along - STATION_CM / 2, 1), round(along + STATION_CM / 2, 1)
        if spans and spans[-1]["share"] == share and spans[-1]["to_cm"] == low:
            spans[-1]["to_cm"] = high
        elif share > 0:
            spans.append({"from_cm": low, "to_cm": high, "share": share})
    return [span for span in spans if span["share"] > 0]


def _slot_record(slot: slots.Slot) -> dict:
    record = {"id": slot.id, "kind": slot.kind, "priority": slot.priority, "required": slot.required,
              "location": list(slot.location), "yaw": slot.yaw, "covers_cm": slot.covers_cm,
              "light": [round(v, 1) for v in slot.light_location()]}
    if slot.setup:
        record["setup"] = f"0x{slot.setup:08X}"
    return record


def markup(prefab: dict, copies: list[inventory.Copy], envcells: dict, cells_document: dict,
           lit_models: set[int], setup_lights: set[int], contents: dict, slot_rooms: list[slots.Room],
           assets: Path) -> tuple[dict, dict]:
    """The prefab's markup document, and the plans to draw: (file, title, triangles, view)."""
    blocks = cells_document["blocks"]
    bounds = building_cells.model_bounds(cells_document)
    labelled = {f"{c.landblock:04X}/{min(c.cells) & 0xFFFF:04X}": c for c in copies if c.cells}
    reference_label = min(labelled, key=lambda label: (-len(labelled[label].cells), label))
    reference = labelled[reference_label]
    shapes = sorted({envcells[(cell >> 16, cell & 0xFFFF)][0] for cell in reference.cells})
    rooms = room_specs(prefab["name"], shapes, slot_rooms)
    room_of = {shape: room.name for room in rooms for shape in room.cells}
    block = {int(r["cell"], 16): r for r in blocks.get(f"0x{reference.landblock:04X}", {}).get("cells", [])}
    reference_cells = {cell & 0xFFFF: block[cell & 0xFFFF] for cell in reference.cells if cell & 0xFFFF in block}

    # Every copy's items, by room.
    items: dict[str, dict[str, list[Item]]] = collections.defaultdict(dict)
    for label, copy in labelled.items():
        for cell in copy.cells:
            shape, position, rotation, statics = envcells[(cell >> 16, cell & 0xFFFF)]
            room = room_of.get(shape)
            if room is None:
                continue
            mine = items[room].setdefault(label, [])
            for model, static_position, static_rotation in statics:
                mine.append(static_item(model, model in lit_models, position, rotation, static_position,
                                        static_rotation, bounds))
            for row in contents.get(cell, ()):
                if inventory.lights_a_room(row, setup_lights):
                    point = slots.prefab_local(position, rotation, (float(row["x"]), float(row["y"]), float(row["z"])))
                    mine.append(Item(int(row["setup"], 16), True, point, point, point, server=True))

    document_rooms, plans = [], []
    for room in rooms:
        triangles = [t for shape in room.cells if (assets / f"envcell_0x{shape:08X}.gltf").is_file()
                     for t in read_cell_mesh(assets / f"envcell_0x{shape:08X}.gltf")]
        by_copy = items.get(room.name, {})
        floors = floors_of(triangles)
        walls = walls_of(triangles, floors)
        for wall in walls:
            wall["covered"] = wall_coverage(wall, by_copy)
        props = cluster_items([(label, item) for label, mine in by_copy.items() for item in mine], len(by_copy))
        record = {"name": room.name, "cells": [f"0x{shape:08X}" for shape in room.cells], "copies": len(by_copy),
                  "bounds": bounds_of(p for points, _ in triangles for p in points) if triangles else None,
                  "floors": floors, "walls": walls,
                  "openings": openings_of(room, reference_cells, room_of, floors), "props": props}
        if room.slot_room:
            record.update(slot_resolution(room.slot_room, by_copy))
        record["plans"] = []
        for floor, low, high in plan_levels(floors):
            name = f"plan_{room.name}.png" if floor is None else f"plan_{room.name}_z{floor:g}.png"
            level_triangles, view = level_view(triangles, record, low, high)
            record["plans"].append({"file": name, "floor_z_cm": floor})
            title = f"{prefab['name']} / {room.name}" + ("" if floor is None else f" / floor z {floor:g}")
            plans.append((name, f"{title}: {len(by_copy)} copies", level_triangles, view))
        document_rooms.append(record)
    document = {
        "schema": SCHEMA,
        "about": "Light markup for one authored prefab (#2928): prefab-local UE centimetres in the room cells' "
                 "shared frame (+Z up, yaw in degrees about +Z), the frame of the slot table. Openings come from "
                 "the reference copy; occupancy and slot states from every copy. share = the fraction of the "
                 "room's copies. A wall's covered spans are measured from its `from` end, at sconce height.",
        "prefab": prefab["name"], "exterior": prefab["exterior"], "reference_copy": reference_label,
        "copies": [{"copy": label, "position": [round(v, 2) for v in c.position], "yaw": c.yaw, "cells": len(c.cells)}
                   for label, c in sorted(labelled.items())],
        "rooms": document_rooms,
    }
    return document, plans


def slot_resolution(room: slots.Room, by_copy: dict[str, list[Item]]) -> dict:
    """The room's slots and how each resolves across its copies, with the copies left short."""
    states = {slot.id: collections.Counter() for slot in room.slots}
    short = []
    for label, mine in sorted(by_copy.items()):
        lights = [item.origin for item in mine if item.lit]
        props = [(item.low, item.high) for item in mine if not item.server]
        resolved, count = slots.resolve(room, lights, props)
        for slot_id, state in resolved.items():
            states[slot_id][state] += 1
        if count < room.minimum:
            short.append(f"{label} ({count}/{room.minimum})")
    copies = max(len(by_copy), 1)
    return {"minimum": room.minimum, "short_copies": short,
            "slots": [{**_slot_record(slot), "states": {state: round(states[slot.id][state] / copies, 2)
                                                         for state in slots.STATES if states[slot.id][state]}}
                      for slot in room.slots]}


def draw_plan(path: Path, title: str, triangles: list, record: dict) -> None:
    """The room from above: floors (darker = higher), walls, openings, props by share of copies (amber
    = lit), slots, and a 1 m grid labelled in prefab-local metres; +X right, +Y down."""
    from PIL import Image, ImageDraw, ImageFont

    points = [p for points, normal in triangles if normal[2] >= FLOOR_MIN_NZ for p in points]
    points += [(*end, 0.0) for wall in record["walls"] for end in (wall["from"], wall["to"])]
    points += [p for opening in record["openings"] for p in opening["vertices"]]
    for item in record["props"]:
        points += [item["min"], item["max"]]
    for slot in record.get("slots", ()):
        points.append(slot["location"])
    if not points:
        return
    # The right margin leaves room for slot and opening labels.
    low_x, high_x = min(p[0] for p in points) - 100, max(p[0] for p in points) + 300
    low_y, high_y = min(p[1] for p in points) - 100, max(p[1] for p in points) + 100
    scale = min(PIXELS_PER_M / 100.0, MAX_IMAGE_PX / max(high_x - low_x, high_y - low_y))
    top = 70

    def at(x, y):
        return ((x - low_x) * scale, top + (y - low_y) * scale)

    image = Image.new("RGBA", (int((high_x - low_x) * scale) + 1, int((high_y - low_y) * scale) + top + 1),
                      (255, 255, 255, 255))
    overlay = Image.new("RGBA", image.size, (0, 0, 0, 0))
    draw, shade = ImageDraw.Draw(image), ImageDraw.Draw(overlay)
    try:
        font = ImageFont.load_default(size=13)
    except TypeError:
        font = ImageFont.load_default()

    levels = sorted({round(sum(p[2] for p in t) / 3) for t, n in triangles if n[2] >= FLOOR_MIN_NZ})
    for floor in sorted((t for t, n in triangles if n[2] >= FLOOR_MIN_NZ), key=lambda t: sum(p[2] for p in t)):
        level = levels.index(round(sum(p[2] for p in floor) / 3))
        grey = 235 - int(70 * level / max(len(levels) - 1, 1))
        draw.polygon([at(p[0], p[1]) for p in floor], fill=(grey, grey, grey, 255))
    for metre in range(math.floor(low_x / 100), math.ceil(high_x / 100) + 1):
        x = at(metre * 100, 0)[0]
        draw.line([(x, top), (x, image.size[1])], fill=(150, 170, 200, 255) if metre % 5 else (90, 110, 160, 255))
        if metre % 2 == 0:
            draw.text((x + 2, top - 14), f"{metre}", fill=(60, 60, 120, 255), font=font)
    for metre in range(math.floor(low_y / 100), math.ceil(high_y / 100) + 1):
        y = at(0, metre * 100)[1]
        draw.line([(0, y), (image.size[0], y)], fill=(150, 170, 200, 255) if metre % 5 else (90, 110, 160, 255))
        if metre % 2 == 0:
            draw.text((2, y + 1), f"{metre}", fill=(60, 60, 120, 255), font=font)
    for prop in record["props"]:
        alpha = int(40 + 170 * prop["share"])
        colour = (255, 170, 0) if prop["lit"] else (210, 40, 40)
        box = [at(prop["min"][0], prop["min"][1]), at(prop["max"][0], prop["max"][1])]
        if prop["server"]:
            x, y = at(prop["center"][0], prop["center"][1])
            box = [(x - 5, y - 5), (x + 5, y + 5)]
        shade.rectangle(box, fill=colour + (alpha,), outline=colour + (255,))
    image = Image.alpha_composite(image, overlay)
    draw = ImageDraw.Draw(image)
    for wall in record["walls"]:
        draw.line([at(*wall["from"]), at(*wall["to"])], fill=(0, 0, 0, 255), width=3)
    for opening in record["openings"]:
        flat = [at(p[0], p[1]) for p in opening["vertices"]]
        if opening["kind"] == "floor_link":
            draw.polygon(flat, outline=(130, 40, 170, 255), width=2)
        else:
            ends = sorted(flat)
            draw.line([ends[0], ends[-1]], fill=(20, 150, 60, 255) if opening["kind"] == "door" else (0, 140, 170, 255),
                      width=6)
        draw.text((at(*opening["center"][:2])[0] + 4, at(*opening["center"][:2])[1] + 4),
                  f"-> {opening['to']}", fill=(0, 90, 60, 255), font=font)
    for slot in record.get("slots", ()):
        x, y = at(*slot["location"][:2])
        radius = slot["covers_cm"] * scale
        draw.ellipse([x - radius, y - radius, x + radius, y + radius], outline=(40, 80, 220, 255))
        colour = (200, 0, 0, 255) if slot["required"] else (30, 60, 220, 255)
        if slot["kind"] == "wall_torch":
            yaw = math.radians(slot["yaw"])
            fx, fy = -math.sin(yaw), math.cos(yaw)
            draw.polygon([(x + fx * 12, y + fy * 12), (x - fy * 7, y + fx * 7), (x + fy * 7, y - fx * 7)], fill=colour)
        else:
            draw.ellipse([x - 7, y - 7, x + 7, y + 7], fill=colour)
        lit = slot["states"].get("lit", 0.0)
        draw.text((x + 9, y - 7), f"{slot['id']} p{slot['priority']} z{slot['location'][2]:g} lit {lit:.0%}",
                  fill=(20, 20, 120, 255), font=font)
    floors = ", ".join(f"{floor['z_cm']:g}" for floor in record["floors"] if floor["area_m2"] >= FLOOR_MIN_M2) or "-"
    draw.rectangle([0, 0, image.size[0], top - 18], fill=(255, 255, 255, 255))
    draw.text((4, 2), title, fill=(0, 0, 0, 255), font=font)
    draw.text((4, 18), f"metres prefab-local, +X right, +Y down; floors z {floors} cm (darker = higher)",
              fill=(0, 0, 0, 255), font=font)
    draw.text((4, 34), "red: props (stronger = more copies)  amber: lit  green: door / window out  teal: doorway  "
              "purple: stair/ceiling link  blue: slot + covers radius (red = required)", fill=(0, 0, 0, 255), font=font)
    image.convert("RGB").save(path)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--prefab", action="append", help="prefab name (repeatable); default every authored prefab")
    parser.add_argument("--assets", type=Path, default=inventory.DEFAULT_ASSETS, help="runtime exports")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--dat", type=Path, default=Path(os.environ.get("AC_DAT_DIR", REPO / "dat")))
    parser.add_argument("--art-lab", type=Path, help="mattekar-art-lab checkout: lit server objects count as lights")
    args = parser.parse_args()

    config = json.loads(inventory.PREFABS.read_text(encoding="ascii"))
    known = {p["name"]: p for p in config["prefabs"]}
    names = args.prefab or list(known)
    unknown = [name for name in names if name not in known]
    if unknown:
        parser.error(f"unknown prefab {', '.join(unknown)}; authored prefabs: {', '.join(known)}")
    config = {**config, "prefabs": [known[name] for name in names]}
    setup_lights = {int(k, 16) for k in json.loads((args.assets / "setup_lights.json").read_text())["setups"]}
    lit_models = setup_lights | {int(k, 16) for k in config["authored_light_props"]}
    cells = list(inventory.with_contained_statics(
        inventory.read_envcells(args.assets / "landblock_envcells.bin"),
        inventory.read_object_cells(args.assets / "landblock_objects.bin", args.assets / "landblock_object_cells.bin")))
    copies = inventory.survey(config, inventory.read_placements(args.assets / "landblock_objects.bin"), cells,
                              setup_lights, {})
    envcells = {(word, index): (shape, position, rotation, statics)
                for word, index, shape, position, rotation, _, statics in cells}
    cells_document = building_cells.ensure(args.out, sorted({c.landblock for c in copies}), args.dat)
    contents = inventory.load_contents(args.art_lab / inventory.CONTENTS) if args.art_lab else {}
    slot_rooms = slots.load_shipped()
    for name in names:
        mine = [c for c in copies if c.prefab == name and c.cells]
        if not mine:
            print(f"{name}: no placed copy with rooms")
            continue
        document, plans = markup(known[name], mine, envcells, cells_document, lit_models, setup_lights, contents,
                                 slot_rooms, args.assets)
        folder = args.out / name
        folder.mkdir(parents=True, exist_ok=True)
        write_json_atomic(folder / "markup.json", document, indent=1, encoding="ascii", trailing_newline=True)
        for file, title, triangles, view in plans:
            draw_plan(folder / file, title, triangles, view)
        print(f"{name}: {len(mine)} copies, {len(document['rooms'])} rooms -> {folder}")


if __name__ == "__main__":
    main()
