"""The building cell export the light tools share (#2928).

datpipe export-building-cells writes building_cells.json: every surface cell's portals and the
model-local bounds of every static (landblock statics standing in a cell included), which the
runtime placement exports do not carry. The light
inventory and the prefab markup read prop bounds from it, so a slot's blocking offline follows the
prop's real extent, as the runtime's mesh bounds do.
"""
from __future__ import annotations

import json
import subprocess
from pathlib import Path

from tools.lighting import prefab_light_slots as slots

REPO = Path(__file__).resolve().parents[2]
DEFAULT_DIR = REPO / "ue" / "Saved" / "PrefabMarkup"
# v2: the model bounds include the landblock statics standing inside a cell (#3088).
SCHEMA = "mattekar.building-cells.v2"
# A static whose model has no bounds (a marker, an unreadable model) is a box this far around its
# origin (cm).
POINT_PROP_HALF_CM = 20.0


def ensure(out: Path, words: list[int], dat: Path) -> dict:
    """<out>/building_cells.json, exported again (with every landblock it already covered) when it is
    missing or misses one of `words`."""
    path = out / "building_cells.json"
    have: set[str] = set()
    if path.is_file():
        document = json.loads(path.read_text(encoding="utf-8"))
        if document.get("schema") == SCHEMA:
            have = set(document["words"])
            if {f"0x{word:04X}" for word in words} <= have:
                return document
    from tools.rendition.cookless_content_pack_v1 import _datpipe

    out.mkdir(parents=True, exist_ok=True)
    listed = out / "building_cells_words.txt"
    listed.write_text("\n".join(sorted(have | {f"0x{word:04X}" for word in words})) + "\n", encoding="ascii")
    subprocess.run(_datpipe(dat, ["export-building-cells", "--words", str(listed), "--out", str(out)]),
                   check=True, cwd=REPO)
    return json.loads(path.read_text(encoding="utf-8"))


def model_bounds(document: dict) -> dict[int, tuple[tuple, tuple]]:
    """Model id -> its model-local (min, max), AC metres."""
    return {int(model, 16): (tuple(box["min"]), tuple(box["max"])) for model, box in document["models"].items()}


def _rotate(quaternion, vector):
    w, x, y, z = quaternion
    vx, vy, vz = vector
    tx, ty, tz = 2 * (y * vz - z * vy), 2 * (z * vx - x * vz), 2 * (x * vy - y * vx)
    return (vx + w * tx + (y * tz - z * ty), vy + w * ty + (z * tx - x * tz), vz + w * tz + (x * ty - y * tx))


def placed_box(model: int, cell_position, cell_rotation, position, rotation, bounds: dict):
    """A static's prefab-local origin and box (cm): its model's bounds placed by its frame, or a box
    around its origin when the model has none."""
    origin = slots.prefab_local(cell_position, cell_rotation, position)
    box = bounds.get(model)
    if box is None:
        return origin, tuple(v - POINT_PROP_HALF_CM for v in origin), tuple(v + POINT_PROP_HALF_CM for v in origin)
    corners = [slots.prefab_local(cell_position, cell_rotation,
                                  tuple(a + b for a, b in zip(_rotate(rotation, (x, y, z)), position)))
               for x in (box[0][0], box[1][0]) for y in (box[0][1], box[1][1]) for z in (box[0][2], box[1][2])]
    return (origin, tuple(min(c[i] for c in corners) for i in range(3)),
            tuple(max(c[i] for c in corners) for i in range(3)))
