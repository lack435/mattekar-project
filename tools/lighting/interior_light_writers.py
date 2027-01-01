"""The interior light pass's table writers (#3091, split out in #4019): the slot table and the mood
table as text, byte for byte as the runtime's canonical writers lay them out. interior_light_pass
re-exports every name here."""
from __future__ import annotations

import math

from tools.lighting import interior_light_moods as moods
from tools.lighting import prefab_light_slots as slots


# --- writers ---------------------------------------------------------------------------------------
# The slot table is written in FAcPrefabLightSlotsDocument::Write's canonical layout, so the slot
# editor saves an untouched table back byte for byte and a regeneration diffs as the rooms it moved.

def _json_string(text: str) -> str:
    out = ['"']
    for character in text:
        if character in '"\\':
            out.append("\\" + character)
        elif character in "\n\r\t":
            out.append({"\n": "\\n", "\r": "\\r", "\t": "\\t"}[character])
        elif ord(character) < 0x20:
            out.append(f"\\u{ord(character):04x}")
        else:
            out.append(character)
    return "".join(out) + '"'


def _number(value: float) -> str:
    """Rounded to 0.1, half away from zero, with no trailing ".0" and never "-0" (AcJsonNumber)."""
    tenths = math.floor(abs(value) * 10.0 + 0.5) * (-1 if value < 0 else 1)
    if tenths == 0:
        return "0"
    text = f"{tenths / 10.0:.1f}"
    return text[:-2] if text.endswith(".0") else text


def _vector(values) -> str:
    return "[" + ", ".join(_number(v) for v in values) + "]"


def _normalized_yaw(yaw: float) -> float:
    angle = math.fmod(yaw, 360.0)
    if angle > 180.0:
        angle -= 360.0
    elif angle <= -180.0:
        angle += 360.0
    return angle


def _slot_line(slot: dict) -> str:
    fields = [f'"id": {_json_string(slot["id"])}', f'"kind": {_json_string(slot["kind"])}']
    if slot.get("setup"):
        fields.append(f'"setup": {_json_string(slot["setup"])}')
    fields.append(f'"priority": {int(slot.get("priority", 0))}')
    fields.append(f'"location": {_vector(slot["location"])}')
    fields.append(f'"yaw": {_number(_normalized_yaw(float(slot.get("yaw", 0.0))))}')
    if "clearance" in slot:
        fields.append(f'"clearance": {{"min": {_vector(slot["clearance"]["min"])}, "max": {_vector(slot["clearance"]["max"])}}}')
    if "covers_cm" in slot:
        fields.append(f'"covers_cm": {_number(float(slot["covers_cm"]))}')
    if slot.get("required"):
        fields.append('"required": true')
    if slot.get("gloomy"):
        fields.append('"gloomy": true')
    if slot.get("rock"):
        fields.append('"rock": true')
    if slot.get("sanctuary_trial"):
        fields.append('"sanctuary_trial": true')
    if slot.get("broad_chandelier"):
        fields.append('"broad_chandelier": true')
    if slot.get("chain"):
        fields.append(f'"chain": {_json_string(slot["chain"])}')
    if slot.get("fixing"):
        fields.append(f'"fixing": {_json_string(slot["fixing"])}')
    if slot.get("warm"):
        fields.append('"warm": true')
    return "{" + ", ".join(fields) + "}"


def write_table(about: str, prefabs: list[dict]) -> str:
    lines = ["{", f'  "schema": {_json_string(slots.SCHEMA)},', f'  "about": {_json_string(about)},', '  "prefabs": [']
    for p_index, prefab in enumerate(prefabs):
        lines += ["    {", f'      "name": {_json_string(prefab["name"])},']
        if prefab.get("exterior"):
            lines.append(f'      "exterior": {_json_string(prefab["exterior"])},')
        if prefab.get("generated"):
            lines.append('      "generated": true,')
        lines.append('      "rooms": [')
        for r_index, room in enumerate(prefab["rooms"]):
            lines += ["        {", f'          "name": {_json_string(room["name"])},']
            if "finish_cells" in room:
                # A hand-authored dungeon room (#3356): one finish cell per line, its surfaces ascending.
                lines.append('          "finish_cells": [')
                for f_index, finish in enumerate(room["finish_cells"]):
                    def ids(values):
                        return ", ".join(_json_string(f"0x{value:08X}") for value in sorted(int(v, 16) for v in values))
                    line = f'{{"shape": {_json_string(f"0x{int(finish["shape"], 16):08X}")}, "surfaces": [{ids(finish["surfaces"])}]'
                    if finish.get("without"):
                        line += f', "without": [{ids(finish["without"])}]'
                    lines.append("            " + line + "}" + ("," if f_index + 1 < len(room["finish_cells"]) else ""))
                lines.append("          ],")
            else:
                lines.append('          "cells": [' + ", ".join(_json_string(c) for c in room["cells"]) + "],")
            lines.append(f'          "minimum": {int(room["minimum"])},')
            if room.get("gloomy_minimum") is not None:
                lines.append(f'          "gloomy_minimum": {int(room["gloomy_minimum"])},')
            if room.get("exposure"):
                fields = [f'"{field}": {_number(float(room["exposure"][field]))}'
                          for field in ("range_ev", "bias_ev") if field in room["exposure"]]
                lines.append('          "exposure": {' + ", ".join(fields) + "},")
            if not room["slots"]:
                lines.append('          "slots": []')
            else:
                lines.append('          "slots": [')
                for s_index, slot in enumerate(room["slots"]):
                    lines.append("            " + _slot_line(slot) + ("," if s_index + 1 < len(room["slots"]) else ""))
                lines.append("          ]")
            lines.append("        }," if r_index + 1 < len(prefab["rooms"]) else "        }")
        lines.append("      ]")
        lines.append("    }," if p_index + 1 < len(prefabs) else "    }")
    lines += ["  ]", "}"]
    return "\n".join(lines) + "\n"


def write_moods(about: str, entries: list[dict]) -> str:
    """One entry per line: its landblock or cell, mood, source and note."""
    lines = ["{", f'  "schema": {_json_string(moods.SCHEMA)},', f'  "about": {_json_string(about)},', '  "entries": [']
    for index, entry in enumerate(entries):
        target = "cell" if "cell" in entry else "landblock"
        fields = [f'"{target}": {_json_string(entry[target])}', f'"mood": {_json_string(entry["mood"])}']
        if entry.get("source"):
            fields.append(f'"source": {_json_string(entry["source"])}')
        if entry.get("note"):
            fields.append(f'"note": {_json_string(entry["note"])}')
        lines.append("    {" + ", ".join(fields) + "}" + ("," if index + 1 < len(entries) else ""))
    lines += ["  ]", "}"]
    return "\n".join(lines) + "\n"
