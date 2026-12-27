#!/usr/bin/env python3
"""Derive the map's town catalog from the player's retail acclient.exe (issue #2567).

Retail draws its map labels from a static table in acclient.exe: gmMapUI::PostInit
(VA 0x4A1FA0) calls gmMapUI::AddMapNote 53 times over gmMapUI_LocationRolloverInfo
{u32 X, Y, Width, Height; wchar_t* Name} rows at RVA 0x3AB490 (stride 0x14), in the
2015 build whose PE TimeDateStamp is 0x557A956C. X/Y/Width/Height are the label's
rectangle on retail's 256 x 256 map image. This script reads those rows and merges
them into the shipped catalog (ue/Plugins/AcBridge/Resources/Map/canonical_pois_v1.json):

    py tools\\map\\derive_retail_locations.py C:\\path\\to\\acclient.exe

(or set ACCLIENT_EXE). Only the derived catalog is committed: never the exe.

- A table name that matches an existing record (case-insensitive, punctuation folded)
  keeps that record as it is: canonical ids are never renamed (ADR 0026 section 6).
- Every record of the table carries `"retail_label": true`: a map made from the player's own
  DATs shows those of them that stand in its world (docs/map/poi-format.md).
- A new name becomes `ac:<category>:<slug>`. The category comes from the label's size:
  9x8 and 7x6 are cities, 5x5 outposts (castles, keeps and spires included), 11x12 and
  larger the islands, which are landmarks. Ulgrim's Island is 5x5 in the table but is an
  island, so it is a landmark too (owner decision).
- Position is the label rectangle's centre through a least-squares fit against the
  catalog's hand-placed cities (RMS 0.90 east-west, 0.68 north-south units, ~200 m).
  The six small Gharu'ndim towns use the more precise coordinates the music town table
  already carries (AcMusicTownContext.cpp).
- Neydisa and Bandit Castle stand at their castles, which are 840 m and 670 m from their labels
  (the buildings in client_cell_1.dat; the wiki gives the same coordinates).
- Existing records the table lacks (Eastwatch, Westwatch, the Town Network hubs, the
  landmarks) stay as they are. The output is deterministic: a rerun is byte-identical.
- The `region` records (islands and regions, `ac:region:<slug>`, issue #2569) are
  hand-authored from the Asheron's Call Community Wiki's map of Dereth; the table holds no
  region names. A rerun keeps them byte-identical, sorted after the other categories, and
  never matches a table row to one.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CATALOG = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Map" / "canonical_pois_v1.json"

EXPECTED_TIMESTAMP = 0x557A956C
TABLE_RVA = 0x3AB490
ROW_STRIDE = 0x14
ROW_COUNT = 53
MAXIMUM_NAME_CHARACTERS = 64

# Label-rectangle centre (cx, cy on the 256 x 256 map image) -> signed map coordinates.
EAST_WEST_SCALE = 0.8291
EAST_WEST_OFFSET = -105.71
NORTH_SOUTH_SCALE = -0.8316
NORTH_SOUTH_OFFSET = 109.94

SIZE_CATEGORIES = {(9, 8): "city", (7, 6): "city", (5, 5): "outpost"}
ISLAND_MINIMUM_SIZE = (11, 12)
# Folded name -> category, where the label's size says otherwise.
CATEGORY_OVERRIDES = {"ulgrimsisland": "landmark"}
# Folded name -> (east_west, north_south): each town's sign, as AcMusicTownContext.cpp places it, or its castle.
PRECISE_POSITIONS = {
    "tufa": (5.5, -14.9),
    "aljalima": (4.9, 7.3),
    "alarqas": (13.4, -31.2),
    "uziz": (28.4, -25.2),
    "khayyaban": (25.1, -47.5),
    "xarabydun": (16.1, -41.9),
    "neydisa": (17.6, 69.6),
    "banditcastle": (49.9, 66.4),
}
MAXIMUM_VISIBLE_LEVELS = {"city": 8, "outpost": 6, "landmark": 5}
CATEGORY_ORDER = ("city", "outpost", "landmark", "portal_hub", "region")
# Hand-authored categories the table never matches a row to.
HAND_AUTHORED_CATEGORIES = ("portal_hub", "region")
SOURCE = ("Town names from the retail acclient.exe map-label table (gmMapUI, PE TimeDateStamp 0x557A956C), "
          "positions estimated from each label's centre, derived by tools/map/derive_retail_locations.py; "
          "six Gharu'ndim towns placed at their town signs as AcMusicTownContext.cpp places them; earlier "
          "records compiled with reference to https://asheron.fandom.com/wiki/Ingame_Map; region and island "
          "labels placed where the Asheron's Call Community Wiki's map of Dereth names them")


class DerivationError(ValueError):
    """The exe or the catalog is not what this script can derive from."""


def fold(name: str) -> str:
    """Case and punctuation folded: Hebian-to and Hebian-To match."""
    return re.sub(r"[^0-9a-z]", "", name.lower())


def slug(name: str) -> str:
    """The id slug in the catalog's style: Qalaba'r -> qalabar, Hebian-To -> hebian_to."""
    return re.sub(r"[^0-9a-z]+", "_", name.lower().replace("'", "")).strip("_")


class PeImage:
    def __init__(self, data: bytes):
        self.data = data
        try:
            if data[:2] != b"MZ":
                raise DerivationError("not a PE image (no MZ header)")
            header = struct.unpack_from("<I", data, 0x3C)[0]
            if data[header:header + 4] != b"PE\0\0":
                raise DerivationError("not a PE image (no PE signature)")
            section_count, self.timestamp = struct.unpack_from("<HI", data, header + 6)
            optional_size = struct.unpack_from("<H", data, header + 20)[0]
            if struct.unpack_from("<H", data, header + 24)[0] != 0x10B:
                raise DerivationError("not a 32-bit PE image")
            self.image_base = struct.unpack_from("<I", data, header + 24 + 28)[0]
            self.sections = []
            offset = header + 24 + optional_size
            for _ in range(section_count):
                virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from("<IIII", data, offset + 8)
                self.sections.append((virtual_address, max(virtual_size, raw_size), raw_offset, raw_size))
                offset += 40
        except struct.error as error:
            raise DerivationError(f"truncated PE image: {error}") from None

    def offset_of(self, rva: int, length: int) -> int:
        for virtual_address, span, raw_offset, raw_size in self.sections:
            if virtual_address <= rva and rva + length <= virtual_address + min(span, raw_size):
                offset = raw_offset + rva - virtual_address
                if offset + length > len(self.data):
                    raise DerivationError(f"RVA 0x{rva:X} lies past the end of the file (truncated image)")
                return offset
        raise DerivationError(f"RVA 0x{rva:X} is not in the file")

    def wide_string(self, address: int) -> str:
        rva = address - self.image_base
        if rva < 0:
            raise DerivationError(f"name pointer 0x{address:X} is outside the image")
        characters = []
        for index in range(MAXIMUM_NAME_CHARACTERS + 1):
            unit = struct.unpack_from("<H", self.data, self.offset_of(rva + 2 * index, 2))[0]
            if unit == 0:
                return "".join(characters)
            characters.append(chr(unit))
        raise DerivationError(f"name at 0x{address:X} is longer than {MAXIMUM_NAME_CHARACTERS} characters")


def read_table(data: bytes, *, expected_timestamp: int = EXPECTED_TIMESTAMP, table_rva: int = TABLE_RVA,
               row_count: int = ROW_COUNT) -> list[dict]:
    """The label rows: name, x, y, width, height. Refuses another build or a row that is not a label."""
    image = PeImage(data)
    if image.timestamp != expected_timestamp:
        raise DerivationError(f"PE TimeDateStamp 0x{image.timestamp:08X} is not the expected build "
                              f"0x{expected_timestamp:08X}; the table address is only known for that build")
    rows = []
    seen = set()
    for index in range(row_count):
        x, y, width, height, name_address = struct.unpack_from(
            "<IIIII", data, image.offset_of(table_rva + index * ROW_STRIDE, ROW_STRIDE))
        if (not all(0 <= value <= 255 for value in (x, y, width, height)) or width == 0 or height == 0
                or x + width > 256 or y + height > 256):
            raise DerivationError(f"row {index}: rectangle ({x}, {y}, {width}, {height}) is outside 0..255")
        name = image.wide_string(name_address)
        if not name or not all(" " <= character <= "~" for character in name) or name != name.strip():
            raise DerivationError(f"row {index}: name {name!r} is not printable ASCII")
        if fold(name) in seen:
            raise DerivationError(f"row {index}: name {name!r} repeats")
        seen.add(fold(name))
        rows.append({"name": name, "x": x, "y": y, "width": width, "height": height})
    return rows


def category_for(row: dict) -> str:
    if fold(row["name"]) in CATEGORY_OVERRIDES:
        return CATEGORY_OVERRIDES[fold(row["name"])]
    size = (row["width"], row["height"])
    if size in SIZE_CATEGORIES:
        return SIZE_CATEGORIES[size]
    if size[0] >= ISLAND_MINIMUM_SIZE[0] and size[1] >= ISLAND_MINIMUM_SIZE[1]:
        return "landmark"
    raise DerivationError(f"{row['name']}: label size {size[0]}x{size[1]} has no category")


def position_for(row: dict) -> tuple[float, float]:
    if fold(row["name"]) in PRECISE_POSITIONS:
        return PRECISE_POSITIONS[fold(row["name"])]
    center_x = row["x"] + row["width"] / 2.0
    center_y = row["y"] + row["height"] / 2.0
    east_west = round(EAST_WEST_SCALE * center_x + EAST_WEST_OFFSET, 1) + 0.0
    north_south = round(NORTH_SOUTH_SCALE * center_y + NORTH_SOUTH_OFFSET, 1) + 0.0
    if not (-101.9 <= east_west <= 102.0 and -101.9 <= north_south <= 102.0):
        raise DerivationError(f"{row['name']}: ({east_west}, {north_south}) is off the map")
    return east_west, north_south


def merge(rows: list[dict], catalog: dict) -> dict:
    """The catalog with a record for every row: existing records only gain the label mark, new ones are appended."""
    records = [dict(record) for record in catalog["records"]]
    by_name = {}
    for record in records:
        if record.get("category") not in HAND_AUTHORED_CATEGORIES:
            by_name.setdefault(fold(record["name"]), record)
    taken = {record["id"] for record in records} | set(catalog.get("retired_ids", []))
    for row in rows:
        if fold(row["name"]) in by_name:
            by_name[fold(row["name"])]["retail_label"] = True
            continue
        category = category_for(row)
        record_id = f"ac:{category}:{slug(row['name'])}"
        if record_id in taken:
            raise DerivationError(f"{row['name']}: id {record_id} is already in use")
        taken.add(record_id)
        east_west, north_south = position_for(row)
        records.append({"id": record_id, "category": category, "name": row["name"], "icon": category,
                        "east_west": east_west, "north_south": north_south,
                        "maximum_visible_level": MAXIMUM_VISIBLE_LEVELS[category], "retail_label": True})

    def order(record: dict) -> tuple:
        category = record.get("category")
        rank = CATEGORY_ORDER.index(category) if category in CATEGORY_ORDER else len(CATEGORY_ORDER)
        return rank, record["id"]

    merged = dict(catalog)
    merged["source"] = SOURCE
    merged["records"] = sorted(records, key=order)
    return merged


def render(catalog: dict) -> str:
    """The catalog's own layout: one compact record per line, ASCII only."""
    lines = ["{"]
    for key, value in catalog.items():
        if key == "records":
            lines.append('  "records": [')
            entries = [json.dumps(record, separators=(",", ":"), ensure_ascii=True) for record in value]
            lines.append(",\n".join("    " + entry for entry in entries))
            lines.append("  ],")
        else:
            lines.append(f"  {json.dumps(key)}: {json.dumps(value, ensure_ascii=True)},")
    lines[-1] = lines[-1].rstrip(",")
    lines.append("}")
    return "\n".join(lines) + "\n"


def derive(exe: Path, catalog_path: Path, **table_options) -> str:
    rows = read_table(exe.read_bytes(), **table_options)
    catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
    return render(merge(rows, catalog))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("exe", nargs="?", default=os.environ.get("ACCLIENT_EXE"),
                        help="the player's acclient.exe (default: ACCLIENT_EXE)")
    parser.add_argument("--catalog", type=Path, default=CATALOG, help="the catalog to merge into and rewrite")
    arguments = parser.parse_args(argv)
    if not arguments.exe:
        parser.error("pass the acclient.exe path or set ACCLIENT_EXE")
    try:
        text = derive(Path(arguments.exe), arguments.catalog)
    except (DerivationError, OSError) as error:
        print(f"derive_retail_locations: {error}", file=sys.stderr)
        return 1
    arguments.catalog.write_bytes(text.encode("ascii"))
    print(f"wrote {arguments.catalog} ({text.count(chr(10) + '    {')} records)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
