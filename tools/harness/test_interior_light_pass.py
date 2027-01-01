"""interior_light_pass: rooms from cell portals, the recipe's slots, and the canonical table it writes (#3091)."""
from __future__ import annotations

import json
import math
import re
import tempfile
import unittest
from pathlib import Path

from tools.lighting import interior_light_pass as lp
from tools.lighting import prefab_light_slots as slots

RECIPE = lp.load_recipe()


def square_room(side_cm: float = 600.0, ceiling_cm: float = 300.0, shapes=(0x0ABC0000,)) -> lp.Room:
    """A side x side room on floor 0 centred on the origin, four standing walls facing in, a flat ceiling."""
    half = side_cm / 2
    room = lp.Room(0x0ABC, tuple(shapes), floor_z=0.0, area_m2=round(side_cm * side_cm / 1e4, 2),
                   centroid=(0.0, 0.0), ceiling_share=1.0)
    corners = [(-half, -half), (half, -half), (half, half), (-half, half)]
    for (ax, ay), (bx, by) in zip(corners, corners[1:] + corners[:1]):
        nx, ny = -(by - ay) / side_cm, (bx - ax) / side_cm  # left of a->b, counter-clockwise: inward
        room.walls.append({"from": [ax, ay], "to": [bx, by], "normal": [nx, ny], "z": [0.0, ceiling_cm],
                           "length_cm": side_cm})
        # The wall's own faces, which hold the lights mounted on it (backed).
        room.faces += [(((ax, ay, 0.0), (bx, by, 0.0), (bx, by, ceiling_cm)), (nx, ny, 0.0)),
                       (((ax, ay, 0.0), (bx, by, ceiling_cm), (ax, ay, ceiling_cm)), (nx, ny, 0.0))]
    room.ceiling_triangles = [(((-half, -half, ceiling_cm), (half, -half, ceiling_cm), (half, half, ceiling_cm)), (0, 0, -1)),
                              (((-half, -half, ceiling_cm), (half, half, ceiling_cm), (-half, half, ceiling_cm)), (0, 0, -1))]
    room.floor_triangles = [(((-half, -half, 0.0), (half, -half, 0.0), (half, half, 0.0)), (0, 0, 1)),
                            (((-half, -half, 0.0), (half, half, 0.0), (-half, half, 0.0)), (0, 0, 1))]
    return room


def kinds(entry: dict) -> list:
    return [slot.get("setup") or slot["kind"] for slot in entry["slots"]]


class ProposeTest(unittest.TestCase):
    def propose(self, room, gloomy_room=False, blocked=lambda slot: 0.0, recipe=RECIPE, heritage="aluvian"):
        return lp.propose(room, lp.wall_stations(room, [], recipe["walls"]), gloomy_room, recipe, blocked, None, heritage)

    def test_a_medium_room_hangs_a_lantern_and_lines_its_walls_with_iron_lanterns(self):
        entry = self.propose(square_room(600.0))
        self.assertEqual((entry["minimum"], entry["gloomy_minimum"]), (1, 1))
        self.assertEqual(entry["slots"][0]["id"], "lantern")
        # The ring hangs a chain and its plate under the ceiling (#10209).
        self.assertEqual(entry["slots"][0]["location"], [0.0, 0.0, 268.0])
        self.assertEqual(entry["slots"][0]["fixing"], "ceiling_chain")
        walls = [slot for slot in entry["slots"] if slot["id"].startswith("wall-")]
        self.assertTrue(walls and all(slot["setup"] == "0x020001BC" and not slot.get("gloomy") for slot in walls))
        # Each faces out of its wall and stands its bracket off it, as the slot editor mounts one.
        for slot in walls:
            x, y, z = slot["location"]
            nx, ny, _ = slots.rotate_yaw((0.0, 1.0, 0.0), slot["yaw"])
            self.assertAlmostEqual(-(x * nx + y * ny), 300.0 - 48.0, places=3)
            self.assertEqual((z, slot["fixing"]), (230.0, "bracket"))
        # Every slot loads in the runtime's own rule.
        slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))

    def test_a_room_too_low_for_a_chain_lights_its_walls_only(self):
        # A cottage's entry (250 cm): a hanging lantern would stand in its doorway at head height (#10209).
        entry = self.propose(square_room(600.0, ceiling_cm=265.0))
        self.assertNotIn("lantern", [slot["id"] for slot in entry["slots"]])
        self.assertEqual(entry["slots"][0]["fixing"], "bracket")

    def test_a_hand_lantern_stands_in_for_the_hanging_one(self):
        # A tent's canvas holds no chain: its lantern hangs on the pole (#10209).
        hand = {"shape": "0x0ABC0000", "setup": "0x020001BD", "location": [0, 55, 230], "yaw": 0, "fixing": "bracket"}
        entry = self.propose(square_room(600.0), recipe={**RECIPE, "hand_lanterns": [hand]})
        self.assertEqual([slot["location"] for slot in entry["slots"] if slot["id"] == "lantern"], [[0, 55, 230]])
        self.assertNotIn("shape", entry["slots"][0])
        other = self.propose(square_room(600.0), recipe={**RECIPE, "hand_lanterns": [{**hand, "shape": "0x0ABC0009"}]})
        self.assertEqual(other["slots"][0]["location"], [0.0, 0.0, 268.0])

    def test_hand_torches_stand_in_for_the_ones_the_rule_picks(self):
        # A stable's torches burn on the posts facing its aisle, a leaning stone wall's from its rock (#10209).
        hand = [{"shape": "0x0ABC0000", "location": [0, 11, 130], "yaw": 0},
                {"shape": "0x0ABC0000", "location": [90, 0, 167], "yaw": 90, "rock": True}]
        entry = self.propose(square_room(600.0), recipe={**RECIPE, "hand_torches": hand})
        torches = [slot for slot in entry["slots"] if slot["kind"] == "wall_torch"]
        self.assertEqual([(slot["location"], slot.get("rock", False)) for slot in torches], [([0, 11, 130], False), ([90, 0, 167], True)])
        [room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))
        for gloomy, expected in ((True, ["torch-1"]), (False, ["lantern"])):
            with self.subTest(gloomy=gloomy):
                states, _count = slots.resolve(room, [], [], gloomy=gloomy)
                self.assertEqual([slot_id for slot_id, state in states.items() if state == "lit"], expected)

    def test_a_gloomy_copy_above_grade_lights_torches_and_a_lived_one_lanterns(self):
        entry = self.propose(square_room(2000.0, ceiling_cm=600.0))
        [room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))
        kit = {slot.id: slot.setup if slot.kind == "fixture" else slot.kind for slot in room.slots}
        for gloomy, expected in ((False, {0x02000081, 0x020001BC}), (True, {"wall_torch"})):
            states, count = slots.resolve(room, [], [], gloomy=gloomy)
            with self.subTest(gloomy=gloomy):
                self.assertEqual({kit[slot_id] for slot_id, state in states.items() if state == "lit"}, expected)
                self.assertEqual(count, entry["gloomy_minimum"] if gloomy else entry["minimum"])

    def test_a_hand_rule_sets_the_rooms_count_lived_in_or_gloomy(self):
        # The blacksmith's barn: one light whatever its size or mood (room_overrides).
        barn = square_room(2000.0, ceiling_cm=600.0, shapes=(0x0ABC0004, 0x0ABC0008))
        recipe = {**RECIPE, "room_overrides": {"0x0ABC0008": {"lights": 1}}}
        entry = lp.propose(barn, lp.wall_stations(barn, [], recipe["walls"]), False, recipe, lambda slot: 0.0,
                           lp.room_lights(barn, recipe), "aluvian")
        self.assertEqual((entry["minimum"], entry["gloomy_minimum"]), (1, 1))
        self.assertEqual(self.propose(barn)["minimum"], 3)  # the size rule, without the hand rule
        self.assertEqual(lp.room_lights(barn, recipe), 1)
        self.assertIsNone(lp.room_lights(square_room(), recipe))
        for bad in (0, "1", True, 1.5):
            path = Path(self.tmp) / "recipe.json"
            path.write_text(json.dumps({**RECIPE, "room_overrides": {"0x0ABC0004": {"lights": bad}}}), encoding="ascii")
            with self.subTest(bad), self.assertRaises(ValueError):
                lp.load_recipe(path)

    def test_caves_rock_unlit_and_torches_are_hand_rules_by_family(self):
        recipe = {**RECIPE, "caves": {"0x0ABC": {}}, "rock": {"0x0ABD": {}}, "unlit": {"0x0ABE": {}}, "torches": {"0x0AC0": {}}}
        self.assertEqual([lp.family_rule(family, recipe) for family in (0x0ABC, 0x0ABD, 0x0ABE, 0x0AC0, 0x0ABF)],
                         ["caves", "rock", "unlit", "torches", None])
        path = Path(self.tmp) / "recipe.json"
        for bad in ({"caves": {"0xabc": {}}}, {"rock": {"0x0ABC0000": {}}}, {"unlit": {"0ABC": {}}},
                    {"rock": {"0x0ABC": {}}, "unlit": {"0x0ABC": {}}}):
            path.write_text(json.dumps({**RECIPE, "caves": {}, "rock": {}, "unlit": {}, **bad}), encoding="ascii")
            with self.subTest(bad), self.assertRaises(ValueError):
                lp.load_recipe(path)

    @staticmethod
    def quad(a, b, c, d, normal):
        return [((a, b, c), normal), ((a, c, d), normal)]

    def test_a_wall_light_must_fit_and_mounts_lower_under_a_sloped_roof(self):
        # A wall at y = -300 facing +y, and a roof sloping up from 200 cm at the wall to 400 cm two
        # metres in: a torch at its 160 cm would bury its top in the roof.
        room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
        room.faces = (self.quad((-300, -300, 0), (300, -300, 0), (300, -300, 300), (-300, -300, 300), (0, 1, 0)) +
                      self.quad((-300, -300, 200), (300, -300, 200), (300, -100, 400), (-300, -100, 400), (0, 0.707, -0.707)))
        station = {"x": 0.0, "y": -300.0, "normal": (0.0, 1.0), "top": 300.0}
        torch = RECIPE["torch"]
        self.assertFalse(lp.fits(room, lp.wall_slot(room, station, torch)))
        mounted = lp.mount(room, station, torch)
        self.assertEqual(mounted["location"][2], 120.0)
        self.assertIsNone(lp.mount(room, station, {**torch, "min_height_cm": 150}))

    def test_a_torch_held_from_rock_hangs_on_overhanging_rock_and_nothing_else_cuts_it(self):
        # Rock through (0, -300, 160) leaning 15 degrees into the room: 40 cm above a flush torch it
        # stands 11 cm proud, inside the torch's clearance (family-03F2 room-0003).
        def rock_at(y, degrees=15.0, across=0.0):
            lean, turn = math.radians(degrees), math.radians(across)
            normal = (math.sin(turn) * math.cos(lean), math.cos(turn) * math.cos(lean), -math.sin(lean))
            corners = [(x, y + (z - 160) * math.tan(lean) / math.cos(turn) - x * math.tan(turn), z) for x, z in ((-300, 0), (300, 0), (300, 400), (-300, 400))]
            return self.quad(*corners, normal)

        room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
        room.faces = rock_at(-300)
        flush = {"kind": "wall_torch", "location": [0.0, -300.0, 160.0], "yaw": 0}
        held = {**flush, "location": [0.0, -300.0 + lp.ROCK_STANDOFF_CM, 160.0], "rock": True}
        self.assertFalse(lp.fits(room, flush))  # the backplated torch would bury its plate in the rock
        self.assertTrue(lp.fits(room, held))
        # Held flush to the rock, the overhang reaches its flame.
        self.assertFalse(lp.fits(room, {**flush, "rock": True}))
        # Stood off only 9 cm, the flame's widest reach (7.4 cm about its axis near the tip, the shader's
        # bend and tongue) still meets the overhang.
        self.assertFalse(lp.fits(room, {**held, "location": [0.0, -291.0, 160.0]}))
        # Only the rock it hangs on: a buttress beside it still cuts the clearance, as does rock in
        # front of the torch, rock leaning more than 20 degrees, and rock turned across the torch so its
        # flame grazes it (29 degrees around, leaning 20).
        room.faces = rock_at(-300) + self.quad((10, -300, 0), (10, -200, 0), (10, -200, 400), (10, -300, 400), (-1, 0, 0))
        self.assertFalse(lp.fits(room, held))
        for faces in (rock_at(-280), rock_at(-300, 25.0), rock_at(-300, 20.0, 29.0)):
            room.faces = faces
            self.assertFalse(lp.fits(room, held))

    def test_a_cave_mounts_torches_held_from_rock(self):
        room = square_room(600.0)
        station = lp.wall_stations(room, [], RECIPE["walls"])[0]
        plain = lp.wall_slot(room, station, RECIPE["torch"])
        self.assertNotIn("rock", plain)
        room.rock = True
        held = lp.wall_slot(room, station, RECIPE["torch"])
        self.assertTrue(held["rock"])
        self.assertAlmostEqual(math.dist(held["location"][:2], plain["location"][:2]), lp.ROCK_STANDOFF_CM)

    def test_a_wall_light_is_mounted_only_where_the_wall_backs_it(self):
        # A wall at y = -300 facing +y with an opening from 100 to 240 cm (#3279): the station on its
        # foot line holds no torch, since nothing stands behind the plate at any height it may take.
        def room_with(opening):
            room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
            spans = [(0, 100), (240, 300)] if opening else [(0, 300)]
            room.faces = [face for low, high in spans
                          for face in self.quad((-300, -300, low), (300, -300, low), (300, -300, high), (-300, -300, high), (0, 1, 0))]
            return room
        station = {"x": 0.0, "y": -300.0, "normal": (0.0, 1.0), "top": 300.0}
        torch, lantern = RECIPE["torch"], RECIPE["heritages"]["aluvian"]["wall_lantern"]
        self.assertIsNotNone(lp.mount(room_with(False), station, torch))
        self.assertIsNone(lp.mount(room_with(True), station, torch))
        self.assertIsNotNone(lp.mount(room_with(False), station, lantern))
        self.assertIsNone(lp.mount(room_with(True), station, lantern))

    def test_a_plated_torch_takes_a_wall_off_plumb_but_not_one_that_buries_or_leaves_its_plate(self):
        # A wall through (0, -300) at the torch's 160 cm, leaning by `degrees` (positive: into the room).
        def room_leaning(degrees):
            lean = math.tan(math.radians(degrees))
            room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
            normal = (0.0, math.cos(math.radians(degrees)), -math.sin(math.radians(degrees)))
            room.faces = self.quad(*[(x, -300 + (z - 160) * lean, z) for x, z in ((-300, 0), (300, 0), (300, 300), (-300, 300))], normal)
            return room
        slot = {"kind": "wall_torch", "location": [0.0, -300.0, 160.0], "yaw": 0}
        torch = RECIPE["torch"]
        for degrees, held in ((0, True), (3, True), (-8, True), (10, False), (-15, False)):
            with self.subTest(degrees):
                self.assertEqual(lp.backed(room_leaning(degrees), slot, torch), held)

    def test_a_wall_light_stays_under_the_buildings_roof(self):
        # A cell wall at y = -300 standing 4 m tall, under a shell roof rising 45 degrees into the room
        # from `eave` cm over the wall (its outside faces up): the cell alone fits a torch anywhere on
        # it, but the roof drawn over the cell is what the player sees (the lantern on the shingles).
        wall = self.quad((-400, -300, 0), (400, -300, 0), (400, -300, 400), (-400, -300, 400), (0, 1, 0))
        station = {"x": 0.0, "y": -300.0, "normal": (0.0, 1.0), "top": 400.0}
        torch = RECIPE["torch"]

        def room_under(eave: float, rise: float = 400.0) -> lp.Room:
            room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
            slope = (0.0, -rise, 400.0)
            length = sum(v * v for v in slope) ** 0.5
            shell = self.quad((-400, -400, eave - rise / 4), (400, -400, eave - rise / 4), (400, 0, eave + rise * 3 / 4),
                              (-400, 0, eave + rise * 3 / 4), tuple(v / length for v in slope))
            lp.measure_room(room, wall, RECIPE, shell=shell)
            room.faces = wall
            return room

        # The roof is high: the torch hangs at its 160 cm as the cell alone would have it.
        self.assertEqual(lp.mount(room_under(300.0), station, torch)["location"][2], 160.0)
        # The roof meets the wall at 220 cm: the torch's top would pierce it, so it mounts lower.
        self.assertEqual(lp.mount(room_under(220.0), station, torch)["location"][2], 140.0)
        # The roof meets the wall at 150 cm: no height down to the kit's 110 cm fits under it.
        self.assertIsNone(lp.mount(room_under(150.0), station, torch))
        # A shallow roof 20 cm over the floor misses the kit's box entirely; the torch still stands
        # outside, above it. A roof under the floor (a porch below an upstairs room) does not count.
        self.assertFalse(lp.fits(room_under(20.0, rise=10.0), lp.wall_slot(room_under(20.0, rise=10.0), station, torch)))
        self.assertTrue(lp.fits(room_under(-50.0, rise=10.0), lp.wall_slot(room_under(-50.0, rise=10.0), station, torch)))
        # A roof under only part of the kit's footprint (its edge 5 cm to the side of the slot, below
        # the box) still puts that part outside.
        edge = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
        lp.measure_room(edge, wall, RECIPE, shell=self.quad((5, -400, 100), (400, -400, 100), (400, 0, 100), (5, 0, 100), (0, 0, 1)))
        edge.faces = wall
        self.assertFalse(lp.fits(edge, lp.wall_slot(edge, station, torch)))
        # The same with the roof's corner poking under the middle of the footprint's edge: no corner
        # of the footprint, nor its origin, stands over it.
        corner = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
        lp.measure_room(corner, wall, RECIPE, shell=[(((0, -278, 100), (60, -320, 100), (60, -236, 100)), (0, 0, 1))])
        corner.faces = wall
        self.assertFalse(lp.fits(corner, lp.wall_slot(corner, station, torch)))

    def test_the_count_follows_the_floor_a_person_stands_up_on(self):
        # 1 light per 90 m2 of standing floor, at most 3. An 18 m square attic (324 m2) whose eaves
        # bring the roof under 180 cm over half its floor stands on 162 m2: 2 lights, not the cap.
        attic = square_room(1800.0, ceiling_cm=600.0)
        self.assertEqual(self.propose(attic)["minimum"], 3)
        floor = [(((-900, -900, 0), (900, -900, 0), (900, 900, 0)), (0, 0, 1)),
                 (((-900, -900, 0), (900, 900, 0), (-900, 900, 0)), (0, 0, 1))]
        eaves = self.quad((-900, -900, 100), (0, -900, 100), (0, 900, 100), (-900, 900, 100), (0, 0, -1))
        ridge = self.quad((0, -900, 300), (900, -900, 300), (900, 900, 300), (0, 900, 300), (0, 0, -1))
        measured = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(measured, floor, RECIPE, building=floor + eaves + ridge)
        self.assertEqual(measured.headroom_share, 0.5)
        attic.headroom_share = measured.headroom_share
        self.assertEqual(self.propose(attic)["minimum"], 2)
        self.assertEqual(self.propose(square_room(900.0))["minimum"], 1)
        # A dais 40 cm up over half the floor is still the room's floor (within its level), measured
        # from its own top: under a 250 cm ceiling the whole room has headroom.
        dais = [(((0, -900, 40), (900, -900, 40), (900, 900, 40)), (0, 0, 1)),
                (((0, -900, 40), (900, 900, 40), (0, 900, 40)), (0, 0, 1))]
        lower = [(((-900, -900, 0), (0, -900, 0), (0, 900, 0)), (0, 0, 1)),
                 (((-900, -900, 0), (0, 900, 0), (-900, 900, 0)), (0, 0, 1))]
        ceiling = self.quad((-900, -900, 250), (900, -900, 250), (900, 900, 250), (-900, 900, 250), (0, 0, -1))
        hall = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(hall, lower + dais, RECIPE, building=lower + dais + ceiling)
        self.assertEqual(hall.headroom_share, 1.0)
        # A room sunk 80 cm below the house (03DE, #3655): the shell's underside crosses it at 80 cm
        # but roofs nothing inside; the same shell's low eaves still do.
        sunken = [(((-900, -900, -80), (900, -900, -80), (900, 900, -80)), (0, 0, 1)),
                  (((-900, -900, -80), (900, 900, -80), (-900, 900, -80)), (0, 0, 1))]
        base = self.quad((-900, -900, 0), (900, -900, 0), (900, 900, 0), (-900, 900, 0), (0, 0, -1))
        roof = self.quad((-900, -900, 400), (900, -900, 400), (900, 900, 400), (-900, 900, 400), (0, 0, -1))
        cellar = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(cellar, sunken, RECIPE, building=sunken + base + roof, shell=base + roof)
        self.assertEqual(cellar.headroom_share, 1.0)
        eaves = self.quad((-900, -900, 60), (0, -900, 60), (0, 900, 60), (-900, 900, 60), (0, 0, -1))
        lp.measure_room(cellar, sunken, RECIPE, building=sunken + base + eaves + roof, shell=base + eaves + roof)
        self.assertEqual(cellar.headroom_share, 0.5)

    def test_a_wall_light_keeps_clear_of_a_ramp_under_it_and_never_mounts_on_a_slope(self):
        # A wall at y = -300 facing +y over a floor at 0, and under the station a neighbouring cell's
        # stair ramp rising from 0 cm at y = 0 to 150 cm against the wall (#3117).
        wall = self.quad((-400, -300, 0), (400, -300, 0), (400, -300, 400), (-400, -300, 400), (0, 1, 0))
        floor = self.quad((-400, -300, 0), (400, -300, 0), (400, 300, 0), (-400, 300, 0), (0, 0, 1))
        rise = (0.0, 150.0, 300.0)
        length = sum(v * v for v in rise) ** 0.5
        ramp = self.quad((-100, -300, 150), (100, -300, 150), (100, 0, 0), (-100, 0, 0), tuple(v / length for v in rise))
        station = {"x": 0.0, "y": -300.0, "normal": (0.0, 1.0), "top": 400.0}
        torch = RECIPE["torch"]
        room = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(room, wall + floor, RECIPE, building=wall + floor + ramp)
        room.faces = wall + floor
        # At its 160 cm the torch's foot would be 10 cm over the ramp: it mounts higher, at the first
        # 10 cm step that leaves 60 cm open over the ramp under its box (the ramp reaches 147.5 cm
        # under the box's wall-side edge; the box starts 25 cm under the torch).
        self.assertFalse(lp.clear_below(room, lp.wall_slot(room, station, torch)))
        self.assertEqual(lp.mount(room, station, torch)["location"][2], 240.0)
        # The floor alone never blocks it, even at the kit's lowest height.
        plain = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(plain, wall + floor, RECIPE)
        plain.faces = wall + floor
        self.assertTrue(lp.clear_below(plain, lp.wall_slot(plain, station, torch, torch["min_height_cm"])))
        self.assertEqual(lp.mount(plain, station, torch)["location"][2], 160.0)
        # A 42 degree slope rising from the station is no wall: nothing mounts on it or is backed by it.
        slope = lp.Room(0x0ABC, (0x0ABC0000,))
        slope.faces = self.quad((-400, -300, 0), (400, -300, 0), (400, 30, 300), (-400, 30, 300), (0.0, 0.67, 0.74))
        self.assertIsNone(lp.mount(slope, station, torch))
        # Raised only over a ledge: the same wall with a window under the torch's height gains none.
        window = lp.Room(0x0ABC, (0x0ABC0000,))
        window.faces = (self.quad((-400, -300, 0), (400, -300, 0), (400, -300, 100), (-400, -300, 100), (0, 1, 0)) +
                        self.quad((-400, -300, 240), (400, -300, 240), (400, -300, 400), (-400, -300, 400), (0, 1, 0)))
        self.assertIsNone(lp.mount(window, station, torch))

    def test_a_wall_light_mounts_on_a_leaning_wall_where_it_stands(self):
        # A wall leaning in about 13 degrees (as family 03BF's do): its foot at y = -300, its top
        # (300 cm) at y = -230. At the lantern's 230 cm the wall stands at y = -246.3, and the
        # bracket is 48 cm off that, not off the foot.
        room = lp.Room(0x0ABC, (0x0ABC0000,), floor_z=0.0)
        room.faces = self.quad((-300, -300, 0), (300, -300, 0), (300, -230, 300), (-300, -230, 300), (0, 0.97, -0.23))
        station = {"x": 0.0, "y": -300.0, "normal": (0.0, 1.0), "top": 300.0}
        slot = lp.wall_slot(room, station, RECIPE["heritages"]["aluvian"]["wall_lantern"])
        self.assertAlmostEqual(slot["location"][1], -300 + 230 * 70 / 300 + 48, places=1)
        self.assertTrue(lp.fits(room, slot))

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = self._tmp.name

    def tearDown(self):
        self._tmp.cleanup()

    def test_heritage_picks_the_kits_and_none_lights_torches_only(self):
        hall = square_room(1000.0, ceiling_cm=600.0)
        # This ceiling is too high for the hanging kit; retain Gharundim wall lanterns.
        gharundim = self.propose(hall, heritage="gharundim")
        self.assertEqual(set(kinds(gharundim)), {"0x02000372", "wall_torch"})
        # No listed heritage: wall torches only, and they carry the lived-in count as well.
        plain = self.propose(hall, heritage=None)
        self.assertEqual(set(kinds(plain)), {"wall_torch"})
        [room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [plain]}]}))
        self.assertEqual(slots.resolve(room, [], [], gloomy=False)[1], plain["minimum"])

    def test_gharundim_hangs_its_own_lantern_with_room_for_the_upward_body(self):
        entry = self.propose(square_room(600.0, ceiling_cm=300.0), heritage="gharundim")
        hanging = entry["slots"][0]
        self.assertEqual(hanging["setup"], "0x0200032E")
        self.assertEqual(hanging["location"], [0.0, 0.0, 240.0])
        self.assertLess(hanging["location"][2] + hanging["clearance"]["max"][2], 300.0)
        self.assertNotIn("0x020001BD", kinds(entry))
        gloomy = self.propose(square_room(600.0), heritage="gharundim", gloomy_room=True)
        self.assertEqual(set(kinds(gloomy)), {"wall_torch"})

    def test_a_buildings_heritage_is_the_one_its_own_lamps_say_most(self):
        def copy_with(*models):
            return lp.Copy(0x1234, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0), cells={0x12340100: 0x0ABC0000},
                           statics={0x12340100: [(model, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0)) for model in models]})
        terrace = [copy_with(0x02000372, 0x02000372, 0x020001BC), copy_with(0x02000372)]
        self.assertEqual(lp.heritage_of(terrace, RECIPE), "gharundim")
        self.assertEqual(lp.heritage_of([copy_with(0x0200032E)], RECIPE), "gharundim")
        self.assertEqual(lp.heritage_of([copy_with(0x020001BD, 0x02000106)], RECIPE), "aluvian")
        self.assertIsNone(lp.heritage_of([copy_with(0x020005D9)], RECIPE))

    def test_a_large_room_with_a_high_ceiling_takes_one_chandelier(self):
        entry = self.propose(square_room(1000.0, ceiling_cm=600.0))
        self.assertEqual(kinds(entry).count("0x02000081"), 1)
        self.assertEqual(entry["slots"][0]["location"], [0.0, 0.0, 420.0])
        self.assertEqual(entry["minimum"], 1)

    def test_below_grade_takes_the_torch_kit_at_half_the_count(self):
        entry = self.propose(square_room(1000.0, ceiling_cm=600.0), gloomy_room=True)
        self.assertNotIn("gloomy_minimum", entry)
        self.assertEqual(entry["minimum"], 1)
        self.assertEqual(set(kinds(entry)), {"wall_torch"})
        self.assertTrue(all(slot["gloomy"] for slot in entry["slots"]))

    def test_a_spot_furniture_blocks_in_most_copies_is_not_used(self):
        # Furniture along the south wall (y = -300) in every copy: no wall light goes there.
        entry = self.propose(square_room(600.0), blocked=lambda slot: 1.0 if slot["location"][1] < -200 else 0.0)
        self.assertTrue(all(slot["location"][1] > -200 for slot in entry["slots"]))

    def test_clear_spots_close_together_still_meet_the_rooms_count(self):
        # Furniture blocks every wall but 2 m of the south one (052C room-0000, #3271): the spots left
        # stand closer than min_spacing_cm, so the spread draws them closer to reach the count.
        def blocked(slot):
            x, y = slot["location"][0], slot["location"][1]
            return 0.0 if y < -500 and -100 <= x <= 100 else 1.0
        entry = self.propose(square_room(1600.0), blocked=blocked, heritage=None)
        torches = [slot for slot in entry["slots"] if slot["kind"] == "wall_torch"]
        self.assertGreaterEqual(len(torches), entry["minimum"])
        self.assertGreaterEqual(entry["minimum"], 2)

    def test_a_legacy_torch_stays_as_a_required_slot(self):
        recipe = {**RECIPE, "legacy_torches": [{"shape": "0x0ABC0000", "location": [-299, 0, 155], "yaw": -90}]}
        entry = self.propose(square_room(600.0), recipe=recipe)
        legacy = [slot for slot in entry["slots"] if slot.get("required")]
        self.assertEqual([(s["kind"], s["location"], s["gloomy"]) for s in legacy], [("wall_torch", [-299, 0, 155], True)])

    def test_a_tall_room_lights_its_height_in_tiers(self):
        # The 03EB fortification tower (#3640): 64 m2 asks for one light, but its walls stand 14.8 m.
        tower = square_room(800.0, ceiling_cm=1480.0)
        entry = self.propose(tower)
        self.assertEqual((entry["minimum"], entry["gloomy_minimum"]), (3, 3))
        heights = {slot["id"]: slot["location"][2] for slot in entry["slots"] if slot["id"].startswith("tier-")}
        self.assertEqual(heights, {"tier-1-wall": 680.0, "tier-2-wall": 1130.0, "tier-1-torch": 610.0, "tier-2-torch": 1060.0})
        [room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))
        # Each mood lights its first ground light, then its tiers, before any more ground lights.
        for gloomy, expected in ((False, {"wall-1", "tier-1-wall", "tier-2-wall"}),
                                 (True, {"torch-1", "tier-1-torch", "tier-2-torch"})):
            states, count = slots.resolve(room, [], [], gloomy=gloomy)
            with self.subTest(gloomy=gloomy):
                self.assertEqual({slot_id for slot_id, state in states.items() if state == "lit"}, expected)
                self.assertEqual(count, 3)
        # Torches only (no heritage kit, or a torches family): its tiers are torches, lived in or gloomy.
        torches = self.propose(square_room(800.0, ceiling_cm=1480.0), heritage=None)
        self.assertEqual(torches["minimum"], 3)
        self.assertEqual([slot["id"] for slot in sorted(torches["slots"], key=lambda s: s["priority"])][:3],
                         ["torch-1", "tier-1-torch", "tier-2-torch"])

    def test_a_gloomy_copy_keeps_a_floor_torch_when_only_tier_torches_mount(self):
        # A chandelier hall whose walls stop at 6 m: no wall lantern fits a tier there, a torch does.
        hall = square_room(900.0, ceiling_cm=1480.0)
        for wall in hall.walls:
            wall["z"][1] = 600.0
        entry = self.propose(hall)
        ranked = [slot["id"] for slot in sorted(entry["slots"], key=lambda s: s["priority"])]
        self.assertEqual(ranked[:3], ["chandelier", "torch-1", "tier-1-torch"])
        self.assertEqual((entry["minimum"], entry["gloomy_minimum"]), (3, 2))
        [room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))
        for gloomy, expected in ((False, {"chandelier", "torch-1", "tier-1-torch"}), (True, {"torch-1", "tier-1-torch"})):
            states, _ = slots.resolve(room, [], [], gloomy=gloomy)
            self.assertEqual({slot_id for slot_id, state in states.items() if state == "lit"}, expected)

    def test_a_blocked_tier_stands_in_at_its_own_height(self):
        tower = square_room(800.0, ceiling_cm=1480.0)
        stations = lp.wall_stations(tower, [], RECIPE["walls"])
        entry = lp.propose(tower, stations, False, RECIPE, lambda slot: 0.0, None, None)
        at = {slot["id"]: slot["location"] for slot in entry["slots"]}
        # This copy's furniture blocks the first tier (a tall rack) and the spare ground torch.
        props = [(box_around(at["tier-1-torch"])[0], (*box_around(at["tier-1-torch"])[1][:2], 900.0)), box_around(at["torch-2"])]
        lp.add_fallbacks(tower, entry, stations, RECIPE, {}, [([], props, "lived", [])])
        [fallback] = [slot for slot in entry["slots"] if slot["id"].startswith("fallback-")]
        self.assertGreaterEqual(fallback["location"][2], at["tier-1-torch"][2] - RECIPE["tiers"]["slack_cm"])

    def test_a_tier_needs_the_height_and_a_wall_to_hold_it(self):
        # Under a 7 m ceiling a tier at 6.8 m would sit within a metre of it: none.
        self.assertFalse([s for s in self.propose(square_room(800.0, ceiling_cm=700.0))["slots"] if s["id"].startswith("tier-")])
        # A tall room whose walls stop at 3 m (a gallery over a low arcade) has no wall up there.
        arcade = square_room(800.0, ceiling_cm=1480.0)
        for wall in arcade.walls:
            wall["z"][1] = 300.0
        entry = self.propose(arcade)
        self.assertFalse([s for s in entry["slots"] if s["id"].startswith("tier-")])
        self.assertEqual(entry["minimum"], 1)

    def test_a_small_or_open_air_room_gets_nothing(self):
        self.assertIsNone(self.propose(square_room(150.0)))
        open_air = square_room(600.0)
        open_air.ceiling_share = 0.2
        self.assertIsNone(self.propose(open_air))


class KitTorchesTest(unittest.TestCase):
    """#3640: the wall torches an authored kit mounts itself are lights the room already has."""

    BEAM = 0x01002D1C

    def test_a_kit_torch_counts_as_the_rooms_light_at_its_flame(self):
        room = lp.Room(0x054F, (0x054F0000,))
        copy = lp.Copy(0x0B70, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0), cells={0x0B700118: 0x054F0000},
                       statics={0x0B700118: [(self.BEAM, (1.0, 2.0, 0.0), (1.0, 0.0, 0.0, 0.0))]})
        flames = lp.kit_lights(room, copy, RECIPE)
        # The first mount (0, 29.5, -405) and the flame 28 cm out and 58 cm up, on a beam 1 m east
        # and 2 m north (AC), prefab-local (UE: -y).
        self.assertEqual(len(flames), 2)
        self.assertEqual([round(v, 3) for v in flames[0]], [100.0, -142.5, -347.0])
        # Another room's cells take none of them.
        self.assertEqual(lp.kit_lights(lp.Room(0x054F, (0x054F0001,)), copy, RECIPE), [])
        # Enough of them light the room: no generated slot is needed.
        tower = square_room(800.0, ceiling_cm=1480.0)
        entry = lp.propose(tower, lp.wall_stations(tower, [], RECIPE["walls"]), False, RECIPE, lambda slot: 0.0, None, None)
        [slot_room] = slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))
        states, _ = slots.resolve(slot_room, flames + flames, [], False)
        self.assertNotIn("lit", states.values())

    def test_the_recipe_mirrors_the_kits_mounts(self):
        source = lp.REPO / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private"
        number = r"\s*(-?[\d.]+)\s*"
        mount = re.compile(rf"FTransform\(\s*FRotator\(\s*0\s*,{number},\s*0\s*\)\s*,\s*FVector\({number},{number},{number}\)\s*\)")
        found = {}
        for name, side in (("AcCastleFortifications", "statics"), ("AcCragstoneStructures", "cells")):
            text = (source / f"{name}.cpp").read_text(encoding="ascii")
            body = re.search(rf"{name}::TorchMounts\s*\([^)]*\)\s*\{{(.*?)^\}}", text, re.S | re.M).group(1)
            key = f"0x{re.search(r'!=\s*0x([0-9A-Fa-f]{8})', body).group(1).upper()}"
            found.setdefault(side, {})[key] = [{"yaw": float(m[0]), "location": [float(v) for v in m[1:]]}
                                               for m in mount.findall(body)]
            # Mirror the tapered-wall mount's scalar identity, slope and position.
            tapered = re.search(r"Identity == 0x([0-9A-Fa-f]{8}).*?MakeFromYZ\(FVector\(0, -1, -([\d.]+) / ([\d.]+)\).*?FVector\(" +
                                number + "," + number + "," + number + r"\)", body, re.S)
            if tapered:
                identity, numerator, denominator, *location = tapered.groups()
                found[side]["0x" + identity] = [{"yaw": 180.0, "location": [float(v) for v in location],
                    "inward_normal": [0, -1, -float(numerator) / float(denominator)]}]
        recipe = {side: {key: [{"yaw": float(m["yaw"]), "location": [float(v) for v in m["location"]]} for m in mounts]
                         for key, mounts in table.items()} for side, table in RECIPE["kit_torches"].items()}
        for side, table in RECIPE["kit_torches"].items():
            for key, mounts in table.items():
                for entry, mount_data in zip(recipe[side][key], mounts):
                    if "inward_normal" in mount_data:
                        entry["inward_normal"] = mount_data["inward_normal"]
        self.assertEqual(found, recipe)
        header = (source / "AcPrefabLightSlots.h").read_text(encoding="ascii")
        flame = re.search(rf"AcWallTorchFlameOffset\s*\({number},{number},{number}\)", header)
        self.assertEqual(tuple(float(v) for v in flame.groups()), slots.WALL_TORCH_FLAME_CM)

    def test_tapered_entry_torch_counts_at_its_actual_flame(self):
        room = lp.Room(0x03E2, (0x03E20015,))
        copy = lp.Copy(0x1D13, (0, 0, 0), (1, 0, 0, 0), cells={0x1D130119: 0x03E20015})
        [flame] = lp.kit_lights(room, copy, RECIPE)
        for actual, expected in zip(flame, (-220, 294.0550593102158, 225.5212996001649)):
            self.assertAlmostEqual(actual, expected, places=6)


def box_around(location, half_cm: float = 60.0) -> tuple:
    """A tall prop standing over a slot's spot: it blocks the slot by the runtime's rule."""
    x, y, _ = location
    return ((x - half_cm, y - half_cm, 0.0), (x + half_cm, y + half_cm, 250.0))


class FallbackTest(unittest.TestCase):
    """A copy whose furniture blocks the wall slot it needs gets a fallback (#3259)."""

    def setUp(self):
        self.room = square_room(600.0)
        self.stations = lp.wall_stations(self.room, [], RECIPE["walls"])

    def resolve(self, entry, props, mood="lived"):
        return slots.resolve(lp.to_slot_room(entry), [], props, mood == "gloomy")

    def test_a_blocked_only_torch_gets_a_clear_torch_ranked_last(self):
        # A cave cell with one wall spot the spread found: no spare (family-03F2 room-0001).
        torch = lp.mount(self.room, self.stations[0], RECIPE["torch"])
        entry = {"name": "room-0000", "cells": ["0x0ABC0000"], "minimum": 1,
                 "slots": [{"id": "torch-1", "priority": 2, **torch, "gloomy": True}]}
        cluttered, bare = [box_around(torch["location"])], []
        lp.add_fallbacks(self.room, entry, self.stations, RECIPE, {}, [([], bare, "lived", []), ([], cluttered, "gloomy", [])])
        [fallback] = [slot for slot in entry["slots"] if slot["id"].startswith("fallback-")]
        self.assertEqual((fallback["kind"], fallback["gloomy"], fallback["priority"]), ("wall_torch", True, 3))
        states, count = self.resolve(entry, cluttered, "gloomy")
        self.assertEqual((states["torch-1"], states[fallback["id"]], count), ("blocked", "lit", 1))
        # A copy its slot already lights never reaches the fallback.
        states, _ = self.resolve(entry, bare)
        self.assertEqual((states["torch-1"], states[fallback["id"]]), ("lit", "not_needed"))
        slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [entry]}]}))

    def test_a_blocked_lantern_stands_in_with_a_lantern_so_the_moods_keep_their_kits(self):
        # A lived room's only slot is an iron lantern: a gloomy copy lights it too (no gloomy slots),
        # so a torch fallback would turn every gloomy copy's lantern into a torch (family-03F2 room-0003).
        kit = RECIPE["heritages"]["aluvian"]["wall_lantern"]
        lantern = lp.mount(self.room, self.stations[0], kit)
        entry = {"name": "room-0000", "cells": ["0x0ABC0000"], "minimum": 1, "gloomy_minimum": 1,
                 "slots": [{"id": "wall-1", "priority": 2, **lantern}]}
        cluttered = [box_around(lantern["location"])]
        lp.add_fallbacks(self.room, entry, self.stations, RECIPE, RECIPE["heritages"]["aluvian"],
                         [([], cluttered, "gloomy", [])])
        [fallback] = [slot for slot in entry["slots"] if slot["id"].startswith("fallback-")]
        self.assertEqual((fallback["setup"], fallback.get("gloomy")), (kit["setup"], None))
        states, count = self.resolve(entry, cluttered, "gloomy")
        self.assertEqual((states["wall-1"], states[fallback["id"]], count), ("blocked", "lit", 1))
        # A gloomy copy with the lantern clear still lights it, not a torch.
        states, _ = self.resolve(entry, [], "gloomy")
        self.assertEqual((states["wall-1"], states[fallback["id"]]), ("lit", "not_needed"))

    def test_a_stand_in_takes_the_side_its_copy_has_not_lit(self):
        # A4B4: both of the entrance's torches blocked, and the copy's other rooms lit on one side, so
        # the stand-in goes to the dark side rather than beside the blocked torch.
        torch = lp.mount(self.room, self.stations[0], RECIPE["torch"])
        x, y = torch["location"][0], torch["location"][1]
        beside = lp.stand_in(self.room, self.stations, torch, RECIPE["torch"], [box_around(torch["location"])])
        self.assertLess(math.dist((beside["location"][0], beside["location"][1]), (x, y)), 150.0)
        lit_near = [(x, y, 160.0)]
        away = lp.stand_in(self.room, self.stations, torch, RECIPE["torch"], [box_around(torch["location"])], lit_near)
        self.assertGreater(math.dist((away["location"][0], away["location"][1]), (x, y)), 600.0)

    def test_nothing_stands_in_where_every_spot_is_blocked(self):
        torch = lp.mount(self.room, self.stations[0], RECIPE["torch"])
        entry = {"name": "room-0000", "cells": ["0x0ABC0000"], "minimum": 1,
                 "slots": [{"id": "torch-1", "priority": 2, **torch, "gloomy": True}]}
        everywhere = [((-400.0, -400.0, 0.0), (400.0, 400.0, 250.0))]
        lp.add_fallbacks(self.room, entry, self.stations, RECIPE, {}, [([], everywhere, "lived", [])])
        self.assertEqual([slot["id"] for slot in entry["slots"]], ["torch-1"])


class RoomsTest(unittest.TestCase):
    @staticmethod
    def floor(z):
        return [(((-300, -300, z), (300, -300, z), (300, 300, z)), (0, 0, 1)),
                (((-300, -300, z), (300, 300, z), (-300, 300, z)), (0, 0, 1))]

    def test_cells_join_across_a_doorway_on_one_level_never_across_a_floor_link(self):
        word = 0x1234
        copy = lp.Copy(word, (10.0, 10.0, 0.0), (1.0, 0.0, 0.0, 0.0),
                       cells={(word << 16) | 0x100: 0x0ABC0000, (word << 16) | 0x101: 0x0ABC0001,
                              (word << 16) | 0x102: 0x0ABC0002})
        doorway = [[3.0, -0.5, 0.0], [3.0, 0.5, 0.0], [3.0, 0.5, 2.2], [3.0, -0.5, 2.2]]
        hatch = [[0.0, 0.0, 3.0], [1.0, 0.0, 3.0], [1.0, 1.0, 3.0], [0.0, 1.0, 3.0]]
        records = {(word << 16) | 0x100: {"portals": [{"outside": False, "other_cell": "0x0101", "vertices": doorway},
                                                      {"outside": False, "other_cell": "0x0102", "vertices": hatch}]}}
        levels = {0x0ABC0000: self.floor(0), 0x0ABC0001: self.floor(10), 0x0ABC0002: self.floor(300)}
        rooms = lp.group_rooms(0x0ABC, [copy], records, levels.get, 50)
        self.assertEqual(sorted(room.shapes for room in rooms), [(0x0ABC0000, 0x0ABC0001), (0x0ABC0002,)])

    def test_a_room_open_to_its_rafters_takes_them_as_its_ceiling(self):
        # A cottage room whose ceiling is a hatch into a floorless roof void: a gable rising from
        # eaves at 3 m (x = +-300) to a ridge at 7 m (x = 0).
        word = 0x1234
        copy = lp.Copy(word, (10.0, 10.0, 0.0), (1.0, 0.0, 0.0, 0.0),
                       cells={(word << 16) | 0x100: 0x0ABC0000, (word << 16) | 0x101: 0x0ABC0001})
        hatch = [[-3.0, -3.0, 3.0], [3.0, -3.0, 3.0], [3.0, 3.0, 3.0], [-3.0, 3.0, 3.0]]
        records = {(word << 16) | 0x100: {"portals": [{"outside": False, "other_cell": "0x0101", "vertices": hatch}]}}
        roof = [(((-300, -300, 300), (0, -300, 700), (0, 300, 700)), (0.8, 0, -0.6)),
                (((-300, -300, 300), (0, 300, 700), (-300, 300, 300)), (0.8, 0, -0.6)),
                (((0, -300, 700), (300, -300, 300), (300, 300, 300)), (-0.8, 0, -0.6)),
                (((0, -300, 700), (300, 300, 300), (0, 300, 700)), (-0.8, 0, -0.6))]
        meshes = {0x0ABC0000: self.floor(0), 0x0ABC0001: roof}
        [room] = [r for r in lp.group_rooms(0x0ABC, [copy], records, meshes.get, 50) if 0x0ABC0000 in r.shapes]
        overhead = [t for shape in lp.open_above(room, [copy], records, meshes.get) for t in meshes[shape]]
        lp.measure_room(room, meshes[0x0ABC0000], RECIPE, overhead)
        self.assertEqual(room.ceiling_share, 1.0)
        # Halfway up the slope the roof is at 5 m, not at its 3 m eave.
        self.assertAlmostEqual(lp.ceiling_above(room, -150.0, 0.0), 500.0)
        # A steep lean-to over a quarter of a courtyard roofs its footprint, not its slope's area
        # (about three times more): the courtyard stays open to the sky.
        steep = (-0.95, 0, -0.32)
        lean_to = [(((150, -300, 750), (300, -300, 300), (300, 300, 300)), steep),
                   (((150, -300, 750), (300, 300, 300), (150, 300, 750)), steep)]
        courtyard = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(courtyard, meshes[0x0ABC0000], RECIPE, lean_to)
        self.assertEqual(courtyard.ceiling_share, 0.25)
        # A face too steep to be a ceiling still roofs the spot under it, and so does an upstairs
        # floor in another cell of the building: only open sky leaves a spot open.
        a_frame = [(((-300, -300, 300), (0, -300, 1500), (0, 300, 1500)), (0.97, 0, -0.24)),
                   (((-300, -300, 300), (0, 300, 1500), (-300, 300, 300)), (0.97, 0, -0.24)),
                   (((0, -300, 1500), (300, -300, 300), (300, 300, 300)), (-0.97, 0, -0.24)),
                   (((0, -300, 1500), (300, 300, 300), (0, 300, 1500)), (-0.97, 0, -0.24))]
        hall = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(hall, meshes[0x0ABC0000], RECIPE, building=meshes[0x0ABC0000] + a_frame)
        self.assertEqual(hall.ceiling_share, 1.0)
        landing = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(landing, meshes[0x0ABC0000], RECIPE, building=meshes[0x0ABC0000] + self.floor(400))
        self.assertEqual(landing.ceiling_share, 1.0)
        # A face exactly at the clearance roofs the spot; a floor narrower than the 50 cm lattice is
        # still sampled (at its centroids), not taken for fully roofed.
        at_clearance = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(at_clearance, meshes[0x0ABC0000], RECIPE, building=meshes[0x0ABC0000] + self.floor(200))
        self.assertEqual(at_clearance.ceiling_share, 1.0)
        sliver = [(((0, 0, 0), (20, 0, 0), (20, 10000, 0)), (0, 0, 1)), (((0, 0, 0), (20, 10000, 0), (0, 10000, 0)), (0, 0, 1))]
        narrow = lp.Room(0x0ABC, (0x0ABC0000,))
        lp.measure_room(narrow, sliver, RECIPE, building=sliver)
        self.assertEqual(narrow.ceiling_share, 0.0)
        # An upstairs room seen through the same hatch has a floor: it is not this room's ceiling.
        meshes[0x0ABC0001] = roof + self.floor(300)
        self.assertEqual(lp.open_above(room, [copy], records, meshes.get), [])


class ChamberTest(unittest.TestCase):
    """#10452: a hallway behind a doorway stayed dark, as the lights of the hall it joins met the count of both."""

    WORD = 0x1234
    HALL, CHAMBER = 0x0ABC0000, 0x0ABC0001
    LAMP = 0x02000001

    def scene(self, opening_m: float, lamps=(None,)):
        """A hall and a chamber east of it on one level, a wall with an opening between them; one copy for each
        lamp, the cell its own lamp stands in."""
        half = opening_m / 2
        portal = [[3.0, -half, 0.0], [3.0, half, 0.0], [3.0, half, 2.2], [3.0, -half, 2.2]]
        copies, records = [], {}
        for index, lamp in enumerate(lamps):
            word = self.WORD + index
            hall, chamber = (word << 16) | 0x100, (word << 16) | 0x101
            position = (6.0, 0.0, 1.0) if lamp == self.CHAMBER else (0.0, 0.0, 1.0)
            statics = {chamber if lamp == self.CHAMBER else hall: [(self.LAMP, position, (1.0, 0.0, 0.0, 0.0))]} if lamp else {}
            copies.append(lp.Copy(word, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0),
                                  cells={hall: self.HALL, chamber: self.CHAMBER}, statics=statics))
            records[hall] = {"portals": [{"outside": False, "other_cell": "0x0101", "vertices": portal}]}

        def floor(x):
            corners = [(x - 300.0, -300.0, 0.0), (x + 300.0, -300.0, 0.0), (x + 300.0, 300.0, 0.0), (x - 300.0, 300.0, 0.0)]
            return [((corners[0], corners[1], corners[2]), (0, 0, 1)), ((corners[0], corners[2], corners[3]), (0, 0, 1))]

        edge = half * 100.0
        wall = [(((300.0, side * edge, 0.0), (300.0, side * 300.0, 0.0), (300.0, side * 300.0, 300.0)), (-1.0, 0.0, 0.0))
                for side in (-1, 1)]
        ceiling = [(tuple((x, y, 300.0) for x, y, _z in face), (0, 0, -1)) for face, _normal in floor(600.0)]
        triangles = {self.HALL: floor(0.0) + wall, self.CHAMBER: floor(600.0) + ceiling}
        inputs = {"cell_records": records, "triangles": triangles.get, "contents": {}, "setup_lights": set(),
                  "lit_models": {self.LAMP}, "bounds": {self.LAMP: ((-0.1, -0.1, -0.1), (0.1, 0.1, 0.1))}}
        room = square_room(shapes=(self.HALL, self.CHAMBER))
        entry = lp.propose(room, lp.wall_stations(room, [], RECIPE["walls"]), False, RECIPE, lambda slot: 0.0, 1, None)
        return room, entry, [(copy, *lp.room_facts(room, copy, inputs, RECIPE), "lived") for copy in copies], inputs

    def dark(self, *scene):
        return lp.dark_chambers(*self.scene(*scene), RECIPE)

    def test_a_dark_chamber_behind_a_doorway_is_parted_from_its_hall(self):
        self.assertEqual(self.dark(1.2), [(self.CHAMBER,)])
        self.assertEqual(self.dark(1.2, (self.HALL,)), [(self.CHAMBER,)], "the hall's own lamp is not the chamber's")

    def test_open_floor_and_a_lit_chamber_are_not(self):
        self.assertEqual(self.dark(1.2, (self.CHAMBER,)), [(self.HALL,)], "here the hall is the dark one")
        self.assertEqual(self.dark(4.0), [])

    def test_an_alcove_a_near_lamp_shines_into_is_not(self):
        room, _entry, [(copy, lights, _props, _mood)], inputs = self.scene(2.8, (self.HALL,))
        self.assertLess(lp.lit_share((self.CHAMBER,), room, inputs["triangles"], lights), 0.9, "7 m away")
        self.assertEqual(lp.lit_share((self.CHAMBER,), room, inputs["triangles"], [(250.0, 0.0, 200.0)]), 1.0)
        self.assertEqual(lp.lit_share((self.CHAMBER,), room, inputs["triangles"], [(250.0, 290.0, 200.0)]), 0.0,
                         "the wall stands between")

    def test_a_chamber_stays_where_parting_it_would_light_another_lamp_of_the_hall(self):
        # The second copy's lamp in the chamber meets the count of both; alone, the hall would light one more.
        self.assertEqual(self.dark(1.2, (None, self.CHAMBER)), [])


class ShellTest(unittest.TestCase):
    def test_only_a_building_placement_at_the_copys_frame_is_its_shell(self):
        # ACPL v2 ids carry the LandblockInfo source in their top two bits: 0 buildings, 1 objects.
        turn = (0.7071068, 0.0, 0.0, -0.7071068)
        copy = lp.Copy(0x1234, (84.0, 60.0, 22.0), turn, cells={0x12340100: 0x0ABC0000})
        records = [(0x1234, 1, 0x01000C1E, (84.0, 60.0, 22.0), turn),               # the shell
                   (0x1234, (1 << 30) | 1, 0x01000AAA, (84.0, 60.0, 22.0), turn),   # an object at the frame
                   (0x1234, 2, 0x01000BBB, (84.0, 60.5, 22.0), turn),               # a neighbouring building
                   (0x1234, 3, 0x01000CCC, (84.0, 60.0, 22.0), (1.0, 0.0, 0.0, 0.0))]  # turned otherwise
        shells = lp.shells_of(records, [copy], lambda model: True)
        self.assertEqual(dict(shells), {(0x1234, (84.0, 60.0, 22.0)): [0x01000C1E]})


class FactsTest(unittest.TestCase):
    class FlatTerrain:
        def height(self, word, x, y):
            return 10.0

    def test_a_room_whose_floor_is_under_the_terrain_is_below_grade(self):
        copy = lp.Copy(0x1234, (50.0, 50.0, 10.0), (1.0, 0.0, 0.0, 0.0), cells={0x12340100: 0x0ABC0000})
        cellar, ground = square_room(), square_room()
        cellar.floor_z, ground.floor_z = -300.0, 0.0
        self.assertTrue(lp.below_grade(cellar, [copy], self.FlatTerrain(), 0.5))
        self.assertFalse(lp.below_grade(ground, [copy], self.FlatTerrain(), 0.5))

    def test_a_copy_with_creatures_and_no_npcs_is_taken_over(self):
        copy = lp.Copy(0x1234, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0), cells={0x12340100: 0x0ABC0000, 0x12340101: 0x0ABC0001})
        self.assertTrue(lp.taken_over(copy, {0x12340101: [{"occupant": "creature"}]}))
        self.assertFalse(lp.taken_over(copy, {0x12340101: [{"occupant": "creature"}], 0x12340100: [{"occupant": "npc"}]}))
        self.assertFalse(lp.taken_over(copy, {}))


class WriterTest(unittest.TestCase):
    def test_only_trial_slots_keep_the_sanctuary_flag(self):
        slot = {"id": "entry", "kind": "wall_torch", "location": [0, 0, 20]}
        room = {"name": "hall", "minimum": 0, "cells": ["0x0100"],
                "slots": [slot, dict(slot, id="alcove", sanctuary_trial=True)]}
        text = lp.write_table("about", [{"name": "test", "rooms": [room]}])
        saved = json.loads(text)["prefabs"][0]["rooms"][0]["slots"]
        self.assertNotIn("sanctuary_trial", saved[0])
        self.assertIs(saved[1]["sanctuary_trial"], True)

    def test_the_shipped_table_is_in_the_slot_editors_canonical_layout(self):
        # The C++ editor (FAcPrefabLightSlotsDocument::Write) writes the same layout; its Document test
        # checks the shipped table round-trips there too.
        text = slots.TABLE.read_text(encoding="ascii")
        document = json.loads(text)
        self.assertEqual(lp.write_table(document["about"], document["prefabs"]), text)

    def test_a_hand_dungeon_room_is_kept_in_the_editors_layout(self):
        # #3356: a dungeon room keyed by shape and finish, as FAcPrefabLightSlotsDocument::Write lays it
        # out (the C++ FinishRooms test pins the same lines), survives a regeneration untouched.
        room = {"name": "greeter", "finish_cells": [
                    {"shape": "0x01c90000", "surfaces": ["0x08000374", "0x08000373"], "without": ["0x08000539"]},
                    {"shape": "0x00CA0000", "surfaces": ["0x0800037F"]}],
                "minimum": 1, "exposure": {"range_ev": 0.5}, "slots": []}
        text = lp.write_table("about", [{"name": "dungeon-01C9", "rooms": [room]}])
        self.assertIn('          "finish_cells": [\n'
                      '            {"shape": "0x01C90000", "surfaces": ["0x08000373", "0x08000374"], "without": ["0x08000539"]},\n'
                      '            {"shape": "0x00CA0000", "surfaces": ["0x0800037F"]}\n'
                      '          ],\n'
                      '          "minimum": 1,\n'
                      '          "exposure": {"range_ev": 0.5},\n', text)
        self.assertEqual(lp.write_table("about", json.loads(text)["prefabs"]), text)
        loaded = slots.load_table(text)[0]
        self.assertEqual((loaded.cells, loaded.exposure), ((), (("range_ev", 0.5),)))
        self.assertTrue(loaded.finish_cells[0].matches(0x01C90000, [0x08000374, 0x08000034, 0x08000373]))
        self.assertFalse(loaded.finish_cells[0].matches(0x01C90000, [0x08000373, 0x08000374, 0x08000539]))
        member = {"shape": "0x00CA0000", "surfaces": ["0x0800037F"]}
        for bad in ({**room, "cells": ["0x1"]}, {**room, "cells": "0x1"}, {**room, "exposure": {"range_ev": 5}},
                    {**room, "finish_cells": [room["finish_cells"][0]] * 2},
                    {**room, "finish_cells": [room["finish_cells"][0], member, {**member, "surfaces": ["0x0800037F", "0x1"]}]},
                    {**room, "finish_cells": [{**room["finish_cells"][0], "without": "0x08000539"}]},
                    {"name": "r", "cells": ["0x1"], "minimum": 1, "exposure": {"bias_ev": 1}, "slots": []}):
            with self.assertRaises(ValueError, msg=bad):
                slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [bad]}]}))
        # Anchors are predicates: plaster alone and plaster on slate both match a plaster room on slate.
        loose = {"name": "loose", "finish_cells": [{"shape": "0x01C90000", "surfaces": ["0x08000374"]}], "minimum": 1, "slots": []}
        with self.assertRaises(ValueError):
            slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [room, loose]}]}))
        loose["finish_cells"][0]["without"] = ["0x08000373"]
        self.assertEqual(len(slots.load_table(json.dumps({"schema": slots.SCHEMA, "prefabs": [{"name": "p", "rooms": [room, loose]}]}))), 2)

    def test_numbers_round_half_away_from_zero_without_trailing_zeros(self):
        self.assertEqual([lp._number(v) for v in (12.04, -3.96, 0.05, -0.04, 150.0, -170.0)],
                         ["12", "-4", "0.1", "0", "150", "-170"])


if __name__ == "__main__":
    unittest.main()
