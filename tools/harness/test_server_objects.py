"""Server objects in the dungeon coverage audit (#4727): the ACE placements read, the doors chosen, the request the
editor reads, each door's outcome, its review marks and its Dungeon Atlas stop."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools import ace_world
from tools.world_art import audit_dungeon_coverage as audit
from tools.world_art import coverage_status as marks
from tools.world_art import dungeon_atlas as atlas
from tools.world_art import server_objects as server

ROOM = 0x63480288
BAY = 0x63480207
DOOR, SECRET, PIT, CHEST = 19, 25669, 25670, 9999


def placement(guid, wcid, cell, origin=(1.0, 2.0, -6.0)):
    return dict(guid=guid, wcid=wcid, cell=cell, origin=list(origin), rotation=[1.0, 0.0, 0.0, 0.0])


WEENIES = {
    SECRET: dict(wcid=SECRET, classname="doorsecretcultist", name="Door", weenie_type=DOOR, setup=0x02000FF1),
    PIT: dict(wcid=PIT, classname="doorsecretcultistpit", name="Door", weenie_type=DOOR, setup=0x02000FF2),
    CHEST: dict(wcid=CHEST, classname="chest", name="Chest", weenie_type=20, setup=0x02000100),
}


class PlacementsTest(unittest.TestCase):
    def test_the_dump_s_landblock_instances_are_read_with_their_cell_and_position(self):
        line = ("INSERT INTO `landblock_instance` (`guid`, `weenie_Class_Id`, `obj_Cell_Id`, `origin_X`, `origin_Y`, "
                "`origin_Z`, `angles_W`, `angles_X`, `angles_Y`, `angles_Z`, `is_Link_Child`, `last_Modified`) VALUES "
                "(1983152174,25669,1665663624,99.997,-98.1332,-5.995,1,0,0,0,'\\0','2019-01-01 00:00:00'),"
                "(7,3,4,1e-05,-2.5,0,0.5,0,0,-0.5,'\\0','2019-01-01 00:00:00');\n")
        with tempfile.TemporaryDirectory() as folder:
            dump = Path(folder) / "ACE-World-Database-v0.9.1.sql"
            dump.write_text("INSERT INTO `weenie` VALUES (1,'x',1,'2019');\n" + line, encoding="utf-8")
            rows = ace_world.parse_placements(dump)
        self.assertEqual([(row["guid"], row["wcid"], row["cell"]) for row in rows],
                         [(0x7634802E, SECRET, ROOM), (7, 3, 4)])
        self.assertEqual(rows[0]["origin"], [99.997, -98.1332, -5.995])
        self.assertEqual(rows[1]["origin"][0], 1e-05)


class SelectTest(unittest.TestCase):
    def test_only_doors_in_the_set_s_cells_are_asked_about(self):
        chosen = server.select([placement(2, SECRET, ROOM), placement(1, CHEST, ROOM), placement(3, PIT, 0x11110100),
                                placement(4, 12345, ROOM)], WEENIES, {ROOM, BAY})
        self.assertEqual(list(chosen), [ROOM])
        self.assertEqual([(item["guid"], item["classname"], item["setup"]) for item in chosen[ROOM]],
                         [(2, "doorsecretcultist", 0x02000FF1)])

    def test_every_setup_in_every_family_is_built_before_a_repeat(self):
        objects = {cell: [dict(guid=cell, setup=setup)] for cell, setup in
                   [(0x100, 0xA), (0x101, 0xA), (0x102, 0xB), (0x103, 0xA)]}
        family = {0x100: "room", 0x101: "room", 0x102: "room", 0x103: "hall"}
        self.assertEqual(server.order(objects, family.get), [0x100, 0x102, 0x103, 0x101])


class RequestTest(unittest.TestCase):
    def test_a_request_line_carries_its_cell_s_objects_after_its_cells(self):
        line = audit.request_line(ROOM, [0x63480286], [dict(guid=0x7634802E, setup=0x02000FF1, origin=[99.997, -98.1332, -5.995])])
        self.assertEqual(line, "63480288 63480286|7634802E:02000FF1:99.9970:-98.1332:-5.9950")
        # An editor built before the objects reads the last cell's hex up to the "|": no stray neighbour.
        self.assertEqual([int(word.split("|")[0], 16) for word in line.split()], [ROOM, 0x63480286])
        self.assertEqual(audit.request_line(ROOM, [0x63480286]), "63480288 63480286")


class OutcomeTest(unittest.TestCase):
    def rows(self, server_column, architecture="dressed"):
        objects = {ROOM: server.select([placement(0x7634802E, SECRET, ROOM), placement(0x7634802F, PIT, ROOM)],
                                       WEENIES, {ROOM})[ROOM]}
        built = {ROOM: dict(server=server_column)} if server_column is not ... else {}
        return server.rows(objects, built, lambda row: architecture,
                           lambda cell: dict(shape="00EC0002", drawn="0:08000167", scope="in set"))

    def test_the_owner_the_editor_names_decides_each_door(self):
        owned, retail = self.rows("7634802E=DrudgeSecretDoor;7634802F=-")
        self.assertEqual((owned["status"], owned["owner"]), (server.OWNED, "DrudgeSecretDoor"))
        self.assertEqual((retail["status"], retail["owner"]), (server.RETAIL_FITTED, ""))

    def test_a_retail_door_in_a_native_room_is_no_fitted_room_gap(self):
        self.assertEqual({row["status"] for row in self.rows("7634802E=-;7634802F=-", "native")}, {server.RETAIL_NATIVE})

    def test_the_summary_says_what_the_cell_limit_left_out(self):
        lines = server.summary(self.rows("7634802E=-;7634802F=-"), "dump.sql", 1, 1, skipped_cells=3, skipped_objects=4)
        self.assertTrue(any("left out 4 more in 3 cells" in line for line in lines))
        self.assertFalse(any("left out" in line for line in server.summary([], "dump.sql", 1, 1)))

    def test_an_unbuilt_cell_or_an_older_editor_says_so_rather_than_guess(self):
        self.assertEqual({row["status"] for row in self.rows(...)}, {server.NOT_BUILT})
        self.assertEqual({row["status"] for row in self.rows(None)}, {server.NOT_ASKED})


class ReviewTest(unittest.TestCase):
    def retail(self, **changes):
        objects = {ROOM: server.select([placement(0x7604B0E0, SECRET, ROOM)], WEENIES, {ROOM})[ROOM]}
        row, = server.rows(objects, {ROOM: dict(server="7604B0E0=-")}, lambda _: "dressed",
                           lambda cell: dict(shape="058E0002", drawn="2:08000166", scope="in set"), changes.get("statuses"))
        return row

    def test_a_door_kept_retail_on_purpose_is_closed_until_a_fit_changes_it(self):
        row = self.retail()
        self.assertEqual(row["probe_key"], "server:7604B0E0")
        contexts = {}
        marks.apply(contexts, row, "intentional", "a cultist hideout's door should show", now="t")
        kept = self.retail(statuses=contexts)
        self.assertEqual(kept["review"], "intentional")
        self.assertFalse(any("7604B0E0" in line for line in server.summary([kept], "dump.sql", 1, 1)
                             if line.startswith("| 7604B0E0")))
        owned = dict(kept, status=server.OWNED, owner="DrudgeSecretDoor")
        self.assertEqual(marks.review(contexts[row["probe_key"]], owned), marks.CHANGED)


class AtlasTest(unittest.TestCase):
    def test_a_retail_door_in_a_fitted_room_is_a_stop_facing_it(self):
        retail = dict(guid="7604B0E0", kind="door", classname="doorsecretcultist", setup="02000FF1", cell=f"{ROOM:08X}",
                      shape="058E0002", drawn="2:08000166", scope="in set", architecture="dressed", owner="",
                      status=server.RETAIL_FITTED, position="104.000 -100.000 -6.000", probe_key="server:7604B0E0")
        owned = dict(retail, guid="7604B0E1", probe_key="server:7604B0E1", status=server.OWNED, owner="OakDoor")
        shared = dict(retail, guid="7604B0E2", probe_key="server:7604B0E2", scope="shares finishes")
        picked = atlas.select_server([owned, retail, shared], {"server"}, False)
        self.assertEqual([row["guid"] for row in picked], ["7604B0E0"])
        self.assertEqual(len(atlas.select_server([owned, retail, shared], {"server"}, True)), 2)
        self.assertEqual(atlas.select_server([retail], {"native"}, False), [])
        closed = {"server:7604B0E0": dict(review="intentional", outcome=marks.outcome(retail))}
        self.assertEqual(atlas.select_server([retail], {"server"}, False, closed), [])
        # A 10 x 10 m floor at the cell's origin: the stop stands at its middle and faces the door, east of it.
        floor = [(0, (0.0, 0.0, 1.0), 0.0, [(-5.0, -5.0), (5.0, -5.0), (5.0, 5.0), (-5.0, 5.0)])]
        frames = {ROOM: ((100.0, -100.0, -6.0), (1.0, 0.0, 0.0, 0.0))}
        stop, = atlas.server_stops(picked, frames, {0x058E0002: floor}, first=3, total=3)
        self.assertEqual((stop["cell"], stop["probe_key"]), ("0x63480288", "server:7604B0E0"))
        self.assertEqual(stop["position"][:2], [100.0, -100.0])
        # Facing +X: a yaw of -90 degrees (0 faces +Y).
        self.assertAlmostEqual(stop["rotation"][0], 0.707107, places=5)
        self.assertAlmostEqual(stop["rotation"][3], -0.707107, places=5)
        self.assertTrue(stop["lines"][0].startswith("Atlas stop 3 of 3: server door"))


if __name__ == "__main__":
    unittest.main()
