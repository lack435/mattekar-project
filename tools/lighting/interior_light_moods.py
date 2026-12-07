"""The interior light moods, offline (#3091).

The runtime owner is AcInteriorLightMoods.cpp: Resources/Lighting/interior_light_moods_v1.json
says which building copies are gloomy (taken over, abandoned), per landblock or per copy by any of
its cells. A hand entry beats a generated one, then a cell entry beats a landblock entry, then
the lowest cell. A gloomy copy lights its rooms' gloomy slots to their gloomy minimum (prefab_light_slots).
"""
from __future__ import annotations

import json
import re
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TABLE = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Lighting" / "interior_light_moods_v1.json"
SCHEMA = "mattekar.interior-light-moods.v1"
MOODS = ("lived", "gloomy")


@dataclass(frozen=True)
class Entry:
    landblock: int
    cell: int  # the full cell id of a cell entry; 0 for a landblock entry
    mood: str
    hand: bool
    note: str = ""


def _hex(text, digits: int) -> int | None:
    if not isinstance(text, str) or not re.fullmatch(rf"0[xX][0-9a-fA-F]{{1,{digits}}}", text):
        return None
    return int(text[2:], 16)


def load_table(text: str) -> list[Entry]:
    data = json.loads(text)
    if data.get("schema") != SCHEMA or not isinstance(data.get("entries"), list):
        raise ValueError("not an interior light mood table")
    entries = []
    for index, entry in enumerate(data["entries"]):
        has_cell, has_block = "cell" in entry, "landblock" in entry
        cell = _hex(entry.get("cell"), 8) if has_cell else 0
        block = (cell >> 16) if has_cell and cell is not None else _hex(entry.get("landblock"), 4)
        if (has_cell == has_block or entry.get("mood") not in MOODS or block is None or cell is None
                or (has_cell and (cell & 0xFFFF) < 0x0100)):
            raise ValueError(f"entry {index} needs one cell (0xXXYYNNNN) or landblock (0xXXYY) and a lived or gloomy mood")
        made = Entry(block, cell, entry["mood"], entry.get("source") != "generated", entry.get("note", ""))
        if any((e.landblock, e.cell, e.hand) == (made.landblock, made.cell, made.hand) for e in entries):
            raise ValueError(f"entry {index} repeats an earlier target and source")
        entries.append(made)
    return entries


def load_shipped() -> list[Entry]:
    return load_table(TABLE.read_text(encoding="ascii"))


def mood_of(entries: list[Entry], landblock: int, cells) -> str:
    """The mood of the building copy in `landblock` whose full cell ids are `cells`."""
    cells = set(cells)
    best = None
    for entry in entries:
        if entry.landblock != landblock or (entry.cell and entry.cell not in cells):
            continue
        # Hand over generated, then cell over landblock, then the lowest cell (the file order never decides).
        key = (-((2 if entry.hand else 0) + (1 if entry.cell else 0)), entry.cell)
        if best is None or key < best[0]:
            best = (key, entry.mood)
    return best[1] if best else "lived"
