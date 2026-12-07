"""tools/map/dungeon_names.py: ADR 0058's dungeon name table from the community wiki's raw wikitext."""

import collections
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "map"))
import dungeon_names  # noqa: E402

LIST_ROWS = (
    b"| [[Glenden Wood Dungeon]]\n| 29.9N, 26.4E\n| None\n| [[Release]]\n| [[Glenden Wood Dungeon Quest]]\n"
    b"| [http://www.acmaps.com/map.php?id=01E3 ACMaps]\n|-\n"
    b"| [[Renegade Fortress (120+)|Renegade Fortress]]\n| 1.0N, 2.0E\n"
    b"| [http://acmaps.com/map.php?id=00CC ACMaps]\n"
)
# An older revision that named it differently, once.
OLD_REVISION = b"| [[Glendon Wood Dungeon]]\n| 29.9N\n| [http://www.acmaps.com/map.php?id=01E3 ACMaps]\n"
SUMMARIES = (
    b"{{Dungeon Summary\n |          Landblock = 01E3\n | Live Image Caption = Entrance to Some Other Name\n}}"
    b"{{Dungeon Summary\n |          Landblock = 5765\n | Live Image Caption = The Lost Ruins dungeon portal.\n}}"
    b"{{Dungeon Summary\n |          Landblock = 6047\n"
    b" | Live Image Caption = The portal is found at the base of the tree\n}}"
    b"{{Dungeon Summary\n |          Landblock = 7E02\n"
    b" | Live Image Caption = Black Ferah outside the Summoning Cave\n}}"
    b"{{Dungeon Summary\n |          Landblock = 00EA\n | Live Image Caption = Forge Golem\n}}"
    b"{{Dungeon Summary\n |          Landblock = 009E\n | Live Image Caption = Tanada House of Water\n}}"
    b"{{Dungeon Summary\n |          Landblock = F930\n | Live Image Caption = the Hive\n}}"
)


# A shared landblock: three caves, a quest page that lists it, and a portal of the ACE world database into two of them.
SHARED_ROWS = b"".join(
    b"| [[%s]]\n| [http://acmaps.com/map.php?id=00D1 ACMaps]\n|-\n" % name.encode()
    for name in ["Ancient Caves"] * 9 + ["Deeper Caves"] * 7 + ["Deepest Caves"] * 6 + ["Release"] * 8 + ["Cave Tour"])
ACE_DUMP = (
    "INSERT INTO `weenie_properties_string` VALUES (1,9001,1,'Deeper Caves'),(2,9002,1,'Portal to Deepest Caves'),"
    "(3,9003,1,'Some Other Place');\n"
    "INSERT INTO `weenie_properties_position` VALUES (1,9001,2,13699527,1,2,3,1,0,0,0),"
    "(2,9002,2,13697719,1,2,3,1,0,0,0),(3,9002,2,13697720,1,2,3,1,0,0,0),(4,9003,2,13699527,1,2,3,1,0,0,0),"
    "(5,9001,12,13697719,1,2,3,1,0,0,0);\n")


class DungeonNamesTests(unittest.TestCase):
    def candidates(self):
        return dungeon_names.extract_candidates(LIST_ROWS + OLD_REVISION + LIST_ROWS + SUMMARIES)

    def test_list_rows_name_landblocks_and_win_over_captions(self):
        names = dungeon_names.choose_names(self.candidates(), {})
        self.assertEqual(names[0x01E3], "Glenden Wood Dungeon")  # the common name, not the old one or the caption
        self.assertEqual(names[0x00CC], "Renegade Fortress")  # the level tag is not part of the name

    def test_a_caption_names_a_landblock_no_list_row_names_when_it_reads_like_a_name(self):
        names = dungeon_names.choose_names(self.candidates(), {})
        self.assertEqual(names[0x5765], "The Lost Ruins")
        self.assertNotIn(0x6047, names)  # a sentence about a picture is not a name
        self.assertNotIn(0x7E02, names)  # nor is a picture's description that only mentions the place
        self.assertNotIn(0x00EA, names)  # nor the creature in the picture: no word for a place
        self.assertEqual(names[0x009E], "Tanada House of Water")  # a place word heading "X of Y"
        self.assertEqual(names[0xF930], "The Hive")  # capitalised as a title

    def test_a_name_pairs_only_with_its_own_rows_map(self):
        rows = (b"| [[Mapless Ruin]]\n| 1.0N, 2.0E\n|-\n| [[Hidden Vault]]\n| 3.0N\n"
                b"| [http://acmaps.com/map.php?id=0150 ACMaps]\n")
        candidates = dungeon_names.extract_candidates(rows)
        self.assertEqual(dict(candidates[0x0150]), {"Hidden Vault": 1})  # not the row above, across its |-

    def test_a_shared_landblock_seeds_each_dungeon_a_portal_lands_in(self):
        with tempfile.TemporaryDirectory() as directory:
            dump = Path(directory) / "dump.sql"
            dump.write_text(ACE_DUMP, encoding="utf-8")
            destinations = dungeon_names.ace_world.parse_destinations(dump)
        self.assertIn(("Deeper Caves", 0x00D109C7), destinations)  # only Destination positions (type 2)
        self.assertNotIn(("Deeper Caves", 0x00D102B7), destinations)
        candidates = dungeon_names.filter_candidates(dungeon_names.extract_candidates(SHARED_ROWS), {"Release"}, [])
        self.assertEqual(set(candidates[0x00D1]), {"Ancient Caves", "Deeper Caves", "Deepest Caves"})  # the quest and
        # the one-off mention are gone
        seeds = dungeon_names.seed_shared(candidates, dungeon_names.portal_cells(destinations))
        self.assertEqual(seeds[0x00D1], [("Deeper Caves", [0x09C7]), ("Deepest Caves", [0x02B7, 0x02B8])])
        names = dungeon_names.choose_names(candidates, {}, seeds)
        self.assertEqual(names[0x00D1], "Ancient Caves")  # the landblock keeps the name no portal places
        entries = dungeon_names.table(names, seeds)["entries"]
        self.assertEqual(entries, [{"landblock": "0x00D1", "name": "Ancient Caves"},
                                   {"landblock": "0x00D1", "name": "Deeper Caves", "cells": [0x09C7]},
                                   {"landblock": "0x00D1", "name": "Deepest Caves", "cells": [0x02B7, 0x02B8]}])

    def test_a_cell_two_names_land_in_seeds_neither(self):
        candidates = {0x545C: collections.Counter({"Storehouse": 9, "Lower Level": 7, "Middle Level": 7})}
        portals = {0x545C: {"lower level": {0x0619}, "middle level": {0x0619, 0x0620}}}
        self.assertEqual(dungeon_names.seed_shared(candidates, portals), {0x545C: [("Middle Level", [0x0620])]})

    def test_hand_seeds_place_what_no_portal_does_and_win_over_a_portal_seed(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "overrides.json"
            path.write_text(json.dumps({"seeds": {"0x6243": {"Lair": ["0x0108", "0x0100"], "Antechamber": ["0x05A6"]}}}),
                            encoding="utf-8")
            hand = dungeon_names.load_overrides(path)[3]
            self.assertEqual(hand, {0x6243: [("Antechamber", [0x05A6]), ("Lair", [0x0100, 0x0108])]})
            for bad in ({"0x6243": {"[[markup]]": ["0x0100"]}}, {"0x6243": {"Lair": ["0x0042"]}},
                        {"0x6243": {"Lair": []}}, {"6243": {"Lair": ["0x0100"]}}):
                path.write_text(json.dumps({"seeds": bad}), encoding="utf-8")
                with self.assertRaises(ValueError):
                    dungeon_names.load_overrides(path)
        portal = {0x6243: [("Lair", [0x0300]), ("Offering Room", [0x05A6, 0x0700])]}
        merged = dungeon_names.add_hand_seeds(portal, hand)
        self.assertEqual(merged[0x6243], [("Antechamber", [0x05A6]), ("Lair", [0x0100, 0x0108]),
                                          ("Offering Room", [0x0700])])  # the hand's cells and names win
        candidates = {0x6243: collections.Counter({"Antechamber": 9, "Lair": 8, "Offering Room": 2})}
        self.assertEqual(dungeon_names.choose_names(candidates, {}, merged)[0x6243], "Antechamber")  # all placed: the
        # most common names the rest

    def test_a_landblock_with_one_dungeon_takes_no_seed(self):
        candidates = dungeon_names.filter_candidates(self.candidates(), set(), [])
        seeds = dungeon_names.seed_shared(candidates, {0x01E3: {"glenden wood dungeon": {0x0100}}})
        self.assertEqual(seeds, {})  # its one name names the whole landblock already

    def test_overrides_replace_and_drop(self):
        names = dungeon_names.choose_names(self.candidates(), {"0x01E3": "Glenden Wood", "0x00CC": None})
        self.assertEqual(names[0x01E3], "Glenden Wood")
        self.assertNotIn(0x00CC, names)
        with self.assertRaises(ValueError):
            dungeon_names.choose_names(self.candidates(), {"0x01E3": "[[markup]]"})

    def test_clean_name_is_ascii_and_free_of_markup(self):
        self.assertEqual(dungeon_names.clean_name("Hunter" + chr(0x2019) + "s Lair"), "Hunter's Lair")
        self.assertIsNone(dungeon_names.clean_name("{{Template}}"))
        self.assertIsNone(dungeon_names.clean_name("x" * 200))

    def test_the_tool_writes_a_sorted_table_of_ids_and_names(self):
        with tempfile.TemporaryDirectory() as directory:
            wiki = Path(directory) / "text.ibd"
            wiki.write_bytes(LIST_ROWS + SUMMARIES)
            overrides = Path(directory) / "overrides.json"
            overrides.write_text(json.dumps({"overrides": {"0x00CC": None}, "ignore_patterns": [" Quest$"]}),
                                 encoding="utf-8")
            dump = Path(directory) / "dump.sql"
            dump.write_text(ACE_DUMP, encoding="utf-8")
            output = Path(directory) / "dungeon_names_v1.json"
            self.assertEqual(dungeon_names.main(["--wiki-text", str(wiki), "--overrides", str(overrides),
                                                 "--ace-world", str(dump), "--output", str(output)]), 0)
            document = json.loads(output.read_text(encoding="ascii"))
        self.assertEqual(document["schema"], "mattekar.dungeon-names.v1")
        self.assertEqual(document["entries"], [{"landblock": "0x009E", "name": "Tanada House of Water"},
                                               {"landblock": "0x01E3", "name": "Glenden Wood Dungeon"},
                                               {"landblock": "0x5765", "name": "The Lost Ruins"},
                                               {"landblock": "0xF930", "name": "The Hive"}])


if __name__ == "__main__":
    unittest.main()
