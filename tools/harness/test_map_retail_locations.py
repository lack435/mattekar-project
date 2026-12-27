"""derive_retail_locations: a synthetic retail exe's map-label rows merge into the catalog."""
from __future__ import annotations

import json
import struct
import tempfile
import unittest
from pathlib import Path

from tools.map import derive_retail_locations as derive

IMAGE_BASE = 0x400000
SECTION_RVA = 0x1000
TABLE_RVA = SECTION_RVA
TIMESTAMP = 0x557A956C


def make_exe(rows: list[tuple[int, int, int, int, str]], timestamp: int = TIMESTAMP) -> bytes:
    """A minimal 32-bit PE: one section holding the label rows, then their UTF-16 names."""
    names_rva = TABLE_RVA + derive.ROW_STRIDE * (len(rows) + 1)
    table = bytearray()
    names = bytearray()
    for x, y, width, height, name in rows:
        table += struct.pack("<IIIII", x, y, width, height, IMAGE_BASE + names_rva + len(names))
        names += name.encode("utf-16-le") + b"\0\0"
    table += b"\xef\xbe\xad\xde" + bytes(derive.ROW_STRIDE - 4)  # the garbage after retail's last row
    section = bytes(table + names)
    section += bytes(-len(section) % 0x200)
    header = bytearray(0x400)
    header[:2] = b"MZ"
    struct.pack_into("<I", header, 0x3C, 0x80)
    header[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHI", header, 0x84, 0x14C, 1, timestamp)
    struct.pack_into("<H", header, 0x94, 0xE0)
    struct.pack_into("<H", header, 0x98, 0x10B)
    struct.pack_into("<I", header, 0x98 + 28, IMAGE_BASE)
    section_header = 0x98 + 0xE0
    header[section_header:section_header + 8] = b".rdata\0\0"
    struct.pack_into("<IIII", header, section_header + 8, len(section), SECTION_RVA, len(section), 0x400)
    return bytes(header) + section


CATALOG = {
    "schema": 1,
    "source": "hand",
    "records": [
        {"id": "ac:city:hebian_to", "category": "city", "name": "Hebian-To", "description": "Sho coastal city.",
         "icon": "city", "east_west": 81.3, "north_south": -39.4, "maximum_visible_level": 8},
        {"id": "ac:outpost:eastwatch", "category": "outpost", "name": "Eastwatch", "icon": "outpost",
         "east_west": -43.1, "north_south": 90.3, "maximum_visible_level": 6},
        {"id": "ac:region:direlands", "category": "region", "name": "Direlands", "icon": "region",
         "east_west": -68.7, "north_south": -28.3, "maximum_visible_level": 8, "minimum_visible_level": 5},
    ],
    "retired_ids": [],
}
ROWS = [(224, 177, 7, 6, "Hebian-to"), (175, 145, 7, 6, "Yanshi"), (41, 25, 5, 5, "Silyun"),
        (112, 244, 5, 5, "Ulgrim's Island"), (131, 148, 7, 6, "Tufa")]


class DeriveRetailLocationsTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.catalog = self.directory / "canonical_pois_v1.json"
        self.catalog.write_text(derive.render(CATALOG), encoding="ascii")

    def run_derive(self, rows, **options) -> str:
        exe = self.directory / "acclient.exe"
        exe.write_bytes(make_exe(rows, **options))
        return derive.derive(exe, self.catalog, table_rva=TABLE_RVA, row_count=len(rows))

    def test_rows_merge_into_the_catalog(self):
        text = self.run_derive(ROWS)
        records = {record["id"]: record for record in json.loads(text)["records"]}
        for record in CATALOG["records"]:
            label = {"retail_label": True} if record["id"] == "ac:city:hebian_to" else {}
            self.assertEqual(records[record["id"]], {**record, **label}, "an existing record only gains the mark")
        self.assertEqual(sorted(records), ["ac:city:hebian_to", "ac:city:tufa", "ac:city:yanshi",
                                           "ac:landmark:ulgrims_island", "ac:outpost:eastwatch",
                                           "ac:outpost:silyun", "ac:region:direlands"])
        self.assertEqual(json.loads(text)["records"][-1]["id"], "ac:region:direlands",
                         "a hand-authored region sorts after the derived records")
        self.assertEqual(records["ac:city:yanshi"],
                         {"id": "ac:city:yanshi", "category": "city", "name": "Yanshi", "icon": "city",
                          "east_west": 42.3, "north_south": -13.1, "maximum_visible_level": 8, "retail_label": True})
        self.assertEqual(records["ac:outpost:silyun"]["maximum_visible_level"], 6)
        self.assertEqual(records["ac:landmark:ulgrims_island"]["name"], "Ulgrim's Island")
        self.assertEqual((records["ac:city:tufa"]["east_west"], records["ac:city:tufa"]["north_south"]),
                         (5.5, -14.9), "a Gharu'ndim town keeps its precise position")
        self.assertIn("0x557A956C", json.loads(text)["source"])

    def test_rerun_is_byte_identical(self):
        first = self.run_derive(ROWS)
        self.catalog.write_text(first, encoding="ascii")
        self.assertEqual(self.run_derive(ROWS), first)

    def test_shipped_catalog_rerun_is_byte_identical(self):
        shipped = derive.CATALOG.read_text(encoding="ascii")
        self.assertEqual(derive.render(derive.merge([], json.loads(shipped))), shipped,
                         "a rerun keeps the shipped catalog, its hand-authored regions included, byte for byte")

    def test_refuses_what_is_not_the_label_table(self):
        cases = {
            "another build": ([ROWS[1]], {"timestamp": 0x12345678}),
            "a rectangle past 255": ([(300, 10, 7, 6, "Yanshi")], {}),
            "an empty rectangle": ([(10, 10, 0, 6, "Yanshi")], {}),
            "a rectangle off the map's edge": ([(10, 252, 5, 5, "Silyun")], {}),
            "a control character": ([(10, 10, 7, 6, "Yan" + chr(7) + "shi")], {}),
            "a non-ASCII name": ([(10, 10, 7, 6, "Yanshi" + chr(0xE9))], {}),
            "an unknown label size": ([(10, 10, 6, 6, "Yanshi")], {}),
            "a repeated name": ([ROWS[1], ROWS[1]], {}),
        }
        for label, (rows, options) in cases.items():
            with self.subTest(label):
                with self.assertRaises(derive.DerivationError):
                    self.run_derive(rows, **options)

    def test_refuses_a_truncated_exe(self):
        exe = self.directory / "acclient.exe"
        exe.write_bytes(make_exe(ROWS)[:0x400 + 2 * derive.ROW_STRIDE])
        with self.assertRaises(derive.DerivationError):
            derive.derive(exe, self.catalog, table_rva=TABLE_RVA, row_count=len(ROWS))


if __name__ == "__main__":
    unittest.main()
