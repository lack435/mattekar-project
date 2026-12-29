"""prefab_light_inventory: rooms to buildings, light and occupant counts, and the accepted floor."""
from __future__ import annotations

import json
import re
import struct
import tempfile
import unittest
from pathlib import Path

from tools.lighting import interior_light_moods
from tools.lighting import prefab_light_inventory as inventory
from tools.lighting import prefab_light_slots as slots

REPO = Path(__file__).resolve().parents[2]
TAVERN = 0x01000C17
TAVERN_ROOM = 0x034E0000
LAMP = 0x020001BD
FORGE = 0x0200124B
CONFIG = {
    "prefabs": [{"name": "tavern", "exterior": "0x01000C17", "rooms": "0x034E"}],
    "reviewed": [{"prefab": "tavern", "landblock": "A9B4", "source": "Holtburg"}],
    "authored_light_props": {"0x0200124B": "CookingForge"},
}


def acpl(blocks: dict[int, list[tuple[int, tuple[float, float, float]]]]) -> bytes:
    table, body = b"", b""
    offset = 12 + 14 * len(blocks)
    for word, records in blocks.items():
        table += struct.pack("<HIQ", word, len(records), offset + len(body))
        # Placement ids number a block's records from 1, in order.
        for placement, (model, position) in enumerate(records, start=1):
            body += struct.pack("<II8f", placement, model, *position, 1.0, 0.0, 0.0, 0.0, 1.0)
    return struct.pack("<4sII", b"ACPL", 2, len(blocks)) + table + body


def acoc(records: list[tuple[int, int, int]]) -> bytes:
    """landblock_object_cells.bin: (word, cell index, placement id) per landblock static inside a cell."""
    return struct.pack("<4sII", b"ACOC", 1, len(records)) + b"".join(
        struct.pack("<HHI", word, cell, placement) for word, cell, placement in records)


def acec(blocks: dict[int, list[tuple[int, int, tuple[float, float, float], bool, list[int]]]]) -> bytes:
    table, body = b"", b""
    offset = 12 + 15 * len(blocks)
    for word, cells in blocks.items():
        table += struct.pack("<HIQB", word, len(cells), offset + len(body), 1)
        for index, shape, position, seen_outside, statics in cells:
            body += struct.pack("<HI7fHHB", index, shape, *position, 1.0, 0.0, 0.0, 0.0, len(statics), 1,
                                int(seen_outside))
            for static in statics:
                # A bare model id stands at the cell's origin; (model, position) places it.
                model, at = (static, position) if isinstance(static, int) else static
                body += struct.pack("<II8f", 1, model, *at, 1.0, 0.0, 0.0, 0.0, 1.0)
            body += struct.pack("<H", index) + struct.pack("<HI", 1, 0x08000001)
    return struct.pack("<4sII", b"ACEC", 5, len(blocks)) + table + body


def contents_row(cell: int, name: str, occupant: str = "", lit: int = 0, setup: str = "", slots: float = 1.0,
                 at: tuple[float, float, float] = (0.0, 0.0, 0.0)) -> dict:
    return {"cell": f"{cell:08X}", "name": name, "occupant": occupant, "lit": str(lit), "setup": setup,
            "slots": f"{slots:.2f}", "x": str(at[0]), "y": str(at[1]), "z": str(at[2])}


def slot_table(room: dict) -> str:
    return json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "tavern", "rooms": [room]}]})


class PrefabLightInventoryTest(unittest.TestCase):
    def run_survey(self, placements, envcells, contents=None, config=CONFIG, slot_rooms=None, prop_bounds=None):
        with tempfile.TemporaryDirectory() as directory:
            objects, cells = Path(directory) / "objects.bin", Path(directory) / "cells.bin"
            objects.write_bytes(acpl(placements))
            cells.write_bytes(acec(envcells))
            copies = inventory.survey(config, list(inventory.read_placements(objects)),
                                      list(inventory.read_envcells(cells)), {LAMP}, contents or {}, slot_rooms,
                                      prop_bounds)
        return inventory.report(config, copies)

    def test_the_offline_resolver_matches_the_shared_cases(self):
        # The C++ resolver runs the same file (AcPrefabLightSlotsTests.cpp).
        cases = json.loads((REPO / "tests/lighting/prefab_light_slot_cases.json").read_text(encoding="ascii"))["cases"]
        self.assertTrue(cases)
        for case in cases:
            with self.subTest(case["name"]):
                room = slots.load_table(slot_table(case["room"]))[0]
                props = [(tuple(p["min"]), tuple(p["max"])) for p in case["props"]]
                states, count = slots.resolve(room, [tuple(light) for light in case["lights"]], props,
                                              case.get("gloomy", False))
                self.assertEqual((states, count), (case["expected"], case["light_count"]))

    def test_each_copy_lights_the_slots_its_own_furniture_leaves_dark(self):
        # Holtburg has a lamp on the lantern slot's spot, so only the torch lights; the copy with bare
        # walls lights both. A creature's light and a far lit object count for nothing there.
        room = slots.load_table(slot_table({"name": "hall", "cells": ["0x034E0000"], "minimum": 2, "slots": [
            {"id": "lantern", "kind": "fixture", "setup": "0x020001BD", "priority": 0, "location": [300, 0, 300]},
            {"id": "torch", "kind": "wall_torch", "priority": 1, "location": [0, 0, 150]},
        ]}))
        holtburg, arwic = 0xA9B4, 0xC6A9
        placements = {holtburg: [(TAVERN, (10.0, 10.0, 0.0))], arwic: [(TAVERN, (50.0, 50.0, 0.0))]}
        envcells = {holtburg: [(0x100, TAVERN_ROOM, (10.0, 10.0, 0.0), True, [(LAMP, (13.0, 10.0, 3.0))])],
                    arwic: [(0x100, TAVERN_ROOM, (50.0, 50.0, 0.0), True, [])]}
        cell = 0xC6A90100
        contents = {cell: [contents_row(cell, "Fire Elemental", occupant="creature", lit=1, setup=f"0x{LAMP:08X}",
                                        at=(53.0, 50.0, 3.0))]}
        rows = {r["landblock"]: r["slots"]["hall"] for r in self.run_survey(placements, envcells, contents,
                                                                             slot_rooms=room)["copies"]}
        self.assertEqual(rows["A9B4"]["states"], {"torch": "lit", "lantern": "suppressed"})
        self.assertEqual(rows["C6A9"]["states"], {"torch": "lit", "lantern": "lit"})
        self.assertEqual([(r["lights"], r["short"]) for r in rows.values()], [(2, False), (2, False)])

    def test_a_lamp_listed_among_the_landblock_statics_lights_the_room_it_stands_in(self):
        # Retail lists some room lamps among the landblock's statics (#3088). The one standing in the
        # hall counts as the hall's own lamp: the lantern slot on its spot stays unlit. Without
        # landblock_object_cells.bin nothing says where it stands, so the slot lights.
        room = slots.load_table(slot_table({"name": "hall", "cells": ["0x034E0000"], "minimum": 2, "slots": [
            {"id": "lantern", "kind": "fixture", "setup": "0x020001BD", "priority": 0, "location": [300, 0, 300]},
            {"id": "torch", "kind": "wall_torch", "priority": 1, "location": [0, 0, 150]},
        ]}))
        placements = {0xA9B4: [(TAVERN, (10.0, 10.0, 0.0)), (LAMP, (13.0, 10.0, 3.0))]}
        envcells = {0xA9B4: [(0x100, TAVERN_ROOM, (10.0, 10.0, 0.0), True, [])]}
        for sidecar, lantern in ((acoc([(0xA9B4, 0x100, 2)]), "suppressed"), (None, "lit")):
            with self.subTest(lantern), tempfile.TemporaryDirectory() as directory:
                objects, cells = Path(directory) / "objects.bin", Path(directory) / "cells.bin"
                object_cells = Path(directory) / "landblock_object_cells.bin"
                objects.write_bytes(acpl(placements))
                cells.write_bytes(acec(envcells))
                if sidecar:
                    object_cells.write_bytes(sidecar)
                contained = inventory.read_object_cells(objects, object_cells)
                copies = inventory.survey(CONFIG, list(inventory.read_placements(objects)),
                                          list(inventory.with_contained_statics(inventory.read_envcells(cells),
                                                                                contained)),
                                          {LAMP}, {}, room)
                [row] = inventory.report(CONFIG, copies)["copies"]
                self.assertEqual(row["slots"]["hall"]["states"], {"torch": "lit", "lantern": lantern})
                self.assertEqual(row["native_lights"], {f"0x{LAMP:08X}": 1} if sidecar else {})

    def test_a_gloomy_copy_resolves_its_gloomy_slots(self):
        # Two copies of one hall: the abandoned one lights a torch only, the lived one both slots.
        room = slots.load_table(slot_table({"name": "hall", "cells": ["0x034E0000"], "minimum": 2, "gloomy_minimum": 1,
                                            "slots": [
            {"id": "lantern", "kind": "fixture", "setup": "0x020001BD", "priority": 0, "location": [300, 0, 300]},
            {"id": "torch", "kind": "wall_torch", "priority": 1, "location": [0, 0, 150], "gloomy": True},
        ]}))
        placements = {0xA9B4: [(TAVERN, (10.0, 10.0, 0.0))], 0xAFC6: [(TAVERN, (50.0, 50.0, 0.0))]}
        envcells = {0xA9B4: [(0x100, TAVERN_ROOM, (10.0, 10.0, 0.0), True, [])],
                    0xAFC6: [(0x100, TAVERN_ROOM, (50.0, 50.0, 0.0), True, [])]}
        moods = interior_light_moods.load_table(json.dumps({"schema": interior_light_moods.SCHEMA, "entries": [
            {"landblock": "0xAFC6", "mood": "gloomy"}]}))
        with tempfile.TemporaryDirectory() as directory:
            objects, cells = Path(directory) / "objects.bin", Path(directory) / "cells.bin"
            objects.write_bytes(acpl(placements))
            cells.write_bytes(acec(envcells))
            copies = inventory.survey(CONFIG, list(inventory.read_placements(objects)),
                                      list(inventory.read_envcells(cells)), {LAMP}, {}, room)
        rows = {r["landblock"]: r for r in inventory.report(CONFIG, copies, moods)["copies"]}
        self.assertEqual((rows["AFC6"]["mood"], rows["AFC6"]["slots"]["hall"]),
                         ("gloomy", {"lights": 1, "minimum": 1, "short": False,
                                     "states": {"lantern": "not_needed", "torch": "lit"}}))
        self.assertEqual(rows["A9B4"]["slots"]["hall"]["states"], {"lantern": "lit", "torch": "lit"})

    def test_a_long_prop_blocks_by_its_model_bounds_not_a_box_at_its_origin(self):
        # A bench 2 m long whose origin is at its far end, 1.5 m from the torch: its bounds reach
        # under the torch, a box around its origin would not.
        bench = 0x01000B00
        room = slots.load_table(slot_table({"name": "hall", "cells": ["0x034E0000"], "minimum": 1, "slots": [
            {"id": "torch", "kind": "wall_torch", "priority": 0, "location": [0, 0, 150]}]}))
        placements = {0xA9B4: [(TAVERN, (10.0, 10.0, 0.0))]}
        envcells = {0xA9B4: [(0x100, TAVERN_ROOM, (10.0, 10.0, 0.0), True, [(bench, (11.5, 10.0, 0.0))])]}
        bounds = {bench: ((-2.0, -0.2, 0.0), (0.0, 0.2, 2.5))}
        for prop_bounds, state in ((bounds, "blocked"), ({}, "lit")):
            with self.subTest(state):
                [row] = self.run_survey(placements, envcells, slot_rooms=room, prop_bounds=prop_bounds)["copies"]
                self.assertEqual(row["slots"]["hall"]["states"], {"torch": state})

    def test_the_offline_loader_rejects_what_the_runtime_rejects(self):
        # The same malformed rooms Mattekar.Lighting.PrefabLightSlots.Table rejects, plus an inverted clearance.
        bad = [
            {"slots": [{"id": "a", "kind": "lamp", "location": [0, 0, 0]}]},
            {"slots": [{"id": "a", "kind": "fixture", "location": [0, 0, 0]}]},
            {"cells": ["0x1", "0x1"], "slots": []},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0]}]},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0]},
                       {"id": "a", "kind": "wall_torch", "location": [1, 0, 0]}]},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0],
                        "clearance": {"min": [0, 0, 10], "max": [10, 10, 0]}}]},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0], "gloomy": "false"}]},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0], "rock": 1}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x020001BC", "location": [0, 0, 0], "rock": True}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x02000081", "location": [0, 0, 0], "chain": "very-long"}]},
            {"slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0], "chain": "long"}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x020001BC", "location": [0, 0, 0], "chain": "long"}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x020001BC", "location": [0, 0, 0], "fixing": "rope"}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x02000081", "location": [0, 0, 0], "fixing": "chain"}]},
            {"slots": [{"id": "a", "kind": "fixture", "setup": "0x02000081", "location": [0, 0, 0], "warm": True}]},
            {"gloomy_minimum": "1", "slots": []},
            {"gloomy_minimum": -1, "slots": []},
            {"gloomy_minimum": 1.5, "slots": []},
            {"gloomy_minimum": 2147483648, "slots": []},
        ]
        for override in bad:
            room = {"name": "r", "cells": ["0x1"], "minimum": 1, **override}
            with self.subTest(override), self.assertRaises((ValueError, KeyError)):
                slots.load_table(slot_table(room))
        twins = {"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [
            {"name": "r", "cells": ["0x1"], "minimum": 1, "slots": []},
            {"name": "r", "cells": ["0x2"], "minimum": 1, "slots": []}]}]}
        with self.assertRaises(ValueError):
            slots.load_table(json.dumps(twins))
        marked = {"schema": slots.SCHEMA, "prefabs": [{"name": "p", "generated": "false", "rooms": []}]}
        with self.assertRaises(ValueError):
            slots.load_table(json.dumps(marked))

    def test_the_shipped_slot_table_loads(self):
        rooms = slots.load_shipped()
        self.assertTrue(rooms)
        # A room may claim native-lit cells without additions, or carry only exposure.
        self.assertTrue(all(room.minimum >= 0 and (room.cells or room.finish_cells) for room in rooms))

    def test_only_the_named_copy_is_accepted_and_a_global_replacement_elsewhere_is_not(self):
        # Two copies share the reviewed landblock; `at` accepts only the vetted one. A copy in
        # another town got the same art through the global route but was never looked at.
        word, other = 0xB598, 0xC6A9
        placements = {word: [(TAVERN, (36.0, 35.0, 0.0)), (TAVERN, (35.0, 156.0, 0.0))],
                      other: [(TAVERN, (50.0, 50.0, 0.0))]}
        envcells = {word: [(0x100, TAVERN_ROOM, (38.0, 35.0, 0.0), True, [LAMP, LAMP]),
                           (0x101, TAVERN_ROOM, (37.0, 156.0, 0.0), True, [LAMP])],
                    other: [(0x100, TAVERN_ROOM, (52.0, 50.0, 0.0), True, [])]}
        config = dict(CONFIG, reviewed=[{"prefab": "tavern", "landblock": "B598", "at": [36.4, 35.0],
                                          "source": "#2169"}])
        result = self.run_survey(placements, envcells, config=config)
        self.assertEqual((result["prefabs"][0]["accepted"], result["prefabs"][0]["floor"]), (1, 2))
        self.assertEqual(sorted((r["landblock"], r["lights"], r["severity"]) for r in result["flagged"]),
                         [("B598", 1, "below"), ("C6A9", 0, "well_below")])
        # Only well-below copies are listed one by one; the slightly-below one is counted.
        text = inventory.markdown(result)
        self.assertIn("| tavern | C6A9 |", text)
        self.assertNotIn("| tavern | B598 |", text)

    def test_a_copy_with_fewer_lights_than_the_accepted_one_is_flagged_inhabited_first(self):
        holtburg, arwic, ruin = 0xA9B4, 0xC6A9, 0x1234
        placements = {holtburg: [(TAVERN, (10.0, 10.0, 0.0))], arwic: [(TAVERN, (50.0, 50.0, 0.0))],
                      ruin: [(TAVERN, (90.0, 90.0, 0.0))]}
        envcells = {
            holtburg: [(0x100, TAVERN_ROOM, (12.0, 10.0, 0.0), True, [LAMP, LAMP, FORGE]),
                       (0x101, TAVERN_ROOM | 1, (10.0, 14.0, 0.0), True, [])],
            arwic: [(0x100, TAVERN_ROOM, (52.0, 50.0, 0.0), True, [FORGE]),
                    (0x101, TAVERN_ROOM | 1, (50.0, 54.0, 0.0), True, [])],
            ruin: [(0x100, TAVERN_ROOM, (92.0, 90.0, 0.0), True, []),
                   (0x101, TAVERN_ROOM | 1, (90.0, 94.0, 0.0), True, [])],
        }
        contents = {
            0xC6A90100: [contents_row(0xC6A90100, "Barkeep", occupant="npc")],
            0x12340101: [contents_row(0x12340101, "Drudge", occupant="creature", slots=2.5)],
        }
        result = self.run_survey(placements, envcells, contents)
        summary = result["prefabs"][0]
        self.assertEqual((summary["copies"], summary["accepted"], summary["floor"]), (3, 1, 3))
        self.assertEqual([(r["landblock"], r["occupancy"], r["lights"]) for r in result["flagged"]],
                         [("C6A9", "inhabited", 1), ("1234", "taken_over", 0)])

    def test_server_lights_count_only_when_lit_with_a_lit_setup(self):
        word = 0xA9B4
        placements = {word: [(TAVERN, (10.0, 10.0, 0.0))]}
        envcells = {word: [(0x100, TAVERN_ROOM, (12.0, 10.0, 0.0), True, [])]}
        cell = 0xA9B40100
        contents = {cell: [contents_row(cell, "Torch", lit=1, setup=f"0x{LAMP:08X}"),
                           contents_row(cell, "Unlit Torch", lit=0, setup=f"0x{LAMP:08X}"),
                           contents_row(cell, "Glow Gem", lit=1, setup="0x02000001")]}
        row = self.run_survey(placements, envcells, contents)["copies"][0]
        self.assertEqual((row["lights"], row["server_lights"]), (1, {"Torch": 1.0}))

    def test_rooms_go_to_their_own_building_and_enclosed_or_distant_cells_are_ignored(self):
        word = 0xA9B4
        placements = {word: [(TAVERN, (10.0, 10.0, 0.0)), (TAVERN, (40.0, 10.0, 0.0))]}
        envcells = {word: [(0x100, TAVERN_ROOM, (12.0, 10.0, 0.0), True, [LAMP]),
                           (0x101, TAVERN_ROOM, (38.0, 10.0, 0.0), True, []),
                           (0x102, TAVERN_ROOM, (40.0, 12.0, -6.0), False, [LAMP]),
                           (0x103, TAVERN_ROOM, (150.0, 150.0, 0.0), True, [LAMP])]}
        rows = sorted(self.run_survey(placements, envcells)["copies"], key=lambda r: r["position"])
        self.assertEqual([(r["rooms"], r["lights"]) for r in rows], [(1, 1), (1, 0)])

    def test_a_prefab_with_no_accepted_copy_flags_nothing(self):
        word = 0x1234
        placements = {word: [(TAVERN, (10.0, 10.0, 0.0))]}
        envcells = {word: [(0x100, TAVERN_ROOM, (12.0, 10.0, 0.0), True, [])]}
        result = self.run_survey(placements, envcells)
        self.assertIsNone(result["prefabs"][0]["floor"])
        self.assertEqual(result["flagged"], [])
        self.assertIn("No accepted copy", inventory.markdown(result))

    def test_authored_light_props_mirror_the_runtime_roles(self):
        # Mirror check: the hand-maintained id list must equal the C++ roles that count as a room's
        # light (forge heat plus explicit fixture roles; a hearth's glow does not count).
        header = (REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcAuthoredPropPolicy.h").read_text()
        lit_roles = set(re.findall(r"Value == ERole::(\w+)",
                                   header[header.index("HasForgeHeat"):header.index("IsHearth")]))
        service = (REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcPrefabLightService.cpp").read_text()
        source_policy = service[service.index("bool UAcPrefabLightService::IsLightSource"):]
        source_policy = source_policy[:source_policy.index("\n}")]
        lit_roles.update(re.findall(r"==\s*AcAuthoredProp::ERole::(\w+)", source_policy))
        entries = re.findall(r"\{(0x[0-9A-Fa-f]{8}), ERole::(\w+)\}", header[header.index("RoleEntries[] ="):])
        ids = {int(h, 16): role for h, role in entries if role in lit_roles}
        config = json.loads(inventory.PREFABS.read_text(encoding="ascii"))
        self.assertEqual({int(k, 16): v for k, v in config["authored_light_props"].items()}, ids)

    def test_chandelier_setups_mirror_the_runtime_role(self):
        # Mirror check: the setups a slot's chain may hang (#4281) are the C++ Chandelier role's (its GfxObj aside).
        header = (REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcAuthoredPropPolicy.h").read_text()
        entries = re.findall(r"\{(0x[0-9A-Fa-f]{8}), ERole::(\w+)\}", header[header.index("RoleEntries[] ="):])
        ids = {int(h, 16) for h, role in entries if role == "Chandelier"}
        self.assertEqual(slots.CHANDELIER_SETUPS, {i for i in ids if i >> 24 == 0x02})
        # And the setups a slot's fixing may hold (#10175) are the WallLantern role's.
        ids = {int(h, 16) for h, role in entries if role == "WallLantern"}
        self.assertEqual(slots.WALL_LANTERN_SETUPS, {i for i in ids if i >> 24 == 0x02})


if __name__ == "__main__":
    unittest.main()
