"""Extend the hand-fitted Winter, Spring and Autumn streets to matching hosts.

Run from the repo root with python -m tools.seasons.winter_coverage. Only the
author needs the DATs and dotnet. The game reads the ordinary placements array.
"""
from __future__ import annotations

import argparse
from collections import Counter
from dataclasses import dataclass
import json
import math
from pathlib import Path
import subprocess
import tempfile
import zlib

from tools.biome import town_index_v1

RESOURCE = Path("ue/Plugins/AcBridge/Resources/Seasons/winter_festive_v1.json")
CAP = 64
CURTAIN_WALL = "0x01001124"
# A host part is named by what the editor and a packaged game share
# (UAcWinterFestiveDomain::HostPartName): the building as the streamer placed
# it, its tagged detail copy, or the static mesh asset the part draws.
SHELL = "Shell"
DETAIL = "HoltburgBuildingDetail"


@dataclass(frozen=True)
class Rule:
    # A complete arrangement on one exterior part, identified by its example
    # town and exact GfxObj. Never scale it by the size of a different facade.
    town: str
    part: str
    bounds: tuple[float, ...]
    omit: tuple[str, ...] = ()


# Component-local bounds in AC metres (x min/max, y min/max, z min/max).
# Measured on visible PIE static mesh components with get_bounding_box(),
# swapping and negating the UE Y limits. Only parts in the shell frame.
RULES = {
    # Aluvian. The tailor's exterior mesh includes the round tower's timber band.
    "081C": Rule("", DETAIL, (-5.82, 5.82, -6.62, 6.62, 0, 12.02)),
    "0A2B": Rule("", DETAIL, (-12, 8, -9, 9, 0, 10.4)),
    "0827": Rule("Plateau Village", "SM_TailorExterior", (-4.92, 6.52, -6.52, 5.12, 2.92, 10.48)),
    "082E": Rule("Arwic", DETAIL, (-6.13, 7.6, -6.06, 5.26, 0, 12.48)),
    "0830": Rule("Stonehold", DETAIL, (-6.71, 7.6, -6.07, 5.47, 0, 9.28)),
    "0BC3": Rule("Plateau Village", "SM_Gable_timber", (-4.11, 4.11, -6.23, 6.24, 2.93, 8.81), ("SmithLamp",)),
    "0C1E": Rule("Arwic", DETAIL, (-10, 9, -12, 11.5, 0, 10.25)),
    # The sign-safe inn arrangement includes both supporting brackets.
    "0C17": Rule("Lytelthorpe", DETAIL, (-11.3, 12, -11, 12, -0.05, 10.25)),
    "1130": Rule("Beach Fort", "SM_01001130", (-12, 12, -1.83, 7.07, 0, 5), ("SmithSwag", "VelvetBow")),
    "1161": Rule("Danby's Outpost", "SM_01001161", (-12, 7.05, -7.05, 12.08, 0, 30.8)),
    "1124": Rule("Beach Fort", "SM_01001124", (-12, 12, -1.83, 1.89, 0, 5), ("VelvetBow",)),
    # Sho. Paired cords stay on the same eave as their lamps.
    "0D15": Rule("Kara", SHELL, (-12, 12, -12, 12, 0, 31)),
    "2E64": Rule("Wai Jhou", SHELL, (-12, 12, -12, 12, 0, 31)),
    "0D36": Rule("Candeth Keep", SHELL, (-11, 11, -11.3, 11, 0, 12.5), ("PaperPendants",)),
    "0E01": Rule("Wai Jhou", SHELL, (-12, 12, -12, 12, 0, 15.1), ("BellCord",)),
    "0C87": Rule("Kara", SHELL, (-11, 11, -8.5, 8.5, 0, 9.95), ("BambooSpray",)),
    "0D6B": Rule("Sawato", SHELL, (-10, 10, -10, 10, 0, 12.15), ("BambooSpray",)),
    "0BFE": Rule("Sawato", SHELL, (-10, 10, -11, 7.5, 0, 10)),
    "0DDA": Rule("Baishi", SHELL, (-6.25, 9.25, -9.25, 6.25, 0, 10.5)),
    "09D4": Rule("Nanto", SHELL, (-6, 7, -9.15, 6, 0, 7.05), ("BellCord",)),
    "0D67": Rule("", SHELL, (-12, 12, -9, 9, 0, 10.1)),
    # Gharu'ndim. The tents have their own tilted garland, never a wall swag.
    "0E11": Rule("", SHELL, (-11.75, 7.5, -11, 11, 0, 10)),
    "25E3": Rule("", SHELL, (-3.5, 9.87, -8.6, 3.56, 0, 12.7)),
    "0E3B": Rule("Al-Arqas", SHELL, (-10, 10, -10, 10, 0, 14.08)),
    "0E40": Rule("Samsur", SHELL, (-10, 7.5, -10, 10, 0, 8)),
    "0EDC": Rule("Al-Arqas", "SM_exterior", (-6, 6, -6, 6, -0.26, 3.76)),
    "0EFC": Rule("Tufa", "SM_exterior", (-8.75, 0.41, -4.75, 4.75, -0.69, 4.31)),
    # Viamont and the island settlements.
    "2294": Rule("", "SM_exterior_3", (-4.17, 4.17, -4.17, 4.17, 2.15, 3.58)),
    "3708": Rule("", SHELL, (-5.92, 4.25, -6.07, 6.07, 0, 11)),
    "3AAE": Rule("", SHELL, (-5.48, 12, -12, 5.48, 0, 26.34)),
    "3AA5": Rule("Sanamar", SHELL, (-12, 12, -6.09, 6.09, 0, 23.49)),
    "36E3": Rule("Bluespire", SHELL, (-7, 7, -7, 7, 0, 25.25)),
    "3624": Rule("Silyun", SHELL, (-11.31, 11.31, -11.05, 11.01, -0.01, 17.97)),
    "3646": Rule("Silyun", SHELL, (-4.35, 5.34, -4.55, 6.31, -0.1, 7.41)),
    "3906": Rule("Silyun", SHELL, (-9, 5.5, -7.68, 9.28, -0.11, 9.38)),
    "229E": Rule("Greenspire", SHELL, (-12, 12, -9, 9, 0, 10.1)),
    "22A2": Rule("Greenspire", SHELL, (-10, 10, -11, 7.5, 0, 10)),
    "2297": Rule("Candeth Keep", SHELL, (-6.25, 9.25, -9.25, 6.25, 0, 10.5)),
}


# Extra seats on exterior parts. Use the existing solid/glow pairs.
# Entries are mesh name, host-local mount, heading and uniform scale.
FITTINGS = {
    "0827": [("SmithLamp", [4.1, -5.84, 5.58], 0, 1.22)],
    "0BC3": [("SmithWreath", [0, -5.715, 4.85], 0, 1)],
    "081C": [("SmithWreath", [0, -6.04, 5.45], 0, 1.35),
             ("VelvetBow", [0, -6.1, 4.67], 0, 1.1)],
    "0A2B": [("SmithWreath", [-9, -8.06, 4.73], 0, 1.15),
             ("VelvetBow", [-9, -8.11, 4.06], 0, 1),
             ("SmithSwag", [-9, -8.08, 3.3], 0, 1)],
    "2294": [("CourtLamp", [x, -4.15, 2.55], 0, 0.76) for x in (-2.1, 2.1)],
    "3708": [("CourtLamp", [x, -4.99, 2.8], 0, 0.85) for x in (-2, 2)],
    "3AAE": [("CourtEave", [0, -5.3, 14.91], 0, 1.45),
             ("CourtLamp", [-3.2, -5.3, 14.93], 0, 1),
             ("CourtLamp", [3.2, -5.3, 14.93], 0, 1)],
    "0E11": [("CitrusSwag", [3.5, 1.5, 3.94], 180, 1.22),
             ("PalmWreath", [5.94, 1.5, 2.27], 180, 1.18)],
    "25E3": [("CitrusSwag", [0.35, -3.4, 3.63], 0, 1.25),
             ("PalmWreath", [-2.12, -3.4, 2.12], 0, 1)],
    "0D67": [("PaperPendants", [x, -9, 5.12], 0, 1.1) for x in (-6.5, 6.5)],
}


def district(rows):
    # Include both sides of a block boundary, e.g. the two Sanamar markets.
    # A village farther down the road must not inherit a town's decorations.
    result = {}
    for row in rows:
        if not row.get("town") or row.get("season", "winter") != "winter":
            continue
        center = int(row["landblock"], 16)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                word = f"0x{center + dx * 256 + dy:04X}"
                if result.setdefault(word, row["town"]) != row["town"]:
                    raise ValueError(f"ambiguous town for {word}")
    return result


def shell(row, buildings):
    host = row["host"]
    matches = [b for b in buildings if b["model"] == host["model"]
               and math.dist(host["at"], b["pos"]) < 0.1]
    if len(matches) != 1:
        raise ValueError(f"missing or ambiguous building in {row['landblock']}: {host}")
    return matches[0]


def piece(row):
    return row["meshes"][0].split(".")[-1].removeprefix("SM_")


def arrangements(authored, rules):
    layouts = {}
    for model, rule in rules.items():
        layout = []
        if rule.town:
            examples = [r for r in authored if r.get("town") == rule.town
                        and r.get("season", "winter") == "winter"
                        and r.get("host", {}).get("model") == "0x0100" + model]
            if not examples:
                raise ValueError(f"no {model} example in {rule.town}")
            host = examples[0]["host"]
            layout = [r for r in examples if r["host"] == host and piece(r) not in rule.omit]
        for name, mount, heading, scale in FITTINGS.get(model, ()):
            meshes = next(r["meshes"] for r in authored if "meshes" in r and piece(r) == name)
            layout.append(dict(meshes=meshes, mount=mount, heading_deg=heading, scale=scale))
        if not layout:
            raise ValueError(f"no fittings for {model}")
        layouts[model] = layout
    return layouts


def variation(word, building, layout):
    # Seed by DAT instance so adding a neighbour never reshuffles a street.
    # Select whole ornaments on measured seats, including their ties and glow.
    variant = zlib.crc32(f"{word}/{building['placement_id']}".encode("ascii")) % 4
    model = building["model"][6:]
    if model == "0BC3":
        return [r for r in layout if (piece(r) == "SmithWreath") == (variant >= 2)]
    if model == "0827" and variant >= 2:
        # Leave off the high gable wreath and bow together. Keep the tower lamp.
        return [r for r in layout if r["mount"][2] < 6]
    if model == "0E11" and variant < 2:
        return [r for r in layout if piece(r) == ("CitrusSwag", "PalmWreath")[variant]]
    if variant == 3:
        omit = {"081C": "VelvetBow", "0D6B": "MulberryLamp", "3646": "CourtLamp"}
        return [r for r in layout if piece(r) != omit.get(model)]
    return layout


def position(building, mount):
    # DAT placement quaternion is wxyz. All supported facades are upright.
    w, x, y, z = building["rot"]
    if abs(x) + abs(y) > 0.001:
        raise ValueError(f"tilted building: {building['model']}")
    c, s = w * w - z * z, 2 * w * z
    east, north, up = building["pos"]
    u, v, h = mount
    return east + c * u - s * v, north + s * u + c * v, up + h


def clear(building, row, destinations):
    x, y, z = position(building, row["mount"])
    # Test against the door plane, not the bounding rectangle of a rotated
    # house. Ceiling portals don't open onto the street.
    for door in building["portals"]:
        if door.get("height_m", 0) < 1.8 or not door.get("outward"):
            continue
        dx, dy = x - door["center"][0], y - door["center"][1]
        nx, ny = door["outward"]
        if (abs(dx * nx + dy * ny) < 0.55 and abs(dx * ny - dy * nx) < door["width_m"] / 2 + 0.12
                and door["bottom_z_m"] < z < door["bottom_z_m"] + door["height_m"] + 0.4):
            return False
    for item in destinations:
        if not item.outdoor:
            continue
        radius = 1.6 if item.kind == "portal" else 0.9
        if (math.hypot(x - item.x_cm / 100, y - item.y_cm / 100) < radius
                and -0.5 < z - item.z_cm / 100 < (2.7 if item.kind == "sign" else 3.2)):
            return False
    return True


def generate(authored, towns, blocks, index, rules=RULES):
    layouts = arrangements(authored, rules)
    used = Counter(r["landblock"] for r in authored if r.get("season", "winter") == "winter")
    if any(n > CAP for n in used.values()):
        raise ValueError("authored winter placements exceed cap")
    occupied = set()
    for row in authored:
        model = row.get("host", {}).get("model", "")
        if model.startswith("0x01") and row.get("season", "winter") == "winter":
            word = row["landblock"]
            building = shell(row, blocks[word]["buildings"])
            occupied.add((word, building["ordinal"]))

    added = []
    for word, town in sorted(towns.items()):
        buildings = blocks.get(word, {}).get("buildings", [])
        # 1130 is the projecting gatehouse. Sort only the straight 1124 walls last.
        for building in sorted(buildings, key=lambda b: b["model"] == CURTAIN_WALL):
            model = building["model"]
            key = model[6:]
            if (not model.startswith("0x0100") or key not in rules
                    or (word, building["ordinal"]) in occupied):
                continue
            rule = rules[key]
            host = dict(model=model, at=building["pos"], part=rule.part)
            if not all(0 <= v <= 192 for v in host["at"][:2]):
                raise ValueError(f"outside landblock {word}: {host}")
            destinations = index.get(int(word, 16), ())
            group = []
            for example in variation(word, building, layouts[key]):
                row = {k: example[k] for k in ("mount", "heading_deg", "scale", "meshes") if k in example}
                row.update(town=town, landblock=word, host=host)
                shell(row, buildings)
                for axis, value in enumerate(row["mount"]):
                    low, high = rule.bounds[2 * axis:2 * axis + 2]
                    # Up to 2 cm of stand-off at exposed beam faces.
                    if not low - 0.021 <= value <= high + 0.021:
                        raise ValueError(f"outside part bounds: {row}")
                if clear(building, row, destinations):
                    group.append(row)
                elif piece(row) not in ("BambooSpray", "MulberryLamp"):
                    # Only these independent ties can be left off for signs.
                    # Keep everything else (including brackets) together.
                    group.clear()
                    break
            if used[word] + len(group) <= CAP:
                added.extend(group)
                used[word] += len(group)
    return added


def render(original, authored, added):
    # Preserve the hand-formatted section byte for byte. Reject any layout
    # where trimming a previous generated tail would lose an author's edit.
    head = original.split('\n    {"generated": true,', 1)[0].rstrip()
    if head.endswith(","):
        head = head[:-1]
    else:
        head = head.rsplit("]", 1)[0].rstrip()
    generated = [dict(generated=True, **row) for row in added]
    result = head + "".join(",\n    " + json.dumps(r) for r in generated) + "\n  ]\n}\n"
    if json.loads(result)["placements"] != authored + generated:
        raise ValueError("keep authored rows before the generated tail")
    return result


def main():
    from tools.seasons import town_dressing

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dat", type=Path, default=Path("dat"))
    parser.add_argument("--out", type=Path, default=Path("out/winter-coverage"))
    args = parser.parse_args()
    original = RESOURCE.read_text(encoding="ascii")
    authored = [r for r in json.loads(original)["placements"] if not r.get("generated")]
    towns = district(authored)
    args.out.mkdir(parents=True, exist_ok=True)
    words = args.out / "words.txt"
    words.write_text("\n".join(sorted(towns)), encoding="ascii")
    subprocess.run(["dotnet", "run", "--project", "datpipe/datpipe.csproj", "--", "--dat", str(args.dat),
                    "--out", str(args.out), "export-building-portals", "--words", str(words)], check=True)
    document = json.loads((args.out / "building_portals.json").read_bytes())
    if set(document["words"]) != set(towns):
        raise ValueError("incomplete town export")
    index = town_index_v1.load().blocks
    added = generate(authored, towns, document["blocks"], index)
    added.extend(town_dressing.generate(authored + added, document["blocks"], index))
    # The file is also the input for future runs. Publish only a complete file.
    result = render(original, authored, added)
    with tempfile.TemporaryDirectory(dir=RESOURCE.parent) as staging:
        staged = Path(staging) / RESOURCE.name
        staged.write_text(result, encoding="ascii", newline="\n")
        staged.replace(RESOURCE)
    print(f"Added {len(added)} pieces on {len({(r['landblock'], tuple(r['host']['at'])) for r in added})} "
          f"hosts in {len({r['landblock'] for r in added})} landblocks.")


if __name__ == "__main__":
    main()
