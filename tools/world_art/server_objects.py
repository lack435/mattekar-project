"""Server-spawned objects in a dungeon coverage audit's cells (#4727).

The DATs place a cell's shell and statics; the server spawns its doors, levers and other objects
(landblock_instance rows of the ACE world dump). The audit builds each cell holding one where it stands and asks
the editor which Remastered owner takes the object there (AcServerObjectOwner), so a retail door in a fitted room
shows up in the report instead of being found by chance.
"""
from __future__ import annotations

from collections import Counter, defaultdict

from tools import ace_world
from tools.world_art import coverage_status as marks

# ACE WeenieType: the server objects the audit asks about. Doors first; fixture kinds (#4660's fires) can join.
KINDS = {19: "door"}
# What the editor writes for an object that keeps its retail art where it stands.
RETAIL = "-"
OWNED = "owned"
RETAIL_FITTED = "retail in a fitted room"
RETAIL_NATIVE = "retail in a native room"
NOT_BUILT = "not built"
NOT_ASKED = "not asked"
STATUSES = (RETAIL_FITTED, RETAIL_NATIVE, OWNED, NOT_BUILT, NOT_ASKED)


def select(placements, weenies, cells) -> dict[int, list[dict]]:
    """Cell -> the placements of an audited kind in cells (a set of full cell ids), each joined to its weenie: kind,
    classname, name and Setup. weenies: wcid -> weenie index entry (ace_world)."""
    by_cell = defaultdict(list)
    for placement in placements:
        weenie = weenies.get(placement["wcid"])
        if placement["cell"] not in cells or not weenie or not weenie.get("setup") or weenie.get("weenie_type") not in KINDS:
            continue
        by_cell[placement["cell"]].append(dict(placement, kind=KINDS[weenie["weenie_type"]], classname=weenie["classname"],
                                               name=weenie.get("name", ""), setup=weenie["setup"]))
    for objects in by_cell.values():
        objects.sort(key=lambda item: item["guid"])
    return dict(by_cell)


def load(cells) -> tuple[dict[int, list[dict]], str]:
    """(select's result, the dump's name) from the local ACE world dump; ({}, "") when there is none (the summary
    says how to fetch it)."""
    try:
        dump = ace_world.find_dump()
        weenies, source, _ = ace_world.load_index()
    except ace_world.DumpMissing:
        return {}, ""
    return select(ace_world.parse_placements(dump), {w["wcid"]: w for w in weenies}, cells), source


def order(objects, family_of) -> list[int]:
    """The cells to build, each pairing of a Setup and a family (family_of: cell -> family) first, so a limit still
    reaches every kind of object in every kind of room; then the rest, the cells holding the most objects first."""
    ranked = sorted(objects, key=lambda cell: (-len(objects[cell]), cell))
    seen, first, rest = set(), [], []
    for cell in ranked:
        pairs = {(item["setup"], family_of(cell)) for item in objects[cell]}
        (first if pairs - seen else rest).append(cell)
        seen |= pairs
    return first + rest


def request_tokens(objects) -> str:
    """The objects as a coverage request carries them after its cells: guid:setup:x:y:z (hex, hex, AC metres),
    comma-separated with no space (audit_dungeon_coverage.request_line)."""
    return ",".join(f"{o['guid']:08X}:{o['setup']:08X}:" + ":".join(f"{value:.4f}" for value in o["origin"])
                    for o in objects)


def owners(text: str | None) -> dict[int, str] | None:
    """A coverage row's server column, guid -> owner (RETAIL for none); None when the editor did not write one."""
    if text is None:
        return None
    result = {}
    for item in filter(None, text.split(";")):
        guid, _, owner = item.partition("=")
        result[int(guid, 16)] = owner
    return result


def status(architecture: str, owner: str | None) -> str:
    """One object's outcome from its cell's architecture (the audit's classify) and the owner the editor named."""
    if architecture == NOT_BUILT:
        return NOT_BUILT
    if owner is None:
        return NOT_ASKED
    if owner != RETAIL:
        return OWNED
    return RETAIL_FITTED if architecture in ("dressed", "partial") else RETAIL_NATIVE


def rows(objects, cell_rows, architecture_of, describe_cell, statuses=None) -> list[dict]:
    """One report row per object. cell_rows: built coverage rows by cell; architecture_of(row) -> the cell's
    architecture; describe_cell(cell) -> shape, drawn finishes and scope of the cell's family; statuses: the set's
    review marks (coverage_status), each object's under server:<guid>."""
    result = []
    for cell, placed in sorted(objects.items()):
        row = cell_rows.get(cell)
        architecture = architecture_of(row) if row else NOT_BUILT
        named = owners(row.get("server")) if row else None
        for item in placed:
            owner = None if named is None else named.get(item["guid"])
            row = dict(guid=f"{item['guid']:08X}", kind=item["kind"], classname=item["classname"], name=item["name"],
                       setup=f"{item['setup']:08X}", cell=f"{cell:08X}", **describe_cell(cell),
                       architecture=architecture, owner="" if owner in (None, RETAIL) else owner,
                       status=status(architecture, owner),
                       position=" ".join(f"{value:.3f}" for value in item["origin"]),
                       probe_key=f"{marks.SERVER}{item['guid']:08X}")
            row["review"] = marks.review((statuses or {}).get(row["probe_key"]), row)
            result.append(row)
    return result


def summary(object_rows, source: str, built_cells: int, placed_cells: int, skipped_cells: int = 0,
            skipped_objects: int = 0) -> list[str]:
    """The report's server-object section: outcomes, each Setup's split, and the retail objects in fitted rooms.
    skipped_*: what the cell limit left out, said plainly so a clean section is not read as complete."""
    lines = ["", "## Server objects", ""]
    if not source:
        return lines + [f"No ACE world dump: run `{ace_world.DUMP_FETCH}` to audit the server's doors."]
    lines += [f"{len(object_rows):,} server {' and '.join(sorted(set(KINDS.values())))}s placed in {placed_cells:,} of the "
              f"set's cells ({source}); {built_cells:,} of those cells built. Each row is the object's own cell, built "
              "where it stands. A composite's per-part kits are not counted."
              + (f" The limit left out {skipped_objects:,} more in {skipped_cells:,} cells (raise --server-limit)."
                 if skipped_cells else ""), "",
              "| Outcome | Objects |", "| --- | ---: |"]
    counted = Counter(row["status"] for row in object_rows)
    lines += [f"| {name} | {counted[name]:,} |" for name in STATUSES if counted[name]]
    by_setup = defaultdict(list)
    for row in object_rows:
        by_setup[row["setup"]].append(row)
    lines += ["", "| Setup | Classes | Placed | Owned | Retail, fitted room | Retail, native room | Owner |",
              "| --- | --- | ---: | ---: | ---: | ---: | --- |"]
    for setup, placed in sorted(by_setup.items(), key=lambda item: (-len(item[1]), item[0])):
        split = Counter(row["status"] for row in placed)
        classes = " ".join(sorted({row["classname"] for row in placed})[:3])
        lines.append(f"| {setup} | {classes} | {len(placed):,} | {split[OWNED]:,} | {split[RETAIL_FITTED]:,} | "
                     f"{split[RETAIL_NATIVE]:,} | {' '.join(sorted({row['owner'] for row in placed if row['owner']}))} |")
    # A door the user kept as it is (intentional, still measuring the same) is no longer a gap.
    fitted = [row for row in object_rows if row["status"] == RETAIL_FITTED and not marks.is_closed(row.get("review", ""))]
    kept = sum(1 for row in object_rows if row["status"] == RETAIL_FITTED) - len(fitted)
    if fitted:
        lines += ["", "### Retail in a fitted room", "", "| Object | Class | Setup | Cell | Shape | Drawn | Review |",
                  "| --- | --- | --- | --- | --- | --- | --- |"]
        lines += [f"| {r['guid']} | {r['classname']} | {r['setup']} | {r['cell']} | {r['shape']} | {r['drawn']} | "
                  f"{r.get('review', '')} |" for r in fitted[:25]]
    if kept:
        lines += ["", f"{kept:,} more retail in a fitted room the review closed (approved or intentional)."]
    return lines
