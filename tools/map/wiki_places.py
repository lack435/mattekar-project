"""Build the world map's wiki places (ADR 0026): dungeon entrances and housing settlements, from the ACCPP wiki.

The Asheron's Call Community Preservation Project's offline wiki (MediaWiki, CC BY-SA 3.0) gives a name and map
coordinates for each place in two templates this tool reads from the raw wikitext (every stored revision, so each fact
is counted and the most common coordinate wins):

- ``{{Dungeon Maps | Dungeon = [[Name]] | Coordinates = 40.4N, 34.4E | ...}}``: the dungeon tables on town, region
  and dungeon pages, one row per dungeon entrance;
- ``{{Settlement | Name = Lilyglen Cottages | Coordinates = 48.0N 29.2E | Cottages = 7 | ...}}``: each housing
  settlement's infobox, with how many dwellings of each kind it has.

The input is the wiki database's text table (``mediawiki/text.ibd``), read as bytes as ``dungeon_names.py`` reads it.
A hand-maintained overrides file (``{"drop": [label or name], "rename": {label: name}, "ids": {label: id}}``) drops
or renames places, and keeps a page the wiki renamed at its old id: the tool never moves an id to another label by
itself, so a renamed page otherwise takes a new id and the old one retires. While the wiki's history still holds the
old label too, drop it. The output is the reviewed, committed list the game loads
beside its own catalog (``ue/Plugins/AcBridge/Resources/Map/wiki_places_v1.json``, the POI catalog format of
docs/map/poi-format.md): names and coordinates only, under the wiki's licence (NOTICE.md).

Usage:
    py tools/map/wiki_places.py --wiki-text out/accpp/mediawiki/text.ibd
"""

from __future__ import annotations

import argparse
import collections
import json
import mmap
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
sys.path.insert(0, str(REPO))
import manifest_io  # noqa: E402
from tools.map.dungeon_names import clean_name  # noqa: E402

MAP_RESOURCES = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Map"
DEFAULT_OUTPUT = MAP_RESOURCES / "wiki_places_v1.json"
DEFAULT_CATALOG = MAP_RESOURCES / "canonical_pois_v1.json"
DEFAULT_OVERRIDES = Path(__file__).resolve().parent / "wiki_places_overrides.json"
# Dungeon rows repeat across the many revisions of the pages that list them; a name the wiki gave only once is more
# likely a damaged or abandoned edit than a place.
MINIMUM_DUNGEON_MENTIONS = 2
# Places show from about a town's scale in (level 4: 8 x 8 landblocks to a tile), as the seen places do.
MAXIMUM_VISIBLE_LEVEL = 4
# A wiki place this close (map coordinates) to a catalog location of the same name is that location.
SAME_PLACE_COORDINATES = 0.5
# Two dungeon names this close that read the same once cleaned ("A Ruin" and "A Ruin (Rithwic)") are one entrance.
SAME_ENTRANCE_COORDINATES = 0.3
WORLD_MINIMUM = -101.9
WORLD_MAXIMUM = 102.0

_DUNGEON_MAPS = re.compile(rb"\{\{\s*Dungeon Maps\s*\|(.{0,1200}?)\}\}", re.S)
_SETTLEMENT = re.compile(rb"\{\{\s*Settlement\s*\|(.{0,4000}?)\}\}", re.S)
_COORDINATE = re.compile(r"(\d{1,3}(?:\.\d+)?)\s*([NS])[\s,;]+(\d{1,3}(?:\.\d+)?)\s*([EW])")
_LINK = re.compile(r"\[\[(?:[^\]|]*\|)?([^\]|]*)\]\]")
# "16.5N, 50.5W - Tumerok Fortification": a page named for where it is.
_COORDINATE_PREFIX = re.compile(r"^\s*\d{1,3}(?:\.\d+)?\s*[NS][\s,]+\d{1,3}(?:\.\d+)?\s*[EW]\s*-\s*")
_DISAMBIGUATION = re.compile(r"\s*\([^()]*\)\s*$")
# A name's letters as the wiki writes them: Latin letters (accented too), digits, spaces and a little punctuation
# (a typographic apostrophe among it). Anything else (a stray byte where a database page breaks a row) marks a damaged
# copy. The ranges are built from code points: the source stays ASCII.
_LATIN = chr(0xC0) + "-" + chr(0x24F)
_NAME_CHARACTERS = re.compile(
    "^[A-Za-z0-9" + _LATIN + "][A-Za-z0-9" + _LATIN + " '" + chr(0x2019) + r"\-,.!&:()]*$")
_REPLACEMENT_CHARACTER = chr(0xFFFD)
# A POI id as the game accepts one (AcMapPoi.cpp IsValidId): letters, digits, ".", "_", "-" and ":", with a ":", at
# most 256 bytes, never the Map's reserved "cluster:".
_VALID_ID = re.compile(r"[A-Za-z0-9._:-]{1,256}")
_GENERIC_SETTLEMENT = frozenset(("villa", "villas", "cottage", "cottages", "mansion", "mansions", "apartment",
                                 "apartments", "settlement"))
_DWELLINGS = (("Mansions", "mansion", "mansions"), ("Villas", "villa", "villas"),
              ("Cottages", "cottage", "cottages"), ("Apartments", "apartment", "apartments"))


def _field(body: bytes, name: str) -> str | None:
    found = re.search(rb"\|\s*" + re.escape(name.encode()) + rb"\s*=\s*([^\n]*)", body)
    return found.group(1).decode("utf-8", "replace").strip() if found else None


def parse_coordinates(text: str) -> tuple[float, float] | None:
    """'40.4N, 34.4E' -> (east_west, north_south), signed (east and north positive); None outside the world."""
    found = _COORDINATE.search(text)
    if not found:
        return None
    north_south = float(found.group(1)) * (1.0 if found.group(2) == "N" else -1.0)
    east_west = float(found.group(3)) * (1.0 if found.group(4) == "E" else -1.0)
    if not (WORLD_MINIMUM <= east_west <= WORLD_MAXIMUM and WORLD_MINIMUM <= north_south <= WORLD_MAXIMUM):
        return None
    return round(east_west, 1), round(north_south, 1)


def wiki_label(raw: str) -> str | None:
    """A template field's page link or text as the wiki names the place; None when it is damaged."""
    text = _LINK.sub(lambda match: match.group(1), raw).strip()
    if not text or _REPLACEMENT_CHARACTER in text or not _NAME_CHARACTERS.match(text):
        return None
    return text


def display_name(label: str) -> str | None:
    """What the Map shows: no coordinates naming the page, no disambiguation, ASCII (dungeon_names.clean_name)."""
    name = _COORDINATE_PREFIX.sub("", label)
    name = _DISAMBIGUATION.sub("", name) or name
    return clean_name(name.rstrip(" :"))


def slug(label: str) -> str:
    ascii_label = clean_name(label) or label
    return re.sub(r"[^a-z0-9]+", "_", ascii_label.lower()).strip("_")


def extract(data) -> tuple[dict[str, collections.Counter], dict[str, collections.Counter], dict[str, str]]:
    """(dungeon label -> coordinate counts, settlement label -> coordinate counts, settlement label -> description)."""
    dungeons: dict[str, collections.Counter] = collections.defaultdict(collections.Counter)
    settlements: dict[str, collections.Counter] = collections.defaultdict(collections.Counter)
    dwellings: dict[str, collections.Counter] = collections.defaultdict(collections.Counter)
    for match in _DUNGEON_MAPS.finditer(data):
        body = b"|" + match.group(1)  # the template's first field follows its name's bar
        name, where = _field(body, "Dungeon"), _field(body, "Coordinates")
        label = wiki_label(name) if name else None
        place = parse_coordinates(where) if where else None
        if label and place:
            dungeons[label][place] += 1
    for match in _SETTLEMENT.finditer(data):
        body = b"|" + match.group(1)
        name, where = _field(body, "Name"), _field(body, "Coordinates")
        label = wiki_label(name) if name else None
        place = parse_coordinates(where) if where else None
        if not label or not place or label.lower() in _GENERIC_SETTLEMENT or _COORDINATE_PREFIX.match(label):
            continue
        settlements[label][place] += 1
        parts = []
        for field, one, many in _DWELLINGS:
            count = _field(body, field)
            if count and count.isdigit() and int(count) > 0:
                parts.append(f"{int(count)} {one if int(count) == 1 else many}")
        if parts:
            dwellings[label][", ".join(parts)] += 1
    descriptions = {label: counts.most_common(1)[0][0].capitalize() + "." for label, counts in dwellings.items()}
    return dungeons, settlements, descriptions


def valid_id(identifier: str) -> bool:
    return bool(_VALID_ID.fullmatch(identifier)) and ":" in identifier and not identifier.lower().startswith("cluster:")


def _near(a: tuple[float, float], b: tuple[float, float], distance: float) -> bool:
    return abs(a[0] - b[0]) <= distance and abs(a[1] - b[1]) <= distance


def build_records(dungeons: dict[str, collections.Counter], settlements: dict[str, collections.Counter],
                  descriptions: dict[str, str], catalog: list[dict], overrides: dict,
                  reserved: frozenset[str] = frozenset(), earlier: dict[str, dict] | None = None) -> list[dict]:
    """The committed records: one per place, the catalog's own locations and the overrides' drops left out.

    Ids are stable (ADR 0026 section 6). A label the overrides map to an id ("ids": a page the wiki renamed, to its
    old id) takes that id. Otherwise a place keeps the earlier id (earlier: id -> record) its wiki label still gives
    when that record is the same kind within SAME_PLACE_COORDINATES, whatever either is called (so an overrides rename
    keeps it). Any other place takes its label's id, or its next free suffix: never an id in reserved (retired by an
    earlier list) nor one the earlier list gave. An earlier id nothing keeps retires: coordinates alone never move an
    id to another label, since distinct dungeons share entrances."""
    earlier = earlier or {}
    drop = {name.lower() for name in overrides.get("drop", [])}
    rename = overrides.get("rename", {})
    pinned = overrides.get("ids", {})
    for label, identifier in pinned.items():
        if not valid_id(identifier):
            raise ValueError(f"overrides ids: {label!r} -> {identifier!r} is not an id the game accepts")
        if identifier in reserved:
            raise ValueError(f"overrides ids: {label!r} -> {identifier!r} is retired; a retired id is never reused")
    if len(set(pinned.values())) != len(pinned):
        raise ValueError("overrides ids: two labels are pinned to one id")
    known = [(record["name"].lower(), (record["east_west"], record["north_south"])) for record in catalog]
    pending: list[tuple[str, str, dict]] = []

    def add(kind: str, label: str, counts: collections.Counter, description: str | None) -> None:
        if label.lower() in drop:
            return
        place = counts.most_common(1)[0][0]
        name = rename.get(label) or display_name(label)
        if not name or name.lower() in drop:
            return
        if any(known_name == name.lower() and _near(where, place, SAME_PLACE_COORDINATES) for known_name, where in known):
            return
        # The same name however the wiki spelled it ("ReedShark Lair", "Reedshark Lair") at the same entrance.
        if any(record["category"] == kind and slug(record["name"]) == slug(name) and
               _near((record["east_west"], record["north_south"]), place, SAME_ENTRANCE_COORDINATES)
               for _, _, record in pending):
            return
        record = {"id": "", "category": kind, "name": name, "icon": kind,
                  "east_west": place[0], "north_south": place[1], "maximum_visible_level": MAXIMUM_VISIBLE_LEVEL}
        if description:
            record["description"] = description
        pending.append((label, f"wiki:{kind}:{slug(label)}", record))

    # The most mentioned first, so of two names for one entrance the wiki's usual one is kept.
    for label in sorted(dungeons, key=lambda key: (-sum(dungeons[key].values()), key)):
        if sum(dungeons[label].values()) >= MINIMUM_DUNGEON_MENTIONS:
            add("dungeon", label, dungeons[label], None)
    for label in sorted(settlements, key=lambda key: (-sum(settlements[key].values()), key)):
        add("settlement", label, settlements[label], descriptions.get(label))

    def same_place(before: dict, record: dict) -> bool:
        return before["category"] == record["category"] and _near(
            (before["east_west"], before["north_south"]), (record["east_west"], record["north_south"]),
            SAME_PLACE_COORDINATES)

    taken: set[str] = set()
    for label, _, record in pending:
        if label in pinned:
            record["id"] = pinned[label]
            taken.add(pinned[label])
    # The earlier id the label still gives: its base, or a suffix of it.
    for _, base, record in pending:
        if record["id"]:
            continue
        for identifier in sorted(earlier):
            if (identifier == base or re.fullmatch(re.escape(base) + r"_\d+", identifier)) and \
                    identifier not in taken and same_place(earlier[identifier], record):
                record["id"] = identifier
                taken.add(identifier)
                break
    for _, base, record in pending:
        if record["id"]:
            continue
        identifier, suffix = base, 2
        while identifier in taken or identifier in reserved or identifier in earlier:
            identifier, suffix = f"{base}_{suffix}", suffix + 1
        record["id"] = identifier
        taken.add(identifier)
    records = [record for _, _, record in pending]
    records.sort(key=lambda record: record["id"])
    # The game rejects the whole file for one bad or repeated id, so none is written.
    identifiers = [record["id"] for record in records]
    if len(set(identifiers)) != len(identifiers) or not all(valid_id(identifier) for identifier in identifiers):
        raise ValueError("wiki places: an id is repeated or not one the game accepts")
    return records


def retired_ids(records: list[dict], previous: dict | None) -> list[str]:
    """The earlier list's retired ids, and its ids this one no longer has: reserved for good (ADR 0026 section 6)."""
    if not previous:
        return []
    active = {record["id"] for record in records}
    dropped = {record["id"] for record in previous.get("records", [])} - active
    return sorted(set(previous.get("retired_ids", [])) | dropped)


def document(records: list[dict], retired: list[str]) -> dict:
    result = {
        "schema": 1,
        "licence": "CC BY-SA 3.0",
        "source": "Asheron's Call Community Preservation Project wiki: dungeon entrances from its Dungeon Maps tables "
                  "and housing settlements from its Settlement infoboxes, by tools/map/wiki_places.py",
        "records": records,
    }
    if retired:
        result["retired_ids"] = retired
    return result


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--wiki-text", required=True, type=Path, help="the wiki database's mediawiki/text.ibd")
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--overrides", type=Path, default=DEFAULT_OVERRIDES)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args(argv)
    with args.wiki_text.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as data:
        dungeons, settlements, descriptions = extract(data)
    catalog = json.loads(args.catalog.read_text(encoding="utf-8"))["records"]
    overrides = json.loads(args.overrides.read_text(encoding="utf-8")) if args.overrides.exists() else {}
    previous = json.loads(args.output.read_text(encoding="utf-8")) if args.output.exists() else None
    reserved = frozenset(previous.get("retired_ids", [])) if previous else frozenset()
    earlier = {record["id"]: record for record in previous.get("records", [])} if previous else {}
    records = build_records(dungeons, settlements, descriptions, catalog, overrides, reserved, earlier)
    manifest_io.write_json_atomic(str(args.output), document(records, retired_ids(records, previous)), indent=2,
                                  encoding="utf-8", newline="\n", trailing_newline=True)
    kinds = collections.Counter(record["category"] for record in records)
    print(f"wiki_places: {kinds['dungeon']} dungeon entrances, {kinds['settlement']} settlements -> {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
