#!/usr/bin/env python3
"""Inventory every placement of an authored building prefab and rank the under-lit copies (#2917).

Authored materials take no interior cell fill (ADR 0041): an authored room is lit by its own
lights. A prefab is reviewed in one place, but every placement of it in the world gets the same
authored rooms, while the furniture, lamps and occupants differ from copy to copy. This finds
the copies that have fewer light sources than any accepted copy, before anyone renders them.

For each placement of a prefab in tools/lighting/authored_prefabs.json it counts:
  * light sources -- static furniture whose setup has native lights (setup_lights.json; a cell's
    own statics and the landblock statics standing in it, landblock_object_cells.bin), the
    authored props that add their own light (forges; a hearth's glow is too little to count), and
    the lit objects the server places (the art-lab's ACE extract,
    reference/ace-world/building_contents.csv). Lights every
    copy shares (the prefab's own torches) are left out of both sides of the comparison;
  * occupants -- NPCs say a building is lived in, hostile creatures that it was taken over,
    neither that it is empty; and
  * furnishings -- the static count, against the accepted copies.
The dimmest accepted copy (one a `reviewed` entry names: looked at in game and accepted, not
merely reached by the global replacement) sets the prefab's floor; a copy below it is flagged,
inhabited ones first, since a lived-in room is meant to read lit and a taken-over one may be
dark on purpose. A prefab with no accepted copy is listed, not flagged.

Rooms are matched to their building by room family and distance: the exports carry no
building-to-cell link. A copy whose room count differs from its prefab's usual count is marked.

Inputs: the runtime placement exports (ue/Content/AcAssets), the art-lab ACE extract, and the prop
bounds of datpipe export-building-cells (building_cells.py runs it when its cache misses a copy; it
needs the player's DATs: --dat, AC_DAT_DIR, default <repo>/dat). Writes inventory.json and
inventory.md under ue/Saved/LightSurvey (or --out).

    py tools\\lighting\\prefab_light_inventory.py --art-lab <art-lab checkout>
"""
from __future__ import annotations

import argparse
import collections
import csv
import json
import math
import os
import statistics
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from ue.Tools.manifest_io import write_json_atomic  # noqa: E402
from tools.lighting import building_cells  # noqa: E402
from tools.lighting import interior_light_moods  # noqa: E402
from tools.lighting import prefab_light_slots  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
PREFABS = Path(__file__).with_name("authored_prefabs.json")
DEFAULT_ASSETS = REPO / "ue" / "Content" / "AcAssets"
DEFAULT_OUT = REPO / "ue" / "Saved" / "LightSurvey"
CONTENTS = Path("reference") / "ace-world" / "building_contents.csv"
# A room belongs to the nearest building of its prefab within this distance (metres).
ROOM_REACH_M = 60.0
# A `reviewed` entry with `at` accepts the copy within this distance of it (metres).
ACCEPTED_REACH_M = 5.0
# Under this fraction of its floor a copy is well below (listed one by one); between it and
# the floor it is slightly below (counted per prefab). One lamp short of four is not the same
# finding as a lived-in tavern with two light sources against seven.
WELL_BELOW_FRACTION = 0.5
OCCUPANCY_ORDER = {"inhabited": 0, "empty": 1, "taken_over": 2}


@dataclass
class Copy:
    prefab: str
    landblock: int
    position: tuple[float, float, float]
    yaw: int
    cells: list[int] = field(default_factory=list)
    statics: int = 0
    native_lights: collections.Counter = field(default_factory=collections.Counter)
    authored_lights: collections.Counter = field(default_factory=collections.Counter)
    server_lights: collections.Counter = field(default_factory=collections.Counter)
    npcs: float = 0.0
    creatures: float = 0.0
    npc_names: collections.Counter = field(default_factory=collections.Counter)
    creature_names: collections.Counter = field(default_factory=collections.Counter)
    # Light slot room name -> {"room", "lights", "props"} in prefab-local cm (#2927).
    slot_inputs: dict = field(default_factory=dict)

    @property
    def lights(self) -> float:
        return (sum(self.native_lights.values()) + sum(self.authored_lights.values())
                + sum(self.server_lights.values()))

    @property
    def occupancy(self) -> str:
        if self.npcs > 0:
            return "inhabited"
        return "taken_over" if self.creatures > 0 else "empty"


def placement_records(path: Path):
    """Yield (landblock, placement id, model, position, rotation) from an ACPL v2 export."""
    data = path.read_bytes()
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACPL" or version != 2:
        raise ValueError(f"{path.name}: not an ACPL v2 placement export")
    for i in range(count):
        word, size, offset = struct.unpack_from("<HIQ", data, 12 + 14 * i)
        for j in range(size):
            record = struct.unpack_from("<II8f", data, offset + 40 * j)
            yield word, record[0], record[1], record[2:5], record[5:9]


def read_placements(path: Path):
    """Yield (landblock, model, position, rotation) from an ACPL v2 export."""
    for word, _, model, position, rotation in placement_records(path):
        yield word, model, position, rotation


def read_object_cells(objects: Path, object_cells: Path) -> dict[int, list]:
    """Full cell id -> the landblock statics standing inside that cell, as (model, position,
    rotation) like a cell's own statics. Retail lists some interior lamps among the landblock's
    statics; datpipe's landblock_object_cells.bin (ACOC v1) says which cell each stands in (#3088).
    An export without it has none."""
    if not object_cells.is_file():
        print(f"note: no {object_cells.name}; lamps listed among landblock statics are not counted "
              "(re-run datpipe export-objects)")
        return {}
    data = object_cells.read_bytes()
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACOC" or version != 1 or len(data) != 12 + 8 * count:
        raise ValueError(f"{object_cells.name}: not an ACOC v1 export")
    cell_of = {(word, placement): (word << 16) | cell
               for word, cell, placement in (struct.unpack_from("<HHI", data, 12 + 8 * i) for i in range(count))}
    result: dict[int, list] = collections.defaultdict(list)
    for word, placement, model, position, rotation in placement_records(objects):
        cell = cell_of.get((word, placement))
        if cell is not None:
            result[cell].append((model, position, rotation))
    return dict(result)


def with_contained_statics(envcells, contained: dict[int, list]):
    """read_envcells' rows, each cell's statics joined by the landblock statics standing in it."""
    for word, index, shape, position, rotation, seen_outside, statics in envcells:
        yield (word, index, shape, position, rotation, seen_outside,
               statics + contained.get((word << 16) | index, []))


def read_envcells(path: Path):
    """Yield (landblock, cell index, shape key, position, rotation (w, x, y, z), seen outside, statics)
    from ACEC v5; each static is (model, position, rotation), landblock-local AC metres."""
    data = path.read_bytes()
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACEC" or version != 5:
        raise ValueError(f"{path.name}: not an ACEC v5 EnvCell export")
    for i in range(count):
        word, size, offset, _ = struct.unpack_from("<HIQB", data, 12 + 15 * i)
        for _ in range(size):
            cell = struct.unpack_from("<HI7fHHB", data, offset)
            offset += 39
            statics = []
            for j in range(cell[9]):
                record = struct.unpack_from("<II8f", data, offset + 40 * j)
                statics.append((record[1], record[2:5], record[5:9]))
            offset += 40 * cell[9] + 2 * cell[10]
            surfaces = struct.unpack_from("<H", data, offset)[0]
            offset += 2 + 4 * surfaces
            yield word, cell[0], cell[1], cell[2:5], cell[5:9], bool(cell[11]), statics


def load_contents(path: Path) -> dict[int, list[dict]]:
    """Full cell id -> the server's occupants and lit objects in it."""
    result: dict[int, list[dict]] = collections.defaultdict(list)
    with path.open(newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            result[int(row["cell"], 16)].append(row)
    return result


def yaw_degrees(rotation) -> int:
    w, _, _, z = rotation
    return round(math.degrees(2 * math.atan2(z, w))) % 360


def lights_a_room(row: dict, setup_lights: set[int]) -> bool:
    """A lit server object lights its room; as at runtime, a creature carrying a light lights none."""
    return row["lit"] == "1" and not row["occupant"] and bool(row["setup"]) and int(row["setup"], 16) in setup_lights


def survey(config: dict, placements, envcells, setup_lights: set[int], contents: dict[int, list[dict]],
           slot_rooms: list | None = None, prop_bounds: dict | None = None) -> list[Copy]:
    """Every copy of each prefab, with its light sources and occupants. A slot room's props are boxes
    from prop_bounds (building_cells.model_bounds); a model it lacks is a box around its origin."""
    prefabs = {int(p["exterior"], 16): p for p in config["prefabs"]}
    families = {int(p["rooms"], 16): p["name"] for p in config["prefabs"]}
    authored = {int(k, 16): v for k, v in config["authored_light_props"].items()}
    by_block: dict[int, list[Copy]] = collections.defaultdict(list)
    room_by_shape = {shape: room for room in slot_rooms or () for shape in room.cells}
    for word, model, position, rotation in placements:
        if model in prefabs:
            by_block[word].append(Copy(prefabs[model]["name"], word, tuple(position), yaw_degrees(rotation)))
    for word, index, shape, position, rotation, seen_outside, statics in envcells:
        name = families.get(shape >> 16)
        if not seen_outside or not name:
            continue
        candidates = [c for c in by_block.get(word, []) if c.prefab == name]
        if not candidates:
            continue
        copy = min(candidates, key=lambda c: math.dist(c.position, position))
        if math.dist(copy.position, position) > ROOM_REACH_M:
            continue
        cell = (word << 16) | index
        copy.cells.append(cell)
        copy.statics += len(statics)
        for model, _, _ in statics:
            if model in setup_lights:
                copy.native_lights[f"0x{model:08X}"] += 1
            elif model in authored:
                copy.authored_lights[authored[model]] += 1
        room = room_by_shape.get(shape)
        if room:
            inputs = copy.slot_inputs.setdefault(room.name, {"room": room, "lights": [], "props": []})
            for model, static_position, static_rotation in statics:
                origin, low, high = building_cells.placed_box(model, position, rotation, static_position,
                                                              static_rotation, prop_bounds or {})
                if model in setup_lights or model in authored:
                    inputs["lights"].append(origin)
                inputs["props"].append((low, high))
            for row in contents.get(cell, ()):
                if lights_a_room(row, setup_lights):
                    point = (float(row["x"]), float(row["y"]), float(row["z"]))
                    inputs["lights"].append(prefab_light_slots.prefab_local(position, rotation, point))
        for row in contents.get(cell, ()):
            slots = float(row["slots"])
            if row["occupant"] == "npc":
                copy.npcs += slots
                copy.npc_names[row["name"]] += slots
            elif row["occupant"] == "creature":
                copy.creatures += slots
                copy.creature_names[row["name"]] += slots
            if row["lit"] == "1" and row["setup"] and int(row["setup"], 16) in setup_lights:
                copy.server_lights[row["name"]] += slots
    return [copy for block in by_block.values() for copy in block]


def accepted_source(copy: Copy, reviewed: list[dict]) -> str:
    """The `reviewed` entry that accepts this copy ("" if none): its prefab and landblock, and
    when the entry names a position, the copy within ACCEPTED_REACH_M of it."""
    for entry in reviewed:
        if entry["prefab"] != copy.prefab or int(entry["landblock"], 16) != copy.landblock:
            continue
        if "at" in entry and math.dist(entry["at"], copy.position[:2]) > ACCEPTED_REACH_M:
            continue
        return entry["source"]
    return ""


def severity_of(lights: float, floor: float | None) -> str:
    """"well_below", "below" or "" for a copy with `lights` light sources against `floor`."""
    if floor is None or lights >= floor:
        return ""
    return "well_below" if lights < floor * WELL_BELOW_FRACTION else "below"


def report(config: dict, copies: list[Copy], moods: list | None = None) -> dict:
    """moods: interior_light_moods entries; a gloomy copy resolves its slots gloomy (#3091)."""
    sources = {id(c): accepted_source(c, config["reviewed"]) for c in copies}
    prefabs = []
    flagged = []
    rows = []
    for prefab in config["prefabs"]:
        mine = [c for c in copies if c.prefab == prefab["name"]]
        if not mine:
            continue
        accepted = [c for c in mine if sources[id(c)]]
        floor = min((c.lights for c in accepted), default=None)
        usual_rooms = statistics.mode(len(c.cells) for c in mine)
        furnished = statistics.median(c.statics for c in accepted) if accepted else None
        severity = {id(c): severity_of(c.lights, floor) for c in mine}
        well_below = [c for c in mine if severity[id(c)] == "well_below"]
        prefabs.append({
            "prefab": prefab["name"], "copies": len(mine), "accepted": len(accepted), "floor": floor,
            "well_below": len(well_below),
            "well_below_by_occupancy": dict(collections.Counter(c.occupancy for c in well_below)),
            "slightly_below": sum(1 for c in mine if severity[id(c)] == "below"),
            "no_lights": sum(1 for c in mine if c.lights == 0),
            "lights_range": [min(c.lights for c in mine), max(c.lights for c in mine)],
        })
        for c in mine:
            mood = interior_light_moods.mood_of(moods or [], c.landblock, c.cells)
            row = {
                "prefab": c.prefab, "landblock": f"{c.landblock:04X}",
                "accepted": sources[id(c)],
                "position": [round(v, 2) for v in c.position], "yaw": c.yaw,
                "first_cell": f"{min(c.cells):08X}" if c.cells else "",
                "rooms": len(c.cells), "rooms_mismatch": len(c.cells) != usual_rooms,
                "lights": round(c.lights, 2), "floor": floor,
                "native_lights": dict(c.native_lights), "authored_lights": dict(c.authored_lights),
                "server_lights": {k: round(v, 2) for k, v in c.server_lights.items()},
                "occupancy": c.occupancy, "npcs": round(c.npcs, 2), "creatures": round(c.creatures, 2),
                "npc_names": [name for name, _ in c.npc_names.most_common(3)],
                "creature_names": [name for name, _ in c.creature_names.most_common(3)],
                "statics": c.statics,
                "furnishing_ratio": round(c.statics / furnished, 2) if furnished else None,
                "severity": severity[id(c)],
                "mood": mood,
                "slots": resolve_slots(c, mood == "gloomy"),
            }
            rows.append(row)
            if row["severity"]:
                flagged.append(row)
    flagged.sort(key=lambda r: (r["severity"] != "well_below", OCCUPANCY_ORDER[r["occupancy"]],
                                r["lights"] - r["floor"], r["prefab"]))
    return {"schema": "mattekar.prefab-light-inventory.v1", "prefabs": prefabs, "flagged": flagged, "copies": rows}


def resolve_slots(copy: Copy, gloomy: bool = False) -> dict:
    """Each light slot room of this copy, resolved offline: its light count against the minimum
    and every slot's state (#2927), in the copy's mood (#3091)."""
    result = {}
    for name, inputs in sorted(copy.slot_inputs.items()):
        room = inputs["room"]
        states, count = prefab_light_slots.resolve(room, inputs["lights"], inputs["props"], gloomy)
        minimum = room.gloomy_minimum if gloomy and room.gloomy_minimum is not None else room.minimum
        result[name] = {"lights": count, "minimum": minimum, "short": count < minimum, "states": states}
    return result


def slot_summary(result: dict) -> list[str]:
    """Markdown rows: per slot room, how many copies light a slot and which stay short."""
    rooms: dict = {}
    for row in result["copies"]:
        for name, room in row["slots"].items():
            entry = rooms.setdefault((row["prefab"], name), {"copies": 0, "filled": 0, "short": [], "blocked": 0})
            entry["copies"] += 1
            entry["filled"] += any(state == "lit" for state in room["states"].values())
            entry["blocked"] += sum(state == "blocked" for state in room["states"].values())
            if room["short"]:
                entry["short"].append(f"{row['landblock']} ({room['lights']}/{room['minimum']})")
    if not rooms:
        return []
    lines = ["", "## Light slots (#2927)", "",
             "Resolved offline from the slot table, blocking by each prop's model bounds as the runtime",
             "does (ac.PrefabLights lists the live result).", "",
             "| Prefab / room | Copies | Copies lighting a slot | Blocked slots | Still short |",
             "|---|---|---|---|---|"]
    for (prefab, name), entry in sorted(rooms.items()):
        lines.append(f"| {prefab} / {name} | {entry['copies']} | {entry['filled']} | {entry['blocked']} | "
                     f"{', '.join(entry['short']) or '-'} |")
    return lines


def _number(value) -> str:
    return "-" if value is None else f"{value:g}"


def markdown(result: dict) -> str:
    lines = ["# Authored prefab light inventory", "",
             "Light sources per copy: native lit furniture + authored forges + server lit objects.",
             "The prefab's own built-in torches are shared by every copy and not counted. The floor is",
             f"the dimmest accepted (reviewed) copy. Well below is under {WELL_BELOW_FRACTION:g}x the floor;",
             "slightly below copies are counted here and listed in inventory.json.", "",
             "| Prefab | Copies | Accepted | Floor | Well below (inhabited / empty / taken over) | Slightly below "
             "| No lights | Range |",
             "|---|---|---|---|---|---|---|---|"]
    for p in sorted(result["prefabs"], key=lambda p: (-p["well_below"], -p["slightly_below"])):
        split = p["well_below_by_occupancy"]
        lines.append(f"| {p['prefab']} | {p['copies']} | {p['accepted']} | "
                     f"{_number(p['floor'])} | {p['well_below']} "
                     f"({split.get('inhabited', 0)} / {split.get('empty', 0)} / {split.get('taken_over', 0)}) | "
                     f"{p['slightly_below']} | "
                     f"{p['no_lights']} | {_number(p['lights_range'][0])}-{_number(p['lights_range'][1])} |")
    lines += ["", "## Well below their prefab's floor", "",
              "| Prefab | Landblock | Cell | Occupancy | Lights / floor | Furnishing | NPCs | Creatures |",
              "|---|---|---|---|---|---|---|---|"]
    for r in (r for r in result["flagged"] if r["severity"] == "well_below"):
        furnishing = "-" if r["furnishing_ratio"] is None else f"{r['furnishing_ratio']:.2f}x"
        mismatch = " (room count differs)" if r["rooms_mismatch"] else ""
        lines.append(f"| {r['prefab']} | {r['landblock']} | {r['first_cell']}{mismatch} | {r['occupancy']} | "
                     f"{_number(r['lights'])} / {_number(r['floor'])} | {furnishing} | {', '.join(r['npc_names'])} | "
                     f"{', '.join(r['creature_names'])} |")
    unreviewed = [p["prefab"] for p in result["prefabs"] if p["floor"] is None]
    if unreviewed:
        lines += ["", "## No accepted copy (not flagged)", "", ", ".join(unreviewed)]
    lines += slot_summary(result)
    return "\n".join(lines) + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--art-lab", type=Path, required=True, help="mattekar-art-lab checkout")
    parser.add_argument("--assets", type=Path, default=DEFAULT_ASSETS, help="runtime placement exports")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--dat", type=Path, default=Path(os.environ.get("AC_DAT_DIR", REPO / "dat")))
    args = parser.parse_args()

    config = json.loads(PREFABS.read_text(encoding="ascii"))
    setup_lights = {int(k, 16) for k in json.loads((args.assets / "setup_lights.json").read_text())["setups"]}
    placements = list(read_placements(args.assets / "landblock_objects.bin"))
    exteriors = {int(p["exterior"], 16) for p in config["prefabs"]}
    words = sorted({word for word, model, _, _ in placements if model in exteriors})
    bounds = building_cells.model_bounds(building_cells.ensure(building_cells.DEFAULT_DIR, words, args.dat))
    envcells = with_contained_statics(read_envcells(args.assets / "landblock_envcells.bin"),
                                      read_object_cells(args.assets / "landblock_objects.bin",
                                                        args.assets / "landblock_object_cells.bin"))
    copies = survey(config, placements, envcells, setup_lights, load_contents(args.art_lab / CONTENTS),
                    prefab_light_slots.load_shipped(), bounds)
    result = report(config, copies, interior_light_moods.load_shipped())
    args.out.mkdir(parents=True, exist_ok=True)
    write_json_atomic(args.out / "inventory.json", result, indent=1, encoding="ascii", trailing_newline=True)
    (args.out / "inventory.md").write_text(markdown(result), encoding="ascii", errors="replace")
    well = sum(p["well_below"] for p in result["prefabs"])
    slightly = sum(p["slightly_below"] for p in result["prefabs"])
    print(f"{len(copies)} copies of {len(result['prefabs'])} prefabs; {well} well below their floor, "
          f"{slightly} slightly below -> {args.out}")


if __name__ == "__main__":
    main()
