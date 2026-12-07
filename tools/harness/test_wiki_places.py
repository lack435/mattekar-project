"""tools/map/wiki_places.py: the world map's dungeon entrances and settlements from the wiki's raw wikitext."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "map"))
import wiki_places  # noqa: E402


def dungeon_row(name: str, coordinates: str) -> bytes:
    return ("{{Dungeon Maps\n |         Dungeon = %s\n |     Coordinates = %s\n |       ACmaps ID = 0163\n}}\n"
            % (name, coordinates)).encode()


def settlement(name: str, coordinates: str, cottages: int = 0, villas: int = 0) -> bytes:
    return ("{{Settlement\n |               Name = %s\n |             Villas = %d\n |           Cottages = %d\n"
            " |        Coordinates = %s\n}}\n" % (name, villas, cottages, coordinates)).encode()


WIKI = b"".join([
    # Two revisions agree; one older one had it elsewhere: the common coordinate wins.
    dungeon_row("[[Holtburg Redoubt]]", "40.4N, 34.4E"),
    dungeon_row("[[Holtburg Redoubt]]", "40.4N, 34.4E"),
    dungeon_row("[[Holtburg Redoubt]]", "40.9N, 34.4E"),
    # A disambiguated page and its plain twin at the same entrance are one place, named without the disambiguation.
    dungeon_row("[[A Ruin (Arwic)|A Ruin]]", "33.0N, 54.9E"),
    dungeon_row("[[A Ruin (Arwic)|A Ruin]]", "33.0N, 54.9E"),
    dungeon_row("[[A Ruin]]", "33.1N, 54.9E"),
    dungeon_row("[[A Ruin]]", "33.1N, 54.9E"),
    # One entrance the wiki spells two ways: one place, under its usual spelling.
    dungeon_row("[[ReedShark Lair]]", "12.3S, 48.3E") * 3,
    dungeon_row("[[Reedshark Lair:]]", "12.2S, 48.3E") * 2,
    # Another "A Ruin" across the world is its own place.
    dungeon_row("[[A Ruin (Yanshi)]]", "13.0S, 47.3E"),
    dungeon_row("[[A Ruin (Yanshi)]]", "13.0S, 47.3E"),
    # A page named for where it is.
    dungeon_row("[[16.5N, 50.5W - Tumerok Fortification]]", "16.5N, 50.5W"),
    dungeon_row("[[16.5N, 50.5W - Tumerok Fortification]]", "16.5N, 50.5W"),
    # Mentioned once only: left out.
    dungeon_row("[[Glendon Wod]]", "29.9N, 26.4E"),
    # A copy broken by a database page boundary: left out.
    dungeon_row("A Red\x01\x02K#9", "21.1S, 2.2W") * 2,
    # Off the map: left out.
    dungeon_row("[[Nowhere]]", "120.0N, 10.0E") * 2,
    # A catalog town of the same name at the same place: the catalog's.
    dungeon_row("[[Holtburg]]", "42.1N, 33.6E") * 2,
    dungeon_row("[[Dropped Cave]]", "1.0N, 1.0E") * 2,
    settlement("Lilyglen Cottages", "48.0N 29.2E", cottages=7),
    settlement("Amarand Villas", "38.6N, 9.6W", cottages=1, villas=4),
    settlement("Cottages", "10.0N, 10.0E", cottages=3),  # a generic name is no name
    settlement("10.6N, 69.5E - Villa", "10.6N, 69.5E", villas=1),  # nor is a place named for where it is
])
CATALOG = {"schema": 1, "records": [
    {"id": "ac:city:holtburg", "category": "city", "name": "Holtburg", "icon": "city", "east_west": 33.6,
     "north_south": 42.1}]}
OVERRIDES = {"drop": ["Dropped Cave"]}


class WikiPlacesTests(unittest.TestCase):
    def build(self) -> dict[str, dict]:
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "text.ibd").write_bytes(WIKI)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            (root / "overrides.json").write_text(json.dumps(OVERRIDES), encoding="utf-8")
            output = root / "wiki_places_v1.json"
            self.assertEqual(wiki_places.main([
                "--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                "--overrides", str(root / "overrides.json"), "--output", str(output)]), 0)
            document = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(document["schema"], 1)
        self.assertEqual(document["licence"], "CC BY-SA 3.0")
        return {record["id"]: record for record in document["records"]}

    def test_dungeon_entrances_take_the_wikis_usual_coordinates(self):
        records = self.build()
        redoubt = records["wiki:dungeon:holtburg_redoubt"]
        self.assertEqual((redoubt["name"], redoubt["category"], redoubt["icon"]), ("Holtburg Redoubt", "dungeon", "dungeon"))
        self.assertEqual((redoubt["east_west"], redoubt["north_south"]), (34.4, 40.4))
        self.assertEqual(redoubt["maximum_visible_level"], wiki_places.MAXIMUM_VISIBLE_LEVEL)

    def test_one_entrance_under_two_page_names_is_one_place_and_namesakes_elsewhere_stay(self):
        ruins = [record for record in self.build().values() if record["name"] == "A Ruin"]
        self.assertEqual(sorted((ruin["east_west"], ruin["north_south"]) for ruin in ruins), [(47.3, -13.0), (54.9, 33.0)])

    def test_one_entrance_spelled_two_ways_is_one_place(self):
        lairs = [record["name"] for record in self.build().values() if record["name"].lower() == "reedshark lair"]
        self.assertEqual(lairs, ["ReedShark Lair"])

    def test_a_page_named_for_its_coordinates_shows_its_name(self):
        names = {record["name"] for record in self.build().values()}
        self.assertIn("Tumerok Fortification", names)

    def test_damaged_rare_off_map_catalog_and_dropped_names_are_left_out(self):
        names = {record["name"] for record in self.build().values()}
        for left_out in ("Glendon Wod", "Nowhere", "Holtburg", "Dropped Cave"):
            self.assertNotIn(left_out, names)
        self.assertFalse(any(name.startswith("A Red") for name in names))

    def test_settlements_are_named_and_say_what_they_hold(self):
        settlements = {record["name"]: record for record in self.build().values() if record["category"] == "settlement"}
        self.assertEqual(set(settlements), {"Lilyglen Cottages", "Amarand Villas"})
        self.assertEqual(settlements["Lilyglen Cottages"]["description"], "7 cottages.")
        self.assertEqual(settlements["Amarand Villas"]["description"], "4 villas, 1 cottage.")
        self.assertEqual((settlements["Amarand Villas"]["east_west"], settlements["Amarand Villas"]["north_south"]),
                         (-9.6, 38.6))

    def test_a_place_a_regeneration_drops_keeps_its_id_reserved(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "text.ibd").write_bytes(WIKI)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            (root / "overrides.json").write_text("{}", encoding="utf-8")
            output = root / "wiki_places_v1.json"
            arguments = ["--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                         "--overrides", str(root / "overrides.json"), "--output", str(output)]
            wiki_places.main(arguments)
            self.assertNotIn("retired_ids", json.loads(output.read_text(encoding="utf-8")))
            (root / "overrides.json").write_text(json.dumps({"drop": ["Holtburg Redoubt"]}), encoding="utf-8")
            wiki_places.main(arguments)
            document = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(document["retired_ids"], ["wiki:dungeon:holtburg_redoubt"])
            self.assertNotIn("wiki:dungeon:holtburg_redoubt", {record["id"] for record in document["records"]})
            (root / "overrides.json").write_text("{}", encoding="utf-8")
            wiki_places.main(arguments)
            # Back in the list, the place takes a new id; the old one stays reserved.
            document = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(document["retired_ids"], ["wiki:dungeon:holtburg_redoubt"])
            returned = [record for record in document["records"] if record["name"] == "Holtburg Redoubt"]
            self.assertEqual([record["id"] for record in returned], ["wiki:dungeon:holtburg_redoubt_2"])

    def test_another_place_never_takes_an_id_an_earlier_list_gave(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            (root / "overrides.json").write_text("{}", encoding="utf-8")
            output = root / "wiki_places_v1.json"
            arguments = ["--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                         "--overrides", str(root / "overrides.json"), "--output", str(output)]
            (root / "text.ibd").write_bytes(dungeon_row("[[Foo, Bar]]", "10.0N, 10.0E") * 2)
            wiki_places.main(arguments)
            # The wiki drops "Foo, Bar"; a different Foo Bar elsewhere slugs to the same id.
            (root / "text.ibd").write_bytes(dungeon_row("[[Foo Bar]]", "50.0S, 50.0W") * 2)
            wiki_places.main(arguments)
            document = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual([record["id"] for record in document["records"]], ["wiki:dungeon:foo_bar_2"])
            self.assertEqual(document["retired_ids"], ["wiki:dungeon:foo_bar"])
            # Regenerated unchanged, every id stays as it is.
            wiki_places.main(arguments)
            again = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(again, document)

    def test_a_place_the_overrides_rename_keeps_its_id(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "text.ibd").write_bytes(WIKI)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            (root / "overrides.json").write_text("{}", encoding="utf-8")
            output = root / "wiki_places_v1.json"
            arguments = ["--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                         "--overrides", str(root / "overrides.json"), "--output", str(output)]
            wiki_places.main(arguments)
            (root / "overrides.json").write_text(json.dumps({"rename": {"Holtburg Redoubt": "The Redoubt"}}),
                                                 encoding="utf-8")
            wiki_places.main(arguments)
            document = json.loads(output.read_text(encoding="utf-8"))
            records = {record["id"]: record for record in document["records"]}
            self.assertEqual(records["wiki:dungeon:holtburg_redoubt"]["name"], "The Redoubt")
            self.assertNotIn("retired_ids", document)

    def test_a_page_the_wiki_renamed_keeps_its_id_only_when_the_overrides_say_so(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            (root / "overrides.json").write_text("{}", encoding="utf-8")
            output = root / "wiki_places_v1.json"
            arguments = ["--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                         "--overrides", str(root / "overrides.json"), "--output", str(output)]
            (root / "text.ibd").write_bytes(dungeon_row("[[Old Cave]]", "10.0N, 10.0E") * 2)
            wiki_places.main(arguments)
            first = output.read_text(encoding="utf-8")
            (root / "text.ibd").write_bytes(dungeon_row("[[Renamed Cave]]", "10.1N, 10.0E") * 2)
            # Coordinates alone are no proof it is the same place: the new name takes its own id, the old one retires.
            wiki_places.main(arguments)
            document = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual([record["id"] for record in document["records"]], ["wiki:dungeon:renamed_cave"])
            self.assertEqual(document["retired_ids"], ["wiki:dungeon:old_cave"])
            # The overrides say it is: it keeps its id.
            output.write_text(first, encoding="utf-8")
            (root / "overrides.json").write_text(json.dumps({"ids": {"Renamed Cave": "wiki:dungeon:old_cave"}}),
                                                 encoding="utf-8")
            wiki_places.main(arguments)
            document = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual([(record["id"], record["name"]) for record in document["records"]],
                             [("wiki:dungeon:old_cave", "Renamed Cave")])
            self.assertNotIn("retired_ids", document)

    def test_a_bad_or_repeated_pinned_id_is_refused_before_anything_is_written(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            (root / "text.ibd").write_bytes(WIKI)
            (root / "catalog.json").write_text(json.dumps(CATALOG), encoding="utf-8")
            output = root / "wiki_places_v1.json"
            arguments = ["--wiki-text", str(root / "text.ibd"), "--catalog", str(root / "catalog.json"),
                         "--overrides", str(root / "overrides.json"), "--output", str(output)]
            for ids in ({"Holtburg Redoubt": "no colon here"}, {"Holtburg Redoubt": "wiki:dungeon:x y"},
                        {"Holtburg Redoubt": "wiki:dungeon:cave\n"},
                        {"Holtburg Redoubt": "wiki:dungeon:same", "A Ruin (Arwic)": "wiki:dungeon:same"}):
                (root / "overrides.json").write_text(json.dumps({"ids": ids}), encoding="utf-8")
                with self.assertRaises(ValueError, msg=str(ids)):
                    wiki_places.main(arguments)
                self.assertFalse(output.exists(), str(ids))


if __name__ == "__main__":
    unittest.main()
