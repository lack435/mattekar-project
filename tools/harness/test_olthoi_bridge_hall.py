"""The timber-bridge hall uses local poses, actual surfaces and reciprocal openings."""

import unittest

from tools.world_art import olthoi_bridge_floor as floor
from tools.world_art import olthoi_bridge_hall as hall


class BridgeHallTests(unittest.TestCase):
    def test_mirrored_branch_keeps_winding_and_uvs_across_landing_seam(self):
        frame = floor.spine.Frame((0, 0, 0), (1, 0), (1, 1))
        reflected = [(2, 0, 0, 0, 0), (-2, 0, 0, 1, 0), (2, 4, 0, 0, 1)]
        seams = []
        total_area = 0
        for side in (-1, 1):
            owner = dict(position=(side, 0, 0), rotation=(1, 0, 0, 0))
            mesh = floor.spine.empty()
            floor.append(mesh, reflected, [0, 1, 2], (0, 0, side), frame, owner, (1, 1, 1, 1), True)
            points = [floor.spine.world_point(owner, p) for p in mesh["vertices"]]
            self.assertTrue(all(side*p[0] >= 0 for p in points))
            seams.append({(p, uv) for p, uv in zip(points, mesh["uvs"]) if p[0] == 0})
            indices = mesh["triangles"]
            for a, b, c in zip(indices[::3], indices[1::3], indices[2::3]):
                p, q, r = points[a], points[b], points[c]
                area = .5*((q[0]-p[0])*(r[1]-p[1])-(r[0]-p[0])*(q[1]-p[1]))
                self.assertGreater(area, 0)
                total_area += area
        self.assertEqual(seams[0], {((0, 0, 0), (.5, 0)), ((0, 2, 0), (.5, .5))})
        self.assertEqual(seams[0], seams[1])
        self.assertEqual(total_area, 8)

    def test_rotated_hall_rejects_alternate_finishes_and_missing_decks(self):
        poses, bindings, patches = {}, {}, {}
        keys = {}
        for (x, y), role in hall.DECK.items():
            levels = {
                6: (hall.fit.ROOF,),
                0: {"L": (hall.fit.GROUND, hall.fit.WALL), "B": (hall.SIDE,), "S": (hall.SIDE,), "A": ()}[
                    role
                ],
            }
            if role != "L":
                levels[-6] = (hall.fit.GROUND,) if role == "A" else (hall.fit.GROUND, hall.fit.WALL)
            for h, finishes in levels.items():
                cell = len(poses) + 100
                keys[x, y, h] = cell
                poses[cell] = dict(position=(12 - y, 45 - x, 3 + h), timber_bridge=role == "B" and h == 0)
                bindings[cell] = cell, finishes + (7777,)
                patches[cell] = [(i,) for i in range(len(finishes))]
        data = {0: poses}, bindings, {}, patches, {}
        axes = ((0, 1), (-1, 0))

        def match():
            return hall.match(data, poses, keys[0, 0, 0], axes)

        self.assertEqual(match(), keys)
        deck = keys[10, 0, 0]
        poses[deck]["timber_bridge"] = False
        self.assertIsNone(match())
        poses[deck]["timber_bridge"] = True
        bindings[deck] = deck, (7777, hall.SIDE)
        self.assertIsNone(match())

    def test_room_stops_at_narrow_return(self):
        wide = ((0, 0, 0), (10, 0, 6))
        narrow = ((0, 0, 0), (3, 0, 3))
        data = (
            {0: {1: {}, 2: {}, 3: {}}},
            {c: (1, (hall.SIDE,)) for c in (1, 2, 3)},
            {1: {1: wide, 2: narrow}},
            {1: [(0,)]},
            {1: [(1, 2)], 2: [(1, 1), (1, 3)], 3: [(2, 2)]},
        )
        self.assertEqual(hall.connected(data, 1), [1, 2])
