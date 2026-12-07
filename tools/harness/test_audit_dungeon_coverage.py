"""audit_dungeon_coverage: a finish set's families and contexts, the probe plan and the report."""
from __future__ import annotations

import csv
import tempfile
import unittest
from pathlib import Path

from tools.world_art import audit_dungeon_coverage as audit

STONE, TIMBER, OTHER = 0x08000166, 0x08000167, 0x08000200
ROOM, PASSAGE, CAVE = 0x01030000, 0x01070000, 0x02000000
BLOCK = 0x019E0000


def row(cell: int, **values) -> dict:
    base = dict(cell=f"{cell:08X}", built="1", settled="1", shell_drawn="1", replaced="0", restyled="", pieces="", fixtures="",
                shell_lights="0", retail_lights="0", retail_visible="0", light_rooms="", slots="0", lit_slots="0",
                suppressed_slots="0", blocked_slots="0", not_needed_slots="0", reached_by="0")
    base.update(values)
    return base


class DungeonCoverageTest(unittest.TestCase):
    def setUp(self):
        # Three rooms in the set: two open onto a passage (one context), one onto a cave. A cave alone is not in it.
        self.cells = {BLOCK | 1: (ROOM, (STONE, TIMBER)), BLOCK | 2: (ROOM, (STONE, TIMBER)),
                      BLOCK | 3: (ROOM, (STONE, TIMBER)), BLOCK | 4: (PASSAGE, (STONE,)),
                      BLOCK | 5: (CAVE, (OTHER,))}
        self.patch_slots = {ROOM: [0, 1], PASSAGE: [0], CAVE: [0]}
        self.portals = {BLOCK | 1: [(7, BLOCK | 4)], BLOCK | 2: [(7, BLOCK | 4), (9, BLOCK | 0xFFFF)],
                        BLOCK | 3: [(7, BLOCK | 5)], BLOCK | 4: [(1, BLOCK | 1), (2, BLOCK | 2)], BLOCK | 5: [(3, BLOCK | 3)]}
        self.families = audit.group(self.cells, self.patch_slots, self.portals, frozenset({STONE}))

    def test_cells_group_by_drawn_finish_and_by_what_they_open_onto(self):
        room = self.families[ROOM, ((0, STONE), (1, TIMBER))]
        # The outside opening is no context: cells 1 and 2 share one.
        self.assertEqual(sorted(map(sorted, room.values())), [[BLOCK | 1, BLOCK | 2], [BLOCK | 3]])
        self.assertEqual(len(self.families), 2)

    def test_the_plan_takes_frequent_families_and_contexts_first_within_the_limit(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=3)
        self.assertEqual([cell for _, _, cell in probes], [BLOCK | 1, BLOCK | 4, BLOCK | 3])
        self.assertEqual(len(audit.plan(self.families, contexts_per_family=1, limit=10)), 2)

    def test_excluded_wall_follows_the_room_but_stops_at_a_door(self):
        cells = {1: (ROOM, (STONE,)), 2: (PASSAGE, (TIMBER,)), 3: (PASSAGE, (TIMBER,))}
        patches = {ROOM: [(0, (1, 0, 0), 0, [])], PASSAGE: [(0, (0, 0, -1), 0, [])]}
        portals = {1: [(7, 2), (8, 3)], 2: [(7, 1)], 3: [(8, 1)]}
        bounds = {7: ((0, 0, 3), (4, 4, 3)), 8: ((1, 0, 0), (1, 2, 3))}
        frames = {i: ((i, 0, 0), (1, 0, 0, 0)) for i in cells}
        excluded = audit.rooms_with_walls({STONE, TIMBER}, cells, frames, {ROOM: bounds, PASSAGE: bounds}, patches, portals)
        self.assertEqual(excluded, {1, 2})
        families = audit.group(cells, {ROOM: [0], PASSAGE: [0]}, portals, {TIMBER}, excluded)
        [(family, context, cell)] = audit.plan(families, 4, 4)
        self.assertEqual(cell, 3)
        self.assertEqual(context, ((8, ROOM, ((0, STONE),)),))

    def test_probe_builds_recess_with_its_room_anchor(self):
        # A recess, an intervening bay and a torch anchor share one placement. A second copy stands beyond it.
        cells = {index: (ROOM + index, ()) for index in range(1, 6)}
        frames = {index: (1 if index <= 3 else 2) for index in cells}
        portals = {1: [(0, 2)], 2: [(0, 1), (1, 3)], 3: [(0, 2), (1, 4), (2, 0xFFFF)]}
        self.assertEqual(audit.probe_neighbours([(None, None, 1)], cells, frames, portals), {1: [2, 3, 4]})

    def test_a_row_reads_as_dressed_by_its_kit_and_lit_or_dark(self):
        dressed = row(1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/SM_room.SM_room*2",
                      restyled="1:08000167=/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/M_plaster.M_plaster",
                      lit_slots="1")
        self.assertEqual(audit.classify(dressed), ("dressed", "lit", ["Dungeons/DrudgeCitadel"]))
        academy = row(1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/SM_CeilingBoards*1")
        self.assertEqual(audit.classify(academy)[2], ["Dungeons/Academy"])
        self.assertEqual(audit.classify(row(2, pieces="generated:MattekarDungeonRecipe/floor*4"))[2],
                         ["generated:MattekarDungeonRecipe"])
        self.assertEqual(audit.classify(row(2, pieces="generated:MattekarTownSurround/MattekarDrudgeHall*1"))[2],
                         ["Dungeons/DrudgeCitadel"])
        self.assertEqual(audit.classify(row(2, pieces="generated:MattekarTownSurround*1"))[2],
                         ["generated:MattekarTownSurround"])
        self.assertEqual(audit.classify(row(3, settled="0"))[:2], ("native", "dark (unsettled)"))
        self.assertEqual(audit.classify(row(4, suppressed_slots="1"))[1], "covered by a nearby light")
        self.assertEqual(audit.classify(row(7, slots="1", not_needed_slots="1"))[1], "dark (room minimum already met)")
        # A finish room met its minimum with visible lights in its other cells (#4618): lit, not dark.
        self.assertEqual(audit.classify(row(8, slots="2", not_needed_slots="2", room_lit_slots="2"))[1], "lit by its room")
        self.assertEqual(audit.classify(row(5, built="0", shell_drawn=""))[0], "not built")
        # A rule torch lights a cell; it does not dress it.
        torch = row(6, fixtures="/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_wood.SM_torch_wood*1", shell_lights="1")
        self.assertEqual(audit.classify(torch), ("native", "lit", []))

    def test_a_dressed_row_leaving_a_retail_role_showing_is_partial(self):
        lining = "/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_floor.SM_floor*1"
        # Floor and walls covered, the ceiling not: partial, and still open work.
        partial = row(1, pieces=lining, lit_slots="1", surfaces="floor=11.8/12.0;wall=30.0/34.0;ceiling=0.4/12.0")
        self.assertEqual(audit.classify(partial)[0], "partial")
        self.assertEqual(audit.uncovered_text(partial), "ceiling native")
        self.assertTrue(audit.is_open(partial))
        # A replacement model that leaves the ceiling out hides the retail one: nothing is drawn there.
        self.assertEqual(audit.uncovered_text(dict(partial, shell_drawn="0", replaced="1")), "ceiling missing")
        # Every role mostly covered: dressed. A role under a square metre (a sill) does not count.
        covered = dict(partial, surfaces="floor=11.8/12.0;wall=30.0/34.0;ceiling=9.0/12.0")
        self.assertEqual(audit.classify(covered)[0], "dressed")
        self.assertEqual(audit.classify(dict(covered, surfaces="floor=12.0/12.0;wall=0.0/0.6;ceiling=0.0/0.0"))[0], "dressed")
        self.assertFalse(audit.is_open(covered))
        # A row that did not measure its shell (an older run, or unreadable triangles) reads as before.
        self.assertEqual(audit.classify(dict(partial, surfaces=""))[0], "dressed")
        self.assertIsNone(audit.uncovered_surfaces(dict(partial, surfaces="")))
        # Nothing added: native, however the shell measured.
        self.assertEqual(audit.classify(row(2, surfaces="floor=0.0/12.0;wall=0.0/30.0;ceiling=0.0/12.0"))[0], "native")

    def test_the_report_counts_each_context_by_its_built_cell(self):
        probes = audit.plan(self.families, contexts_per_family=1, limit=10)
        rows = {BLOCK | 1: row(BLOCK | 1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1"),
                BLOCK | 4: row(BLOCK | 4)}
        with tempfile.TemporaryDirectory() as folder:
            counts = audit.report(Path(folder), "test", {STONE}, self.families, probes, rows)
            with (Path(folder) / "families.csv").open(encoding="utf-8") as stream:
                families = {r["shape"]: r for r in csv.DictReader(stream)}
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        # The room's passage context (two cells) was built dressed; its cave context was not built.
        self.assertEqual(counts, {"dressed": 2, "native": 1, "not probed": 1})
        self.assertEqual(families[f"{ROOM:08X}"]["unprobed_cells"], "1")
        self.assertEqual(families[f"{PASSAGE:08X}"]["architecture"], "native")
        self.assertIn("Dressed but dark", summary)
        # The room also draws timber, outside the set: it shares finishes, and timber is listed beside the set.
        self.assertEqual((families[f"{ROOM:08X}"]["scope"], families[f"{PASSAGE:08X}"]["scope"]), ("shares finishes", "in set"))
        self.assertIn(f"| {TIMBER:08X} | 3 |", summary)

    def test_summary_tables_take_each_context_by_its_own_outcome(self):
        # The room's passage context is dressed and lit; its cave context is native and dark.
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        rows = {BLOCK | 1: row(BLOCK | 1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1", lit_slots="1"),
                BLOCK | 3: row(BLOCK | 3), BLOCK | 4: row(BLOCK | 4, retail_visible="1")}
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", {STONE}, self.families, probes, rows)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        room = f"{ROOM:08X}"
        # Native lists only the cave context's one cell, with that context's example.
        self.assertIn(f"| 1 | 1 | {room} |", sections["Native families sharing some finishes with another palette"])
        self.assertIn(f"{BLOCK | 3:08X}", sections["Native families sharing some finishes with another palette"])
        # No context is both dressed and dark.
        self.assertNotIn("Dressed but dark", sections)
        self.assertIn(f"| 3 | 1 | {room} |", sections["Dressed in one context, native in another"])

    def test_partial_contexts_get_their_own_table_naming_what_still_shows(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        lining = "/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1"
        rows = {BLOCK | 1: row(BLOCK | 1, pieces=lining, lit_slots="1", surfaces="floor=9.0/9.0;wall=20.0/20.0;ceiling=0.0/9.0"),
                BLOCK | 3: row(BLOCK | 3), BLOCK | 4: row(BLOCK | 4, retail_visible="1")}
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", {STONE}, self.families, probes, rows)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
            with (Path(folder) / "cells.csv").open(encoding="utf-8") as stream:
                cells = {r["cell"]: r for r in csv.DictReader(stream)}
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        room = f"{ROOM:08X}"
        self.assertIn(f"| 2 | 1 | {room} |", sections["Partly dressed: a role of the shell left uncovered"])
        self.assertIn("| ceiling native |", sections["Partly dressed: a role of the shell left uncovered"])
        self.assertEqual(cells[f"{BLOCK | 1:08X}"]["uncovered"], "ceiling native")
        # Partial in one context and native in another is mixed too.
        self.assertIn(f"| 3 | 1 | {room} |", sections["Dressed in one context, native in another"])

    def test_review_marks_close_open_contexts_and_list_what_waits(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        lining = "/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1"
        rows = {BLOCK | 1: row(BLOCK | 1, pieces=lining, lit_slots="1"), BLOCK | 3: row(BLOCK | 3),
                BLOCK | 4: row(BLOCK | 4, retail_visible="1")}
        keys = {cell: audit.runs.probe_key(family, context) for family, context, cell in probes}
        # The room's cave context is kept native on purpose; the passage was fitted by an agent.
        statuses = {keys[BLOCK | 3]: dict(review="intentional", outcome="native | dark | ", cell=f"{BLOCK | 3:08X}"),
                    keys[BLOCK | 4]: dict(agent=["fit"], cell=f"{BLOCK | 4:08X}")}
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", {STONE}, self.families, probes, rows, statuses)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
            with (Path(folder) / "cells.csv").open(encoding="utf-8") as stream:
                cells = {r["cell"]: r for r in csv.DictReader(stream)}
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        room, passage = f"{ROOM:08X}", f"{PASSAGE:08X}"
        self.assertEqual(cells[f"{BLOCK | 3:08X}"]["review"], "intentional")
        # Kept native on purpose: no longer a native gap, and the room is no longer mixed.
        self.assertNotIn(room, sections.get("Native families sharing some finishes with another palette", ""))
        self.assertNotIn("Dressed in one context, native in another", sections)
        self.assertIn(f"| {passage} |", sections["Awaiting review"])
        self.assertIn("| agent fit |", sections["Awaiting review"])
        self.assertIn("| intentional | 1 |", summary)
        # A re-check that measures the kept context differently reopens it.
        statuses[keys[BLOCK | 3]]["outcome"] = "native | lit | "
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", {STONE}, self.families, probes, rows, statuses)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        self.assertIn(f"| {room} |", sections["Changed since approval"])
        self.assertIn(room, sections["Native families sharing some finishes with another palette"])

    def test_partial_in_one_context_native_in_another_is_mixed(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        lining = "/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1"
        rows = {BLOCK | 1: row(BLOCK | 1, pieces=lining, lit_slots="1", surfaces="floor=9.0/9.0;wall=20.0/20.0;ceiling=0.0/9.0"),
                BLOCK | 3: row(BLOCK | 3), BLOCK | 4: row(BLOCK | 4, retail_visible="1")}
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", {STONE}, self.families, probes, rows)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        room = f"{ROOM:08X}"
        self.assertIn(f"| 3 | 1 | {room} |", sections["Dressed in one context, native in another"])


class SharedCeilingTest(unittest.TestCase):
    """A ceiling-only cap whose finish two palettes share is judged by the room it caps (#4697)."""

    OAK, FLAGS, VAULT_WALL, OTHER_FLOOR = 0x0800016C, 0x08000167, 0x08000184, 0x08000264
    CAP, VAULT = 0x0592000A, 0x05920007

    def setUp(self):
        # Two caps over a vault paved with the set's flags, one over a vault of another palette's floor. Both vaults
        # wear the same vault walls, outside the set.
        self.cells = {BLOCK | 1: (self.CAP, (self.OAK,)), BLOCK | 2: (self.VAULT, (self.FLAGS, self.VAULT_WALL)),
                      BLOCK | 3: (self.CAP, (self.OAK,)), BLOCK | 4: (self.VAULT, (self.FLAGS, self.VAULT_WALL)),
                      BLOCK | 5: (self.CAP, (self.OAK,)), BLOCK | 6: (self.VAULT, (self.OTHER_FLOOR, self.VAULT_WALL))}
        self.portals = {BLOCK | 1: [(0, BLOCK | 2)], BLOCK | 3: [(0, BLOCK | 4)], BLOCK | 5: [(0, BLOCK | 6)]}
        patches = {self.CAP: [(0, (0.0, 0.0, -1.0), 4.0, [])],
                   self.VAULT: [(0, (0.0, 0.0, 1.0), 0.0, []), (1, (1.0, 0.0, 0.0), 5.0, [])]}
        self.roles = audit.slot_roles(patches)
        self.finishes = frozenset({self.OAK, self.FLAGS})
        self.families = audit.group(self.cells, {self.CAP: [0], self.VAULT: [0, 1]}, self.portals, self.finishes)

    def test_a_cap_over_another_palettes_floor_is_out_of_the_set_and_listed_apart(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        caps = [cell for (shape, _), _, cell in probes if shape == self.CAP]
        self.assertEqual(sorted(caps), [BLOCK | 1, BLOCK | 5])
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", self.finishes, self.families, probes,
                         {cell: row(cell) for _, _, cell in probes}, roles=self.roles)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
            with (Path(folder) / "cells.csv").open(encoding="utf-8") as stream:
                cells = {r["cell"]: r for r in csv.DictReader(stream)}
            with (Path(folder) / "families.csv").open(encoding="utf-8") as stream:
                families = {r["shape"]: r for r in csv.DictReader(stream)}
        self.assertEqual(cells[f"{BLOCK | 1:08X}"]["scope"], "in set")
        self.assertEqual(cells[f"{BLOCK | 5:08X}"]["scope"], audit.CAPS_OTHER_ROOM)
        # The family stays in the set through its flagstone vaults; the vault itself draws its walls from outside it.
        self.assertEqual((families[f"{self.CAP:08X}"]["scope"], families[f"{self.VAULT:08X}"]["scope"]),
                         ("in set", "shares finishes"))
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        self.assertIn(f"{BLOCK | 1:08X}", sections["Native families drawing only the set's finishes"])
        self.assertNotIn(f"{BLOCK | 5:08X}", sections["Native families drawing only the set's finishes"])
        self.assertIn(f"{BLOCK | 5:08X}", sections["Native families sharing some finishes with another palette"])
        self.assertIn("2 of the cells are in families drawing only the set's finishes", summary)

    def test_only_a_ceiling_only_cell_is_judged_by_its_room(self):
        cap_over_other = next(context for context, members in self.families[self.CAP, ((0, self.OAK),)].items()
                              if BLOCK | 5 in members)
        self.assertEqual(audit.scope((self.CAP, ((0, self.OAK),)), cap_over_other, self.finishes, self.roles),
                         audit.CAPS_OTHER_ROOM)
        # The same cell drawing a floor of its own, or with no roles to read, keeps its family's scope.
        floored = audit.slot_roles({self.CAP: [(0, (0.0, 0.0, 1.0), 0.0, [])], self.VAULT: []})
        self.assertEqual(audit.scope((self.CAP, ((0, self.OAK),)), cap_over_other, self.finishes, floored), "in set")
        self.assertEqual(audit.scope((self.CAP, ((0, self.OAK),)), cap_over_other, self.finishes), "in set")

    def test_dressed_over_the_set_and_native_over_another_palette_is_not_mixed(self):
        probes = audit.plan(self.families, contexts_per_family=2, limit=10)
        rows = {cell: row(cell) for _, _, cell in probes}
        rows[BLOCK | 1] = row(BLOCK | 1, pieces="generated:MattekarTownSurround/MattekarDrudgeHall*1", lit_slots="1")
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", self.finishes, self.families, probes, rows, roles=self.roles)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        self.assertNotIn("Dressed in one context, native in another", sections)
        self.assertIn(f"{BLOCK | 5:08X}", sections["Native families sharing some finishes with another palette"])
        # Native over a second flagstone vault would be a missed context.
        cells = {**self.cells, BLOCK | 7: (self.CAP, (self.OAK,)), BLOCK | 8: (self.VAULT, (self.FLAGS,))}
        portals = {**self.portals, BLOCK | 7: [(1, BLOCK | 8)]}
        families = audit.group(cells, {self.CAP: [0], self.VAULT: [0, 1]}, portals, self.finishes)
        probes = audit.plan(families, contexts_per_family=3, limit=10)
        rows = {cell: row(cell) for _, _, cell in probes}
        rows[BLOCK | 1] = row(BLOCK | 1, pieces="generated:MattekarTownSurround/MattekarDrudgeHall*1", lit_slots="1")
        with tempfile.TemporaryDirectory() as folder:
            audit.report(Path(folder), "test", self.finishes, families, probes, rows, roles=self.roles)
            summary = (Path(folder) / "summary.md").read_text(encoding="utf-8")
        sections = {part.splitlines()[0]: part for part in summary.split("## ")[1:]}
        # Both flagstone contexts (cells 1, 3 and 7); the cap over the other palette stays out of the row.
        self.assertIn(f"| 3 | 1 | {self.CAP:08X} |", sections["Dressed in one context, native in another"])


class CarryForwardTest(unittest.TestCase):
    """--from: what a re-check rebuilds, and what it carries from the earlier report."""

    def test_open_rows_are_rebuilt_and_closed_ones_carried_unless_stale(self):
        dressed_lit = row(1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1", lit_slots="1",
                          stamp="now", probe_key="k")
        self.assertTrue(audit.needs_build(None, "k", "now", open_only=False))
        self.assertTrue(audit.needs_build(row(2, stamp="now", probe_key="k"), "k", "now", open_only=False))  # native
        self.assertTrue(audit.needs_build(dict(dressed_lit, settled="0"), "k", "now", open_only=False))  # unsettled
        self.assertTrue(audit.needs_build(dict(dressed_lit, lit_slots="0"), "k", "now", open_only=False))  # dark
        self.assertFalse(audit.needs_build(dressed_lit, "k", "now", open_only=False))
        # Built before a kit change: rebuilt, unless the user asks to look at open rows only.
        self.assertTrue(audit.needs_build(dict(dressed_lit, stamp="before"), "k", "now", open_only=False))
        self.assertFalse(audit.needs_build(dict(dressed_lit, stamp="before"), "k", "now", open_only=True))
        self.assertTrue(audit.needs_build(dict(row(2), stamp="before", probe_key="k"), "k", "now", open_only=True))
        # The cell now stands for another family or context (the exports changed): never carried.
        self.assertTrue(audit.needs_build(dressed_lit, "other", "now", open_only=True))

    def test_a_context_the_user_closed_is_carried_until_it_measures_differently(self):
        kept = row(2, stamp="now", probe_key="k")  # native and dark
        statuses = {"k": dict(review="intentional", outcome="native | dark | ")}
        self.assertFalse(audit.is_open(kept, statuses))
        self.assertFalse(audit.needs_build(kept, "k", "now", open_only=True, statuses=statuses))
        self.assertTrue(audit.reusable(dict(kept, stamp="before"), "k", "now", open_only=True, statuses=statuses))
        # A full re-check still rebuilds it after a change, so a regression shows.
        self.assertTrue(audit.needs_build(dict(kept, stamp="before"), "k", "now", open_only=False, statuses=statuses))
        # Unsettled, or measuring something else: open again.
        self.assertTrue(audit.is_open(dict(kept, settled="0"), statuses))
        self.assertTrue(audit.is_open(dict(kept, lit_slots="1"), {"k": dict(review="intentional", outcome="native | dark | ")}))

    def test_a_resumed_run_keeps_rows_built_for_its_probe_under_its_stamp(self):
        native = row(2, stamp="now", probe_key="k")
        dressed_lit = row(1, pieces="/Game/Mattekar/Rendition/WorldArt/Dungeons/Kit/SM_a.SM_a*1", lit_slots="1",
                          stamp="before", probe_key="k")
        # An open row built under this stamp is a finished result of this run: kept.
        self.assertTrue(audit.reusable(native, "k", "now", open_only=False))
        self.assertFalse(audit.reusable(dict(native, stamp="before"), "k", "now", open_only=False))
        self.assertFalse(audit.reusable(dressed_lit, "k", "now", open_only=False))
        self.assertTrue(audit.reusable(dressed_lit, "k", "now", open_only=True))
        self.assertFalse(audit.reusable(native, "other", "now", open_only=False))

    def test_a_probe_key_changes_with_the_context(self):
        family = (ROOM, ((0, STONE), (1, TIMBER)))
        self.assertEqual(audit.runs.probe_key(family, ((7, PASSAGE, ((0, STONE),)),)),
                         audit.runs.probe_key(family, ((7, PASSAGE, ((0, STONE),)),)))
        self.assertNotEqual(audit.runs.probe_key(family, ((7, PASSAGE, ((0, STONE),)),)),
                            audit.runs.probe_key(family, ((7, CAVE, ((0, OTHER),)),)))

    def test_a_report_written_before_runs_gives_its_set_from_the_summary(self):
        with tempfile.TemporaryDirectory() as folder:
            summary = ["# Dungeon coverage: cell-019E0114-and-3", "", "Finishes: 0800010B 08000133"]
            (Path(folder) / "summary.md").write_text("\n".join(summary), encoding="utf-8")
            self.assertEqual(audit.previous_meta(Path(folder)),
                             {"set": "cell-019E0114-and-3", "finishes": ["0800010B", "08000133"]})


if __name__ == "__main__":
    unittest.main()
