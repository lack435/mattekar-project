"""prefab_markup: a prefab's rooms, openings, slot states and furniture occupancy across its copies."""
from __future__ import annotations

import json
import math
import struct
import tempfile
import unittest
from pathlib import Path

from tools.lighting import building_cells
from tools.lighting import prefab_light_inventory as inventory
from tools.lighting import prefab_light_slots as slots
from tools.lighting import prefab_markup as markup

ROOM, SIDE_ROOM = 0x0ABC0000, 0x0ABC0001
BOOKCASE = 0x01000001
LAMP = 0x02000002
CELL_AT = (10.0, 20.0, 0.0)
IDENTITY = (1.0, 0.0, 0.0, 0.0)
# A quarter turn about +Z (AC), which lays the bookcase's long model X along the room's Y.
QUARTER_TURN = (math.cos(math.pi / 4), 0.0, 0.0, math.sin(math.pi / 4))


def quad(corners, facing):
    """Two triangles over four UE-cm corners, wound so that their front faces `facing`."""
    gltf = [(x / 100, z / 100, y / 100) for x, y, z in corners]
    a, b, c = gltf[:3]
    u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
    cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    if cross[0] * facing[0] + cross[2] * facing[1] + cross[1] * facing[2] < 0:
        gltf.reverse()
    return gltf, [0, 1, 2, 0, 2, 3]


def write_cell_mesh(folder: Path, shape: int, quads) -> None:
    """A datpipe-shaped envcell glTF: one primitive of float positions and uint indices."""
    positions, indices = [], []
    for corners, facing in quads:
        points, order = quad(corners, facing)
        indices += [len(positions) + i for i in order]
        positions += points
    data = b"".join(struct.pack("<3f", *p) for p in positions) + struct.pack(f"<{len(indices)}I", *indices)
    name = f"envcell_0x{shape:08X}"
    (folder / f"{name}.bin").write_bytes(data)
    (folder / f"{name}.gltf").write_text(json.dumps({
        "buffers": [{"uri": f"{name}.bin", "byteLength": len(data)}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 12 * len(positions)},
                        {"buffer": 0, "byteOffset": 12 * len(positions), "byteLength": 4 * len(indices)}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3"},
                      {"bufferView": 1, "componentType": 5125, "count": len(indices), "type": "SCALAR"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
    }))


def ac_point(x: float, y: float, z: float) -> tuple[float, float, float]:
    """The landblock-local AC point (metres) of a prefab-local UE point (cm) in the fixture's cell."""
    return (CELL_AT[0] + x / 100, CELL_AT[1] - y / 100, CELL_AT[2] + z / 100)


class PrefabMarkupTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.assets = Path(folder.name)
        # A 4 x 4 m room, 3 m high, with a doorway under a lintel in its -X wall and a beam across
        # it; neither the lintel nor the beam stands on a floor.
        write_cell_mesh(self.assets, ROOM, [
            ([(-200, -200, 0), (200, -200, 0), (200, 200, 0), (-200, 200, 0)], (0, 0, 1)),
            ([(200, -200, 0), (200, 200, 0), (200, 200, 300), (200, -200, 300)], (-1, 0, 0)),
            ([(-200, -200, 0), (-200, -50, 0), (-200, -50, 300), (-200, -200, 300)], (1, 0, 0)),
            ([(-200, 50, 0), (-200, 200, 0), (-200, 200, 300), (-200, 50, 300)], (1, 0, 0)),
            ([(-200, -50, 220), (-200, 50, 220), (-200, 50, 300), (-200, -50, 300)], (1, 0, 0)),
            ([(-200, 200, 0), (200, 200, 0), (200, 200, 300), (-200, 200, 300)], (0, -1, 0)),
            ([(-200, -200, 0), (200, -200, 0), (200, -200, 300), (-200, -200, 300)], (0, 1, 0)),
            ([(-200, 0, 250), (200, 0, 250), (200, 0, 290), (-200, 0, 290)], (0, 1, 0)),
        ])
        table = {"schema": slots.SCHEMA, "prefabs": [{"name": "tavern", "rooms": [{
            "name": "hall", "cells": [f"0x{ROOM:08X}", f"0x{SIDE_ROOM:08X}"], "minimum": 1,
            "slots": [{"id": "torch", "kind": "wall_torch", "location": [199, 0, 160], "yaw": 90}]}]}]}
        self.slot_rooms = slots.load_table(json.dumps(table))
        # Two copies: one with a bookcase against the +X wall, under the torch; one empty.
        self.copies = [inventory.Copy("tavern", word, (0.0, 0.0, 0.0), 0, [(word << 16) | 0x0100, (word << 16) | 0x0101])
                       for word in (0xA9B4, 0xA9B5)]
        self.envcells = {
            (0xA9B4, 0x0100): (ROOM, CELL_AT, IDENTITY, [(BOOKCASE, ac_point(180, 0, 0), QUARTER_TURN)]),
            (0xA9B4, 0x0101): (SIDE_ROOM, CELL_AT, IDENTITY, []),
            (0xA9B5, 0x0100): (ROOM, CELL_AT, IDENTITY, []),
            (0xA9B5, 0x0101): (SIDE_ROOM, CELL_AT, IDENTITY, []),
        }
        door = [[-0.5, 2.0, 0.0], [0.5, 2.0, 0.0], [0.5, 2.0, 2.2], [-0.5, 2.0, 2.2]]
        window = [[-0.5, -2.0, 1.0], [0.5, -2.0, 1.0], [0.5, -2.0, 1.8], [-0.5, -2.0, 1.8]]
        self.building_cells = {
            "schema": building_cells.SCHEMA, "words": ["0xA9B4", "0xA9B5"],
            "blocks": {"0xA9B4": {"cells": [
                {"cell": "0x0100", "shape": f"0x{ROOM:08X}", "portals": [
                    {"polygon": 1, "other_cell": "0xFFFF", "outside": True, "vertices": door},
                    {"polygon": 3, "other_cell": "0xFFFF", "outside": True, "vertices": window},
                    {"polygon": 2, "other_cell": "0x0101", "outside": False,
                     "vertices": [[2.0, -1.0, 0.0], [2.0, 1.0, 0.0], [2.0, 1.0, 2.5], [2.0, -1.0, 2.5]]}]},
                {"cell": "0x0101", "shape": f"0x{SIDE_ROOM:08X}", "portals": []}]}},
            "models": {f"0x{BOOKCASE:08X}": {"min": [-1.0, -0.2, 0.0], "max": [1.0, 0.2, 2.2]},
                       # A lamp hung 3 m out from its origin.
                       f"0x{LAMP:08X}": {"min": [-3.2, -0.2, 0.0], "max": [-2.8, 0.2, 0.4]}},
        }

    def build(self, lit_models=frozenset()):
        return markup.markup({"name": "tavern", "exterior": "0x01000C17"}, self.copies, self.envcells,
                             self.building_cells, set(lit_models), set(), {}, self.slot_rooms, self.assets)

    def test_a_wall_a_bookcase_covers_in_one_copy_of_two_reads_half_covered_and_blocks_the_torch(self):
        document, _ = self.build()
        hall = document["rooms"][0]
        self.assertEqual(hall["name"], "hall")
        self.assertEqual(hall["copies"], 2)
        # The beam stands on no floor and the doorway splits the -X wall: five walls.
        self.assertEqual(len(hall["walls"]), 5)
        west = sorted((w["from"], w["to"]) for w in hall["walls"] if w["normal"] == [1.0, 0.0])
        self.assertEqual(west, [([-200.0, -200.0], [-200.0, -50.0]), ([-200.0, 50.0], [-200.0, 200.0])])
        covered = {tuple(w["from"]): w["covered"] for w in hall["walls"]}
        # The +X wall runs from (200, 200) to (200, -200); the bookcase spans y -100..100 there.
        [span] = covered[(200.0, 200.0)]
        self.assertEqual(span["share"], 0.5)
        self.assertTrue(50 <= span["from_cm"] <= 100 and 300 <= span["to_cm"] <= 350, span)
        self.assertEqual(sum(len(spans) for spans in covered.values()), 1)
        # The quarter turn lays the bookcase along the wall, from its model bounds.
        [bookcase] = hall["props"]
        self.assertEqual((bookcase["share"], bookcase["copies"]), (0.5, 1))
        self.assertEqual(bookcase["min"], [160.0, -100.0, 0.0])
        self.assertEqual(bookcase["max"], [200.0, 100.0, 220.0])
        [torch] = hall["slots"]
        self.assertEqual(torch["states"], {"lit": 0.5, "blocked": 0.5})
        self.assertEqual(hall["short_copies"], ["A9B4/0100 (0/1)"])

    def test_a_prefab_the_light_pass_lit_takes_its_familys_rooms(self):
        # The slot table names a generated family, not the prefab: its rooms still resolve by shape.
        table = {"schema": slots.SCHEMA, "prefabs": [{"name": "family-0ABC", "generated": True, "rooms": [{
            "name": "room-0000", "cells": [f"0x{ROOM:08X}"], "minimum": 1,
            "slots": [{"id": "torch-1", "kind": "wall_torch", "location": [199, 0, 160], "yaw": 90}]}]}]}
        self.slot_rooms = slots.load_table(json.dumps(table))
        document, _ = self.build()
        rooms = {room["name"]: room for room in document["rooms"]}
        self.assertEqual(set(rooms), {"room-0000", f"cell-{SIDE_ROOM:08X}"})
        self.assertEqual(rooms["room-0000"]["short_copies"], ["A9B4/0100 (0/1)"])

    def test_openings_lead_out_of_the_room_and_a_portal_inside_it_is_not_one(self):
        document, _ = self.build()
        door, window = document["rooms"][0]["openings"]
        self.assertEqual((door["kind"], door["to"], door["width_cm"]), ("door", "outside", 100.0))
        self.assertEqual(door["center"], [0.0, -200.0, 110.0])
        # An opening out with a sill above the floor is a window.
        self.assertEqual((window["kind"], window["center"]), ("window", [0.0, 200.0, 140.0]))
        self.assertEqual(document["reference_copy"], "A9B4/0100")

    def test_a_lit_prop_lights_from_its_origin_not_the_middle_of_its_box(self):
        table = {"schema": slots.SCHEMA, "prefabs": [{"name": "tavern", "rooms": [{
            "name": "hall", "cells": [f"0x{ROOM:08X}", f"0x{SIDE_ROOM:08X}"], "minimum": 2,
            "slots": [{"id": "torch", "kind": "wall_torch", "location": [199, 0, 160], "yaw": 90}]}]}]}
        self.slot_rooms = slots.load_table(json.dumps(table))
        # The lamp's origin is 1 m from the torch's flame, its box 3 m beyond that.
        self.envcells[(0xA9B5, 0x0100)] = (ROOM, CELL_AT, IDENTITY, [(LAMP, ac_point(70, 0, 200), IDENTITY)])
        document, _ = self.build({LAMP})
        self.assertEqual(document["rooms"][0]["slots"][0]["states"], {"blocked": 0.5, "suppressed": 0.5})

    def test_a_gallery_over_a_hall_gets_a_plan_per_level(self):
        floors = [{"z_cm": 0, "area_m2": 50.0}, {"z_cm": 350, "area_m2": 20.0}, {"z_cm": 100, "area_m2": 5.0}]
        self.assertEqual(markup.plan_levels(floors), [(0, -math.inf, 320.0), (350, 320.0, math.inf)])
        self.assertEqual(markup.plan_levels(floors[:1]), [(None, -math.inf, math.inf)])

    def test_the_plans_draw(self):
        try:
            import PIL  # noqa: F401
        except ImportError:
            self.skipTest("Pillow unavailable (the plans are an authoring aid)")
        _, plans = self.build()
        for file, title, triangles, view in plans:
            markup.draw_plan(self.assets / file, title, triangles, view)
            self.assertEqual((self.assets / file).read_bytes()[:8], b"\x89PNG\r\n\x1a\n")


if __name__ == "__main__":
    unittest.main()
