"""The world town index (issue #2620): which ACE world-database rows become town destinations."""
from pathlib import Path
import tempfile
import unittest

from tools.biome import town_index_v1 as town_index


def weenie(wcid, class_name, *, creature=True, attackable=None, looks_like_object=False):
    ints = f"VALUES ({wcid},   1,         {16 if creature else 128}) /* ItemType - Creature */;\n"
    bools = []
    if attackable is not None:
        bools.append(f"({wcid},  19, {attackable}) /* Attackable */")
    if looks_like_object:
        bools.append(f"({wcid},  83, True ) /* NpcLooksLikeObject */")
    text = (f"DELETE FROM `weenie` WHERE `class_Id` = {wcid};\n\n"
            "INSERT INTO `weenie` (`class_Id`, `class_Name`, `type`, `last_Modified`)\n"
            f"VALUES ({wcid}, '{class_name}', 10, '2005-02-09 10:00:00') /* Creature */;\n\n"
            "INSERT INTO `weenie_properties_int` (`object_Id`, `type`, `value`)\n" + ints)
    if bools:
        text += ("\nINSERT INTO `weenie_properties_bool` (`object_Id`, `type`, `value`)\nVALUES "
                 + "\n     , ".join(bools) + ";\n")
    return text


def instance(guid, wcid, cell, x, y, z, name, link=False):
    return ("INSERT INTO `landblock_instance` (`guid`, `weenie_Class_Id`, `obj_Cell_Id`, `origin_X`, "
            "`origin_Y`, `origin_Z`, `angles_W`, `angles_X`, `angles_Y`, `angles_Z`, `is_Link_Child`, "
            "`last_Modified`)\n"
            f"VALUES ({guid}, {wcid}, {cell}, {x}, {y}, {z}, 1, 0, 0, 0, {link}, "
            f"'2024-05-26 19:09:10'); /* {name} */\n")


class TownIndexTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        self.base, self.patches = root / "base", root / "patches"
        weenies = {
            "Creature/Human/00001 Shopkeeper.sql": weenie(1, "shopkeep", attackable="False"),
            "Creature/Drudge/00002 Drudge.sql": weenie(2, "drudge"),
            "Creature/Human/00003 Fishing Hole.sql": weenie(3, "fishinghole", attackable="False",
                                                            looks_like_object=True),
            "LifeStone/00004 Life Stone.sql": weenie(4, "lifestone", creature=False),
            "Door/00005 Door.sql": weenie(5, "door-aluvian-house", creature=False),
            "Creature/Human/00006 Guard.sql": weenie(6, "guard"),
        }
        for name, text in weenies.items():
            self.write(self.base / town_index.BASE_WEENIES / name, text)
        # The patch makes the guard an NPC.
        self.write(self.patches / town_index.PATCH_WEENIES / "Creature/Human/00006 Guard.sql",
                   weenie(6, "guard", attackable="False"))
        self.write(self.base / town_index.BASE_SQL / "A9B4.sql", "".join((
            instance("0x7A9B4000", 4, "0xA9B40000", 81.33, 11.8, 94, "Life Stone"),
            instance("0x7A9B4001", 1, "0xA9B40141", 139.234, 18.33, 94, "Shopkeeper"),
            instance("0x7A9B4002", 2, "0xA9B40000", 20, 20, 94, "Drudge", link=True),
            instance("0x7A9B4003", 3, "0xA9B40000", 30, 30, 94, "Fishing Hole"),
            instance("0x7A9B4004", 5, "0xA9B40000", 40, 40, 94, "Door"),
            instance("0x7A9B4005", 6, "0xA9B40000", 50, 50, 94, "Guard"),
        )))
        # An interior-only landblock (a dungeon) is never a town.
        self.write(self.base / town_index.BASE_SQL / "01D9.sql",
                   instance("0x701D9000", 1, "0x01D90105", 10, 10, 0, "Shopkeeper"))
        # A landblock whose patch removes its only outdoor destination drops out.
        self.write(self.base / town_index.BASE_SQL / "C6A9.sql",
                   instance("0x7C6A9000", 4, "0xC6A90000", 10, 10, 0, "Life Stone"))
        self.write(self.patches / town_index.PATCH_SQL / "C6A9.sql",
                   instance("0x7C6A9000", 2, "0xC6A90000", 10, 10, 0, "Drudge"))

    @staticmethod
    def write(path, text):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="ascii")

    def test_destinations_are_unattackable_creatures_and_landmarks_of_outdoor_blocks(self):
        data = town_index.encode(town_index.build_document(self.base, self.patches, "test"))
        index = town_index.TownIndex(data)
        self.assertEqual(sorted(index.blocks), [0xA9B4])
        self.assertEqual(index.blocks[0xA9B4], (
            town_index.Instance("npc", 0, 5000, 5000, 9400, False, "Guard"),
            town_index.Instance("lifestone", 0, 8133, 1180, 9400, False, "Life Stone"),
            town_index.Instance("npc", 0x141, 13923, 1833, 9400, False, "Shopkeeper"),
        ))
        # The tiers bind the exact bytes: any change moves the tag.
        self.assertEqual(index.tag(), town_index.TownIndex(data).tag())
        self.assertNotEqual(index.tag(), town_index.TownIndex(data.replace(b"Guard", b"Guarb")).tag())

    def test_malformed_indexes_are_refused(self):
        data = town_index.encode(town_index.build_document(self.base, self.patches, "test"))
        for bad in (data.replace(b'"lifestone"', b'"chest"'), data.replace(b'"0xA9B4"', b'"0xa9b4"'),
                    data.replace(b'"0xA9B4"', b'"0xFFB4"'), data.replace(b'"provenance"', b'"source"')):
            with self.assertRaises(town_index.TownIndexError):
                town_index.TownIndex(bad)

    def test_the_checked_in_index_loads(self):
        index = town_index.load()
        self.assertIn(0xA9B4, index.blocks)
        kinds = {row.kind for row in index.blocks[0xA9B4]}
        self.assertTrue({"lifestone", "well", "npc"} <= kinds)


if __name__ == "__main__":
    unittest.main()
