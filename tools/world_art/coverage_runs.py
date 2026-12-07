"""A dungeon coverage run on disk (docs/dungeon-coverage-audit.md "Resuming and re-checking").

A run folder under out/dungeon-coverage holds run.json (the set, the probe plan and the stamp of what built it)
and rows.csv (one row per built cell, appended chunk by chunk), so a run cut short keeps what it built and a
later run can carry finished rows forward. summary.md, families.csv and cells.csv appear when it completes.
"""
from __future__ import annotations

import csv
import hashlib
import json
import subprocess
from datetime import datetime, timezone
from pathlib import Path

from tools.world_art import envcell_profile as profile
from ue.Tools.manifest_io import write_json_atomic

RUN = "run.json"
ROWS = "rows.csv"
SUMMARY = "summary.md"
# What a built cell's dressing and lighting come from: the dungeon kits and recipes (saved art and light rules),
# the code that fits and lights them, and the hand-placed light slot table.
STAMP_PATHS = (
    "tools/world_art/audit_dungeon_coverage.py",
    "ue/Content/Mattekar/Rendition/WorldArt/Dungeons",
    "ue/Plugins/AcBridge/Source",
    "ue/Plugins/AcBridge/Resources/Lighting",
    "ue/Tools/dungeon_recipes.py",
)
EXTRA_COLUMNS = ("probe_key", "stamp", "carried_from")
# The installed exports a plan is made from: a changed export can change a cell's family or neighbours.
EXPORTS = ("landblock_envcells.bin", "landblock_envcell_portals.bin")


def _git(repo: Path, *arguments: str) -> str:
    return subprocess.run(["git", *arguments], cwd=repo, capture_output=True, text=True, check=False).stdout


def stamp(repo: Path = profile.REPO, assets: Path = profile.DEFAULT_ASSETS) -> str:
    """A short hash of the committed trees under STAMP_PATHS, of every uncommitted file there (path, size, time)
    and of the installed exports (size, time). Coarse on purpose: any change there marks rows stale, which
    costs a rebuild, never a miss."""
    parts = [f"{path}={_git(repo, 'rev-parse', f'HEAD:{path}').strip()}" for path in STAMP_PATHS]
    for name in EXPORTS:
        export = assets / name
        parts.append(f"{name} {export.stat().st_size} {export.stat().st_mtime_ns}" if export.is_file() else f"{name} -")
    for line in sorted(_git(repo, "status", "--porcelain", "--untracked-files=all", "--", *STAMP_PATHS).splitlines()):
        name = line[3:].split(" -> ")[-1].strip('"')
        path = repo / name
        detail = f"{path.stat().st_size} {path.stat().st_mtime_ns}" if path.is_file() else "-"
        parts.append(f"{line[:2]} {name} {detail}")
    return hashlib.sha1("\n".join(parts).encode()).hexdigest()[:12]


def create(folder: Path, meta: dict) -> None:
    folder.mkdir(parents=True, exist_ok=False)
    meta = dict(meta, created=datetime.now(timezone.utc).isoformat(timespec="seconds"))
    write_json_atomic(str(folder / RUN), meta, indent=1, encoding="utf-8", trailing_newline=True)


def load_meta(folder: Path) -> dict:
    return json.loads((folder / RUN).read_text(encoding="utf-8"))


def load_rows(folder: Path) -> dict[int, dict]:
    """Built rows by cell id: rows.csv for a run, else (a report written before runs kept rows) its cells.csv."""
    path = folder / ROWS if (folder / ROWS).exists() else folder / "cells.csv"
    if not path.exists():
        return {}
    with path.open(encoding="utf-8", newline="") as stream:
        return {int(row["cell"], 16): row for row in csv.DictReader(stream) if row.get("built") not in (None, "")}


def probe_key(family, context) -> str:
    """What a built row stands for: its family (shape and drawn finishes) and context (what it opens onto)."""
    return hashlib.sha1(repr((family, context)).encode()).hexdigest()[:12]


def append_rows(folder: Path, rows, row_stamp: str, carried_from: str = "") -> int:
    """Append built rows (each with its probe_key), each with the stamp it was built under and the run it was
    carried from, if any."""
    rows = [dict(row, stamp=row.get("stamp") or row_stamp, carried_from=carried_from) for row in rows]
    if not rows:
        return 0
    path = folder / ROWS
    if path.exists():
        with path.open(encoding="utf-8", newline="") as stream:
            earlier = list(csv.DictReader(stream))
            fields = list(earlier[0]) if earlier else []
        missing = [key for row in rows for key in row if key not in fields]
        if missing:
            # A column this version adds (a run started by an older one): widen the file, keep its rows.
            fields += list(dict.fromkeys(missing))
            partial = path.with_suffix(".partial")
            with partial.open("w", encoding="utf-8", newline="") as output:
                writer = csv.DictWriter(output, fieldnames=fields)
                writer.writeheader()
                writer.writerows(earlier)
            partial.replace(path)
    else:
        fields = [key for key in rows[0] if key not in EXTRA_COLUMNS] + list(EXTRA_COLUMNS)
    with path.open("a", encoding="utf-8", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=fields, extrasaction="ignore")
        if output.tell() == 0:
            writer.writeheader()
        writer.writerows(rows)
    return len(rows)


def is_finished(folder: Path) -> bool:
    return (folder / SUMMARY).exists()
