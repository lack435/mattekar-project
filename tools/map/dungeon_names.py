"""Build ADR 0058's dungeon name table from the ACCPP community wiki's data.

Dungeon names are not in the DATs. The Asheron's Call Community Preservation Project's offline wiki
(MediaWiki, CC BY-SA 3.0) names each dungeon's landblock in two places this tool reads from the raw
wikitext (every stored revision, so each fact is counted, and the most common name wins):

- the dungeon list tables: a row's ``[[Name]]`` followed by its ``acmaps.com/map.php?id=XXXX`` link;
- the ``{{Dungeon Summary}}`` infoboxes: ``Landblock = XXXX`` with the page's ``Live Image Caption``.

The wiki names landblocks, never cells. Where a landblock holds several dungeons, each name that a portal of the ACE
world database lands in gets that cell as its seed (ADR 0058 section 5, the owner's ruling): the game names the area
holding it. Only the cell numbers are taken, at build time (``--ace-world``, else the newest dump ``tools/ace_world.py``
finds). Where no portal tells a landblock's dungeons apart, the overrides file seeds them by hand (``seeds``): cells of
each area, matched to its wiki name from what the wiki says is there.

The input is the wiki database's text table (``mediawiki/text.ibd`` from the release's
``docker/seed/db-data.tar.gz``), read as bytes: its wikitext is stored plain, so no database server
is needed. A hand-maintained overrides file corrects or drops names. The output is the reviewed,
committed table the game reads (``ue/Plugins/AcBridge/Resources/Map/dungeon_names_v1.json``); it
carries landblock ids, names and seed cell indices only, by the owner's rulings recorded in ADR 0058 section 5.

Usage:
    py tools/map/dungeon_names.py --wiki-text out/accpp/mediawiki/text.ibd
"""

from __future__ import annotations

import argparse
import collections
import json
import mmap
import re
import sys
import unicodedata
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
sys.path.insert(0, str(REPO))
import manifest_io  # noqa: E402
from tools import ace_world  # noqa: E402

SCHEMA = "mattekar.dungeon-names.v1"
DEFAULT_OUTPUT = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Map" / "dungeon_names_v1.json"
DEFAULT_OVERRIDES = Path(__file__).resolve().parent / "dungeon_names_overrides.json"
MAXIMUM_NAME_BYTES = 128
# A landblock's other names count only when the wiki gives them this often: one-off mentions are quests passing by.
MINIMUM_SHARED_MENTIONS = 5
# The most seed cells one name carries (the game's bound).
MAXIMUM_SEED_CELLS = 16

_HEX = rb"([0-9A-Fa-f]{4})"
_LIST_ROW = re.compile(
    rb"\|\s*\[\[([^\]\|\n]+)(?:\|[^\]\n]*)?\]\]\s*\n"  # | [[Name]] (or [[Name|shown]])
    rb"(?:\|(?![-}])[^\n]*\n){0,5}?"                   # coordinates, level, release, quests: same row (no |- or |})
    rb"\|\s*\[https?://(?:www\.)?acmaps\.com/map\.php\?id=" + _HEX)
_SUMMARY = re.compile(rb"\{\{Dungeon Summary(.{0,3000}?)\n\}\}", re.S)
_SUMMARY_LANDBLOCK = re.compile(rb"\|\s*Landblock\s*=\s*" + _HEX + rb"\s*\n")
_SUMMARY_CAPTION = re.compile(rb"\|\s*Live Image Caption\s*=\s*([^\n|]*)")
# Typographic quotes and dashes to their ASCII forms (the committed table is ASCII, as every repo file is).
_ASCII_REPLACEMENTS = {chr(0x2018): "'", chr(0x2019): "'", chr(0x201C): '"', chr(0x201D): '"',
                       chr(0x2013): "-", chr(0x2014): "-"}
_PREFIXES = ("the entrance to ", "entrance to ", "portal to the ", "portal to ", "hidden entrance: ")
_SUFFIXES = (" dungeon portal", " portal", " entrance", " (dungeon)")
# An infobox caption describes its picture (often a creature or an NPC); it names the dungeon only when it reads
# like a place's name: no sentence or "X in Y" phrase, and a word for a place ending it or its "X of Y" head.
_CAPTION_SENTENCE = re.compile(
    r"(^|\s)(is|are|was|that|which|found|at|in|on|with|lead|leads|located|outside|inside|near|beside|above|below)"
    r"(\s|$)", re.I)
_CAPTION_PLACES = frozenset((
    "barracks", "bunker", "castle", "catacombs", "cave", "cavern", "caverns", "citadel", "cloister", "corner", "courtyard",
    "crypt", "dungeon", "edifice", "excavation", "facility", "factory", "fort", "fortress", "foundry", "gauntlet",
    "gateway", "grounds", "halls", "haven", "hausu", "hive", "holding", "house", "keep", "laboratory", "lair", "mine",
    "nest", "niche", "oubliette", "path", "plane", "prison", "priory", "quarry", "rest", "room", "ruins",
    "sanatorium", "sanctum", "sewers", "stockpile", "stronghold", "temple", "tomb", "tower", "tunnels", "vault",
    "warren"))
MAXIMUM_CAPTION_NAME = 48


def caption_name(raw: str) -> str | None:
    """An infobox caption as a dungeon name, or None when it describes its picture rather than naming a place."""
    name = clean_name(raw)
    if not name or len(name) > MAXIMUM_CAPTION_NAME or _CAPTION_SENTENCE.search(name):
        return None
    head = name.split(" of ")[0]
    if name.split()[-1].lower() not in _CAPTION_PLACES and head.split()[-1].lower() not in _CAPTION_PLACES:
        return None
    return name[0].upper() + name[1:]
# A level requirement in a page name ("Renegade Fortress (120+)") is not part of the place's name.
_LEVEL_TAG = re.compile(r"\s*\((\d+\+|\d+\s*-\s*\d+)\)$")


def clean_name(raw: str) -> str | None:
    """A wiki label as a display name: ASCII, no markup, without "Entrance to"/"portal"; None when unusable."""
    name = "".join(_ASCII_REPLACEMENTS.get(char, char) for char in raw)
    name = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode("ascii")
    name = re.sub(r"\s+", " ", name).strip().rstrip(".")
    lowered = name.lower()
    for prefix in _PREFIXES:
        if lowered.startswith(prefix):
            name = name[len(prefix):]
            lowered = name.lower()
    for suffix in _SUFFIXES:
        if lowered.endswith(suffix):
            name = name[: -len(suffix)]
            lowered = name.lower()
    name = _LEVEL_TAG.sub("", name).strip(" -")
    if not name or any(mark in name for mark in ("{{", "}}", "[[", "]]", "|", "<", ">", "=")):
        return None
    if len(name.encode("ascii")) > MAXIMUM_NAME_BYTES:
        return None
    return name


def extract_candidates(data) -> dict[int, collections.Counter]:
    """landblock -> how often each cleaned name names it. The list rows' page names win; an infobox caption
    counts only for a landblock no list row names, and only when it reads like a name.

    A list row is trusted wherever it stands: its first cell links a wiki page and a later cell of the same row
    cites that page's acmaps.com dungeon map, which only a dungeon's own row does. (Audited on the 2026 dump: all
    650 row-named landblocks name dungeon pages, many with no place word -- "Fir Tree", "Nexus", "Habitat" -- so
    the caption filter would be wrong here.)"""
    candidates: dict[int, collections.Counter] = collections.defaultdict(collections.Counter)
    for match in _LIST_ROW.finditer(data):
        name = clean_name(match.group(1).decode("utf-8", "replace"))
        if name:
            candidates[int(match.group(2), 16)][name] += 1
    captions: dict[int, collections.Counter] = collections.defaultdict(collections.Counter)
    for match in _SUMMARY.finditer(data):
        body = match.group(1)
        landblock = _SUMMARY_LANDBLOCK.search(body)
        caption = _SUMMARY_CAPTION.search(body)
        if not landblock or not caption:
            continue
        name = caption_name(caption.group(1).decode("utf-8", "replace"))
        if name:
            captions[int(landblock.group(1), 16)][name] += 1
    for landblock, counts in captions.items():
        if landblock not in candidates:
            candidates[landblock] = counts
    return candidates


def filter_candidates(candidates: dict[int, collections.Counter], ignore_names: set[str],
                      ignore_patterns: list[re.Pattern]) -> dict[int, collections.Counter]:
    """Drop the names that are not a dungeon's (quests and walkthroughs the dungeon lists carry: the overrides' ignore
    lists), and, where a landblock has several, the ones mentioned too rarely to be a dungeon of its own."""
    kept_all = {}
    for landblock, counts in candidates.items():
        kept = collections.Counter({name: count for name, count in counts.items() if name not in ignore_names and
                                    not any(pattern.search(name) for pattern in ignore_patterns)})
        if len(kept) > 1:
            top = sorted(kept.items(), key=lambda item: (-item[1], item[0]))[0][0]
            kept = collections.Counter({name: count for name, count in kept.items()
                                        if count >= MINIMUM_SHARED_MENTIONS or name == top})
        if kept:
            kept_all[landblock] = kept
    return kept_all


def portal_cells(destinations: list[tuple[str, int]]) -> dict[int, dict[str, set[int]]]:
    """landblock -> the lowered clean name of a portal landing there -> the cell indices it lands in."""
    cells: dict[int, dict[str, set[int]]] = collections.defaultdict(lambda: collections.defaultdict(set))
    for raw, cell in destinations:
        name = clean_name(raw) if raw else None
        if name and 0x0100 <= (cell & 0xFFFF) <= 0xFFFD:
            cells[cell >> 16][name.lower()].add(cell & 0xFFFF)
    return cells


def seed_shared(candidates: dict[int, collections.Counter],
                portals: dict[int, dict[str, set[int]]]) -> dict[int, list[tuple[str, list[int]]]]:
    """For each landblock with several dungeon names, the names a portal lands under, with the cells it lands in. A cell
    two names land in tells neither apart (one area would match both), so it seeds neither."""
    seeds = {}
    for landblock, counts in candidates.items():
        if len(counts) < 2:
            continue
        landed = {name: portals[landblock][name.lower()] for name in sorted(counts)
                  if name.lower() in portals.get(landblock, {})}
        claims = collections.Counter(cell for cells in landed.values() for cell in cells)
        placed = []
        for name, cells in landed.items():
            own = sorted(cell for cell in cells if claims[cell] == 1)[:MAXIMUM_SEED_CELLS]
            if own:
                placed.append((name, own))
        if placed:
            seeds[landblock] = placed
    return seeds


def choose_names(candidates: dict[int, collections.Counter], overrides: dict[str, str | None],
                 seeds: dict[int, list[tuple[str, list[int]]]] | None = None) -> dict[int, str]:
    """The landblock's name: the most common (ties: alphabetical) of those no seed places, else the most common of
    all; the overrides applied last."""
    names = {}
    for landblock, counts in candidates.items():
        placed = {name for name, _ in (seeds or {}).get(landblock, [])}
        ranked = [name for name, _ in sorted(counts.items(), key=lambda item: (-item[1], item[0]))]
        names[landblock] = next((name for name in ranked if name not in placed), ranked[0])
    for key, value in overrides.items():
        landblock = int(key, 16)
        if value is None:
            names.pop(landblock, None)
        else:
            cleaned = clean_name(value)
            if cleaned is None:
                raise ValueError(f"override for {key} is not a usable name: {value!r}")
            names[landblock] = cleaned
    return names


def add_hand_seeds(seeds: dict[int, list[tuple[str, list[int]]]],
                   hand: dict[int, list[tuple[str, list[int]]]]) -> dict[int, list[tuple[str, list[int]]]]:
    """The portal seeds with the overrides' hand seeds added: a hand-seeded name replaces that name's portal seed, and its
    cells leave every other name's seed in the landblock (the hand placement is the reviewed one)."""
    merged = {landblock: list(placed) for landblock, placed in seeds.items()}
    for landblock, placed in hand.items():
        hand_names = {name for name, _ in placed}
        hand_cells = {cell for _, cells in placed for cell in cells}
        kept = [(name, [cell for cell in cells if cell not in hand_cells])
                for name, cells in merged.get(landblock, []) if name not in hand_names]
        merged[landblock] = sorted([(name, cells) for name, cells in kept if cells] + list(placed))
    return merged


def table(names: dict[int, str], seeds: dict[int, list[tuple[str, list[int]]]] | None = None) -> dict:
    """The committed document: landblock ids, names and, for a shared landblock's dungeons, their seed cells; sorted."""
    entries = []
    for landblock in sorted(names):
        entries.append({"landblock": f"0x{landblock:04X}", "name": names[landblock]})
        for name, cells in (seeds or {}).get(landblock, []):
            entries.append({"landblock": f"0x{landblock:04X}", "name": name, "cells": cells})
    return {
        "schema": SCHEMA,
        "licence": "CC BY-SA 3.0",
        "source": "Asheron's Call Community Preservation Project wiki (dungeon list tables and Dungeon Summary "
                  "infoboxes); seed cells where ACE-World-16PY-Patches portals land, and hand seeds (cells of the "
                  "player's DATs matched to the wiki) where no portal tells a landblock's dungeons apart",
        "entries": entries,
    }


def _hand_seeds(document: dict) -> dict[int, list[tuple[str, list[int]]]]:
    """The overrides' ``seeds``: {"0xLLLL": {"Name": ["0xCCCC", ...]}}, each name clean and each cell a dungeon cell."""
    hand = {}
    for key, named in document.get("seeds", {}).items():
        if not re.fullmatch(r"0x[0-9A-F]{4}", key):
            raise ValueError(f"seed key {key!r} is not an uppercase 0xXXXX landblock")
        placed = []
        for name, cells in named.items():
            if clean_name(name) != name:
                raise ValueError(f"seed name {name!r} in {key} is not a clean name")
            values = [int(cell, 16) for cell in cells]
            if not 1 <= len(values) <= MAXIMUM_SEED_CELLS or any(not 0x0100 <= cell <= 0xFFFD for cell in values):
                raise ValueError(f"seed {name!r} in {key} needs 1 to {MAXIMUM_SEED_CELLS} cells from 0x0100 to 0xFFFD")
            placed.append((name, sorted(values)))
        hand[int(key, 16)] = sorted(placed)
    return hand


def load_overrides(path: Path) -> tuple[dict[str, str | None], set[str], list[re.Pattern],
                                        dict[int, list[tuple[str, list[int]]]]]:
    """The overrides file: per-landblock replacements, the names (exact, or by pattern) that are never a dungeon's, and
    the hand seeds."""
    if not path.exists():
        return {}, set(), [], {}
    document = json.loads(path.read_text(encoding="utf-8"))
    overrides = document.get("overrides", {})
    for key in overrides:
        if not re.fullmatch(r"0x[0-9A-F]{4}", key):
            raise ValueError(f"override key {key!r} is not an uppercase 0xXXXX landblock")
    return (overrides, set(document.get("ignore_names", [])),
            [re.compile(pattern) for pattern in document.get("ignore_patterns", [])], _hand_seeds(document))


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--wiki-text", required=True, type=Path, help="the wiki database's mediawiki/text.ibd")
    parser.add_argument("--overrides", type=Path, default=DEFAULT_OVERRIDES)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--ace-world", type=Path, help="an ACE world SQL dump (default: the newest in out/ace-world)")
    args = parser.parse_args(argv)
    with args.wiki_text.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as data:
        candidates = extract_candidates(data)
    overrides, ignore_names, ignore_patterns, hand_seeds = load_overrides(args.overrides)
    candidates = filter_candidates(candidates, ignore_names, ignore_patterns)
    dump = args.ace_world or ace_world.find_dump()
    seeds = add_hand_seeds(seed_shared(candidates, portal_cells(ace_world.parse_destinations(dump))), hand_seeds)
    names = choose_names(candidates, overrides, seeds)
    seeds = {landblock: placed for landblock, placed in seeds.items() if landblock in names}
    manifest_io.write_json_atomic(str(args.output), table(names, seeds), indent=2, encoding="utf-8", newline="\n",
                                  trailing_newline=True)
    shared = sum(1 for counts in candidates.values() if len(counts) > 1)
    print(f"dungeon_names: {len(names)} landblocks named; {shared} hold several dungeons, {len(seeds)} of them with "
          f"{sum(len(placed) for placed in seeds.values())} seeded names -> {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
