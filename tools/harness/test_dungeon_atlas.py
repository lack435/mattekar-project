"""dungeon_atlas: stops from a coverage report, each standing on its cell's floor in landblock space."""
from __future__ import annotations

import csv
import json
import math
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.world_art import dungeon_atlas as atlas
from tools.world_art import envcell_profile as profile

CELL = 0x007D0104
SHAPE = 0x00FE0000


def acec(cells) -> bytes:
    """One block of cells, each (index, shape, position, rotation w x y z, surfaces)."""
    body = b""
    for index, shape, position, rotation, surfaces in cells:
        body += struct.pack("<HI7fHHB", index, shape, *position, *rotation, 0, 0, 0)
        body += struct.pack(f"<H{len(surfaces)}I", len(surfaces), *surfaces)
    return struct.pack("<4sII", b"ACEC", 5, 1) + struct.pack("<HIQB", CELL >> 16, len(cells), 12 + 15, 0) + body


def floor(slot, low, high, z=0.0):
    """An upward floor patch over x in low[0]..high[0], y in low[1]..high[1] (its frame: U = +X, V = +Y)."""
    return slot, (0.0, 0.0, 1.0), z, [(low[0], low[1]), (high[0], low[1]), (high[0], high[1]), (low[0], high[1])]


def row(cell, architecture="native", lighting="dark", context="5", shape="00FE0000", drawn="0:08000168"):
    return dict(cell=f"{cell:08X}", shape=shape, drawn=drawn, architecture=architecture, lighting=lighting,
                context_cells=context, owners="")


def family(shape="00FE0000", drawn="0:08000168", scope="in set", occurrences="26"):
    return dict(shape=shape, drawn=drawn, scope=scope, occurrences=occurrences, landblocks="7")


class DungeonAtlasTest(unittest.TestCase):
    def test_approving_last_review_stop_replaces_previous_list_with_empty_atlas(self):
        with tempfile.TemporaryDirectory() as directory:
            report = Path(directory)
            (report / "run.json").write_text(json.dumps({"set": "test-set"}), encoding="utf-8")
            fitted = dict(row(CELL, "dressed", "lit"), probe_key="last")
            for name, data in (("families", family()), ("cells", fitted)):
                with (report / f"{name}.csv").open("w", encoding="utf-8", newline="") as stream:
                    writer = csv.DictWriter(stream, fieldnames=data)
                    writer.writeheader()
                    writer.writerow(data)
            status = {}
            atlas.marks.apply(status, fitted, "agent-fit")
            self.assertEqual(len(atlas.select([fitted], [family()], {"review"}, False, status)), 1)
            atlas.marks.apply(status, fitted, "approved", by="panel")
            output = report / "atlas.json"
            output.write_text('{"stops": [{"cell": "old"}]}', encoding="utf-8")
            with patch.object(atlas, "ATLAS", output), patch.object(atlas.marks, "load", return_value=status), \
                    patch("sys.argv", ["dungeon_atlas", str(report), "--show", "review", "--no-load"]):
                atlas.main()
            result = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(result["report"], str(report.resolve()))
            self.assertEqual(result["stops"], [])

    def test_a_stop_stands_on_the_largest_floor_rotated_into_landblock_space(self):
        # A quarter turn about Z (w = cos 45, z = -sin 45), as cell 0x007D0104 has.
        quarter = (math.cos(math.pi / 4), 0.0, 0.0, -math.sin(math.pi / 4))
        frames = profile.read_cell_frames(acec([(CELL & 0xFFFF, SHAPE, (170.0, -300.0, -30.0), quarter, (1,))]), [CELL])
        self.assertEqual(frames[CELL][0], (170.0, -300.0, -30.0))
        # The small patch is a ledge; the stop takes the big one, centred at (-2, 3) in the tile's frame.
        patches = {SHAPE: [floor(0, (-4.0, 0.0), (0.0, 6.0)), floor(0, (5.0, 5.0), (6.0, 6.0), z=1.0)]}
        stops = atlas.stops([dict(family=family(), row=row(CELL))], frames, patches)
        x, y, z = stops[0]["position"]
        # Rotated a quarter turn clockwise: (-2, 3) becomes (3, 2).
        self.assertAlmostEqual(x, 173.0, places=3)
        self.assertAlmostEqual(y, -298.0, places=3)
        self.assertAlmostEqual(z, -30.0 + atlas.STAND_CM / 100, places=3)
        self.assertEqual(stops[0]["cell"], "0x007D0104")
        self.assertIn("Atlas stop 1 of 1: native, lighting dark", stops[0]["lines"][0])
        # The panel's columns come with the stop.
        self.assertEqual({key: stops[0][key] for key in ("outcome", "lighting", "shape", "cells", "context_cells")},
                         {"outcome": "native", "lighting": "dark", "shape": "00FE0000", "cells": 26, "context_cells": 5})

    def test_a_shape_with_no_floor_stands_at_the_cell_origin(self):
        frames = {CELL: ((10.0, -40.0, 0.0), (1.0, 0.0, 0.0, 0.0))}
        wall = (0, (1.0, 0.0, 0.0), 0.0, [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0)])
        stops = atlas.stops([dict(family=family(), row=row(CELL))], frames, {SHAPE: [wall]})
        self.assertEqual(stops[0]["position"], [10.0, -40.0, round(atlas.STAND_CM / 100, 4)])

    def test_a_stop_without_a_floor_stands_in_the_cell_it_opens_onto_facing_it(self):
        # A window alcove: its only upward face is a 1.2 m sill at 20 degrees, which the client does not stand a
        # character on. The room it opens onto has a level floor, so the stop stands there and faces the alcove.
        alcove, room = CELL, (CELL & 0xFFFF0000) | 0x0105
        alcove_shape, room_shape = 0x02A70004, SHAPE
        sill = (0, (0.0, -0.338, 0.941), 0.0, [(-0.6, -0.6), (0.6, -0.6), (0.6, 0.6), (-0.6, 0.6)])
        patches = {alcove_shape: [sill], room_shape: [floor(0, (-2.0, -2.0), (2.0, 2.0))]}
        frames = {alcove: ((10.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0)), room: ((0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0))}
        cells = {alcove: (alcove_shape, (1,)), room: (room_shape, (1,))}
        portals = {alcove: [(3, room), (4, (CELL & 0xFFFF0000) | 0xFFFF)]}
        stop = atlas.stops([dict(family=family(shape="02A70004"), row=row(alcove, shape="02A70004"))],
                           frames, patches, cells, portals)[0]
        self.assertEqual((stop["cell"], stop["stand_cell"]), ("0x007D0104", "0x007D0105"))
        self.assertEqual(stop["position"], [0.0, 0.0, round(atlas.STAND_CM / 100, 4)])
        # Facing +X, a quarter turn from +Y about up.
        self.assertEqual(stop["rotation"], [round(math.cos(-math.pi / 4), 6), 0.0, 0.0, round(math.sin(-math.pi / 4), 6)])
        self.assertIn("Seen from 0x007D0105", stop["lines"][-1])

    def test_room_scoped_cap_lands_below_an_upper_bay(self):
        cap, upper, room, other_room = range(1, 5)
        cells = {cap: (10, ()), upper: (11, ()), room: (12, ()), other_room: (12, ())}
        frame = ((0, 0, 0), (1, 0, 0, 0))
        frames = dict.fromkeys((cap, upper, room), frame)
        portals = {cap: [(0, upper), (1, other_room)], upper: [(0, cap), (1, room)]}
        patches = {12: [floor(0, (-5, -5), (5, 5))]}
        self.assertEqual(atlas.standing(cap, 10, frames, patches, cells, portals, within_room=True)[0], room)
        del frames[room]
        self.assertIsNone(atlas.standing(cap, 10, frames, patches, cells, portals, within_room=True))

    def test_a_ramp_is_a_floor(self):
        # A corner ramp's 42 degree face is large and walkable: the stop stands on it, in its own cell.
        ramp = (0, (0.0, -0.669, 0.743), 0.0, [(-2.0, -2.0), (2.0, -2.0), (2.0, 2.0), (-2.0, 2.0)])
        frames = {CELL: ((10.0, -40.0, 0.0), (1.0, 0.0, 0.0, 0.0))}
        stop = atlas.stops([dict(family=family(), row=row(CELL))], frames, {SHAPE: [ramp]})[0]
        self.assertEqual(stop["stand_cell"], stop["cell"])
        self.assertEqual(stop["position"], [10.0, -40.0, round(atlas.STAND_CM / 100, 4)])

    def test_the_stops_follow_the_show_filter_most_frequent_family_first(self):
        families = [family(), family(shape="01100001", occurrences="314"), family(shape="05990001", scope="shares finishes")]
        cells = [row(1), row(2, "dressed", "lit", shape="01100001"), row(3, "dressed", "dark", shape="01100001", context="9"),
                 row(4, shape="05990001"), row(5, "not built", "-")]
        picked = atlas.select(cells, families, {"native", "dark"}, shared=False)
        # The dressed-and-dark T passage context leads (314 cells); a shared-finish family and a cell not built are out.
        self.assertEqual([item["row"]["cell"] for item in picked], ["00000003", "00000001"])
        mixed = atlas.select(cells + [row(6, shape="01100001")], families, {"mixed"}, shared=False)
        self.assertEqual({item["row"]["cell"] for item in mixed}, {"00000002", "00000003", "00000006"})
        self.assertEqual(len(atlas.select(cells, families, {"all"}, shared=True)), 4)

    def test_a_context_out_of_the_set_is_skipped_within_a_family_in_it(self):
        # An oak cap over a vault of another palette (#4697): its family is in the set, its context is not.
        cells = [dict(row(1), scope="in set"), dict(row(2), scope="caps another palette's room"), row(3)]
        picked = atlas.select(cells, [family()], {"native"}, shared=False)
        self.assertEqual([item["row"]["cell"] for item in picked], ["00000001", "00000003"])
        # Dressed in the set and native over another palette's floor is no missed context.
        apart = [dict(row(1, "dressed", "lit"), scope="in set"), dict(row(2), scope="caps another palette's room")]
        self.assertEqual(atlas.select(apart, [family()], {"mixed"}, shared=True), [])
        self.assertEqual(len(atlas.select(apart + [dict(row(4), scope="in set")], [family()], {"mixed"}, shared=True)), 2)
        shared = atlas.select(cells, [family()], {"native"}, shared=True)
        self.assertEqual(atlas.stops(shared, {1: ((0, 0, 0), (1, 0, 0, 0)), 2: ((0, 0, 0), (1, 0, 0, 0)),
                                              3: ((0, 0, 0), (1, 0, 0, 0))}, {})[1]["scope"], "caps another palette's room")

    def test_review_marks_move_stops_between_the_open_and_review_filters(self):
        families = [family(), family(shape="01100001", occurrences="314")]
        kept = dict(row(1), probe_key="kept")
        fitted = dict(row(2, "dressed", "lit", shape="01100001"), probe_key="fitted")
        statuses = {"kept": dict(review="intentional", outcome="native | dark | "), "fitted": dict(agent=["fit", "lit"])}
        picked = atlas.select([kept, fitted], families, {"native", "dark", "review"}, shared=False, statuses=statuses)
        # The kept-native context leaves the native filter; the agent's fit waits for review.
        self.assertEqual([(item["row"]["cell"], item["row"]["review"]) for item in picked], [("00000002", "agent fit, lit")])
        everything = atlas.select([kept, fitted], families, {"all"}, shared=False, statuses=statuses,
                                  reviews=set(atlas.REVIEW_STATES))
        frames = {2: ((0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0))}
        stop = atlas.stops(picked, frames, {0x01100001: [floor(0, (-1.0, -1.0), (1.0, 1.0))]})[0]
        self.assertEqual(len(everything), 2)
        self.assertEqual(stop["review"], "agent fit, lit")
        self.assertIn("Review: agent fit, lit", stop["lines"])

    def test_the_review_filter_keeps_dressed_stops_by_their_review_state(self):
        families = [family(shape="01100001", occurrences="314")]
        cells = [dict(row(number, "dressed", "lit", shape="01100001"), probe_key=key)
                 for number, key in ((1, "unmarked"), (2, "fitted"), (3, "approved"), (4, "changed"))]
        statuses = {}
        atlas.marks.apply(statuses, cells[1], "agent-fit")
        # One batch approval; the last row's audit outcome then changes.
        for approved in cells[2:]:
            atlas.marks.apply(statuses, approved, "approved", by="panel")
        cells[3]["lighting"] = "dark"

        def shown(reviews, shows=frozenset({"dressed"})):
            picked = atlas.select(cells, families, set(shows), shared=False, statuses=statuses, reviews=reviews)
            return {item["row"]["cell"][-1]: item["row"]["review"] for item in picked}

        # Every state but Approved: the unmarked, agent-marked and changed rows stay; the approved one goes.
        self.assertEqual(shown(set(atlas.REVIEW_STATES) - {"approved"}),
                         {"1": "", "2": "agent fit", "4": "changed since approval"})
        self.assertEqual(shown({"approved"}), {"3": "approved"})
        # The default keeps the closed rows out, Dressed included.
        self.assertEqual(set(shown(atlas.OPEN_REVIEWS)), {"1", "2", "4"})
        # A hand-edited file may keep the agent stages in either order.
        statuses["fitted"]["agent"] = ["lit", "fit"]
        self.assertEqual(shown({"agent-fit-lit"}), {"2": "agent fit, lit"})

    def test_a_partial_stop_names_the_surfaces_left_uncovered(self):
        partial = dict(row(7, "partial", "lit", shape="01100001"), uncovered="ceiling native")
        families = [family(), family(shape="01100001", occurrences="314")]
        picked = atlas.select([row(1), partial], families, {"partial"}, shared=False)
        self.assertEqual([item["row"]["cell"] for item in picked], ["00000007"])
        # A family partial in one context and native in another is mixed.
        mixed = atlas.select([partial, row(8, shape="01100001")], families, {"mixed"}, shared=False)
        self.assertEqual(len(mixed), 2)
        frames = {7: ((0.0, 0.0, 0.0), (1.0, 0.0, 0.0, 0.0))}
        stop = atlas.stops(picked, frames, {0x01100001: [floor(0, (-1.0, -1.0), (1.0, 1.0))]})[0]
        self.assertEqual(stop["outcome"], "partial (ceiling native)")
        self.assertIn("Atlas stop 1 of 1: partial (ceiling native), lighting lit", stop["lines"][0])


if __name__ == "__main__":
    unittest.main()
