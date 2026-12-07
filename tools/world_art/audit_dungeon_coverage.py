"""Audit every shape a dungeon finish set stands on: what the game dresses it with and how it is lit.

From the repository root, with Play in Editor running in world:

    py -m tools.world_art.audit_dungeon_coverage --cell 0x019E0114
    py -m tools.world_art.audit_dungeon_coverage --tileset citadel
    py -m tools.world_art.audit_dungeon_coverage --surfaces 0x08000110,0x08000111

The set is the finishes a cell draws (--cell), a class of tools/music/interior_tilesets.json
(--tileset) or a list (--surfaces). Every installed cell drawing one of them is grouped into a
family by its shape and drawn finishes, and each family's cells by the shapes and finishes they open
onto (their context). One cell per context, the most frequent first, is built where it stands
through the game's own path (ac.DungeonCoverage), and its row says what it drew and how it was lit.
--plan stops before the editor. docs/dungeon-coverage-audit.md reads the report.

A run keeps its plan and its rows in its folder as it goes, 48 cells at a time:

    py -m tools.world_art.audit_dungeon_coverage --resume out/dungeon-coverage/<run>
    py -m tools.world_art.audit_dungeon_coverage --from out/dungeon-coverage/<report> [--open-only]

--resume builds what a stopped run had not built yet. --from audits the same set again, rebuilding only
the open contexts (native, dark, unsettled, not built) and the rows built before a change to the dungeon
kits, recipes, light rules or AcBridge code, and carries the rest; --open-only carries every closed row.

Every run also asks about the server's doors in the set's cells (server_objects, the ACE world dump): each cell
holding one is built where it stands and the editor names the Remastered owner that takes each door there, so
server.csv and the summary list the doors left retail in fitted rooms. --server-limit caps those cells, --no-server
skips them.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import time
from collections import Counter, defaultdict
from pathlib import Path
from uuid import uuid4

from tools.world_art import coverage_runs as runs
from tools.world_art import coverage_status as marks
from tools.world_art import envcell_profile as profile
from tools.world_art import server_objects

OUTSIDE = 0xFFFF
TILESETS = profile.REPO / "tools/music/interior_tilesets.json"
REPORTS = profile.REPO / "out/dungeon-coverage"
# Cells asked of the editor at a time; a run stopped mid-chunk loses only that chunk.
CHUNK = 48
# The whole run's progress, "<built> <total>", for the editor's Dungeon Atlas panel.
RUN_PROGRESS = profile.REPO / "ue/Saved/DungeonCoverage/run.progress"
# A dressed cell is partial when a role of its retail shell (floor, walls, ceiling) of at least ROLE_M2 is less than
# COVERED_SHARE covered by what the remaster draws. The first rules; add to them as fits show what they miss.
ROLE_M2 = 1.0
COVERED_SHARE = 0.5
ROLES = (("floor", "floor"), ("wall", "walls"), ("ceiling", "ceiling"))
DRESSED = ("dressed", "partial")
# A level patch faces up (floor) or down (ceiling) at least this steeply; AcWorldStreamerCoverage.cpp's CoverFloorNormalZ.
LEVEL_NORMAL_Z = 0.7
# The scope of a ceiling-only context whose room is paved in another palette's finish.
CAPS_OTHER_ROOM = "caps another palette's room"


def hex_id(value: int) -> str:
    return f"{value:08X}"


def drawn_finishes(shape: int, surfaces: tuple[int, ...], patch_slots: dict[int, list[int]]) -> tuple:
    """(slot, surface) for every slot the shape draws as a planar patch; a shape with none, all its slots."""
    slots = patch_slots.get(shape) or range(len(surfaces))
    return tuple((slot, surfaces[slot]) for slot in slots if slot < len(surfaces))


def choose_set(args, cells, patch_slots) -> tuple[str, frozenset[int]]:
    if args.cell:
        seeds = [int(value, 16) for value in args.cell.split(",")]
        finishes = frozenset(s for seed in seeds for _, s in drawn_finishes(*cells[seed], patch_slots))
        return f"cell-{seeds[0]:08X}" + (f"-and-{len(seeds) - 1}" if len(seeds) > 1 else ""), finishes
    if args.tileset:
        catalog = json.loads(TILESETS.read_text(encoding="utf-8"))
        return args.tileset, frozenset(0x08000000 | int(v, 16) for v in catalog["classes"][args.tileset])
    return "surfaces", frozenset(int(v, 16) for v in args.surfaces.split(","))


def rooms_with_walls(walls, cells, frames, boxes, patches, portals):
    """Follow the same open bays, stacked cells and tile siblings as the runtime room dressing."""
    rooms = {cell for cell, (shape, surfaces) in cells.items()
             if not walls.isdisjoint(surfaces) and (not patches.get(shape) or any(
                 abs(normal[2]) < LEVEL_NORMAL_Z and slot < len(surfaces) and surfaces[slot] in walls
                 for slot, normal, _, _ in patches[shape]))}
    pending = list(rooms)
    while pending:
        cell = pending.pop()
        shape = cells[cell][0]
        for polygon, other in portals.get(cell, ()):
            bounds = boxes.get(shape, {}).get(polygon)
            if other in rooms or other not in cells or not bounds:
                continue
            low, high = bounds
            same_tile = shape >> 16 == cells[other][0] >> 16 and frames[cell] == frames[other]
            if same_tile or high[2] - low[2] < 0.05 or math.dist(low[:2], high[:2]) >= 9.9:
                rooms.add(other)
                pending.append(other)
    return rooms


def group(cells, patch_slots, portals, finishes, excluded=()):
    """Family (shape, drawn) -> context -> cells. A context is each opening's (polygon, neighbour shape, drawn)."""
    drawn = {cell: drawn_finishes(shape, surfaces, patch_slots) for cell, (shape, surfaces) in cells.items()}
    families: dict[tuple, dict[tuple, list[int]]] = defaultdict(lambda: defaultdict(list))
    for cell, (shape, _) in cells.items():
        if cell in excluded or not any(surface in finishes for _, surface in drawn[cell]):
            continue
        context = tuple(sorted((polygon, cells[other][0], drawn[other]) if other in cells else (polygon, -1, ())
                               for polygon, other in portals.get(cell, ()) if (other & 0xFFFF) != OUTSIDE))
        families[shape, drawn[cell]][context].append(cell)
    return families


def slot_roles(patches) -> dict[int, dict[int, frozenset[str]]]:
    """Shape -> slot -> the roles (floor, wall, ceiling) its planar patches play, by their inward normals."""
    roles: dict[int, dict[int, set[str]]] = defaultdict(lambda: defaultdict(set))
    for shape, faces in patches.items():
        for slot, normal, _, _ in faces:
            roles[shape][slot].add("floor" if normal[2] >= LEVEL_NORMAL_Z else "ceiling" if normal[2] <= -LEVEL_NORMAL_Z else "wall")
    return {shape: {slot: frozenset(found) for slot, found in by_slot.items()} for shape, by_slot in roles.items()}


def scope(family, context, finishes, roles=None) -> str:
    """Whether a context belongs to the set: its family draws only the set's finishes, and, for a cell that draws only
    ceiling, the floors it opens onto are the set's too. A ceiling finish two palettes share (the oak cap over their
    vaults, #4697) says nothing about whose room it closes; the room's floor does. roles: slot_roles."""
    shape, drawn = family
    if not all(surface in finishes for _, surface in drawn):
        return "shares finishes"
    roles = roles or {}
    if drawn and all(roles.get(shape, {}).get(slot) == {"ceiling"} for slot, _ in drawn):
        floors = {surface for _, other, other_drawn in context for slot, surface in other_drawn
                  if "floor" in roles.get(other, {}).get(slot, ())}
        if any(surface not in finishes for surface in floors):
            return CAPS_OTHER_ROOM
    return "in set"


def plan(families, contexts_per_family: int, limit: int):
    """One probe per context, the families and their contexts most frequent first, at most limit in all."""
    ranked = sorted(families.items(), key=lambda item: (-sum(map(len, item[1].values())), item[0]))
    probes = []
    for depth in range(contexts_per_family):
        for family, contexts in ranked:
            ordered = sorted(contexts.items(), key=lambda item: (-len(item[1]), item[1][0]))
            if depth < len(ordered) and len(probes) < limit:
                probes.append((family, ordered[depth][0], ordered[depth][1][0]))
    return probes


def owner(path: str) -> str:
    """The kit a piece or material belongs to: its first two folders below the shared roots, or a generated tag."""
    if path.startswith("generated:"):
        tags = path.removeprefix("generated:").split("/")
        # Drudge hall panels use the shared town-surround attachment helper but all three
        # donors (wall, floor and ceiling) come from the Drudge Citadel kit.
        if "MattekarDrudgeHall" in tags:
            return "Dungeons/DrudgeCitadel"
        if "MattekarEarthTunnelJunction" in tags:
            return "Dungeons/EarthTunnel"
        return "generated:" + tags[0]
    folders = [part for part in path.split("/")[1:-1]]
    while folders and folders[0] in ("Game", "Mattekar", "Rendition", "WorldArt"):
        folders.pop(0)
    if folders[:2] == ["Dungeons", "FurnishedChamber"]:
        return "Dungeons/Academy"
    return "/".join(folders[:2]) or path


def uncovered_surfaces(row: dict) -> list[str] | None:
    """The roles of the retail shell (floor, walls, ceiling) nothing the remaster draws covers, or None when the row
    does not say (built before rows measured them, or the shell's triangles were unreadable)."""
    measured = dict(part.split("=", 1) for part in (row.get("surfaces") or "").split(";") if "=" in part)
    if not measured:
        return None
    uncovered = []
    for key, name in ROLES:
        covered, area = (float(value) for value in measured.get(key, "0/0").split("/"))
        if area >= ROLE_M2 and covered < COVERED_SHARE * area:
            uncovered.append(name)
    return uncovered


def uncovered_text(row: dict) -> str:
    """The uncovered roles and what shows there: the retail surface (native) while the shell draws, else nothing
    (missing: a replacement model that leaves the role out)."""
    roles = uncovered_surfaces(row)
    if not roles:
        return ""
    return f"{', '.join(roles)} {'native' if row.get('shell_drawn') == '1' else 'missing'}"


def classify(row: dict) -> tuple[str, str, list[str]]:
    """(architecture, lighting, owners) of one probe row. Architecture is native, dressed, partial (dressed, with a
    role of the shell left uncovered: uncovered_text) or not built."""
    if row.get("built") != "1" or row.get("shell_drawn") == "":
        return "not built", "-", []
    pieces = [piece.rsplit("*", 1)[0] for piece in row["pieces"].split(";") if piece]
    materials = [slot.split("=", 1)[1] for slot in row["restyled"].split(";") if slot]
    owners = sorted({owner(path) for path in pieces + materials})
    dressed = row["replaced"] == "1" or pieces or materials
    architecture = ("partial" if uncovered_surfaces(row) else "dressed") if dressed else "native"
    if row.get("fixtures") or int(row["lit_slots"] or 0) + int(row["retail_visible"] or 0) + int(row["shell_lights"] or 0):
        lighting = "lit"
    elif int(row["suppressed_slots"] or 0):
        lighting = "covered by a nearby light"
    elif int(row.get("room_lit_slots") or 0):
        # A room that counts only lights that show something met its minimum elsewhere in the room.
        lighting = "lit by its room"
    elif int(row["reached_by"] or 0):
        lighting = "in a neighbour's rule reach"
    else:
        # A room placed slots here but none lit: name why, the fix differs.
        reasons = [reason for column, reason in (("blocked_slots", "slot blocked by a prop"),
                                                 ("not_needed_slots", "room minimum already met"))
                   if int(row.get(column) or 0)]
        lighting = "dark" + (f" ({', '.join(reasons)})" if reasons else "")
    if row["settled"] != "1":
        lighting += " (unsettled)"
    return architecture, lighting, owners


def measured(row: dict) -> dict:
    """A built row's outcome as a report row carries it (what a review mark compares)."""
    architecture, lighting, _ = classify(row)
    return dict(architecture=architecture, lighting=lighting,
                uncovered=uncovered_text(row) if architecture == "partial" else "")


def is_open(row: dict, statuses=None) -> bool:
    """Whether a built row still needs work: native, partial, dark, unsettled or not built, unless (statuses: the
    set's review marks) the user closed it and it still measures what they closed. Unsettled and not built rows
    are open whatever their mark: they measured nothing yet."""
    outcome = measured(row)
    architecture, lighting = outcome["architecture"], outcome["lighting"]
    if architecture == "not built" or "unsettled" in lighting:
        return True
    if statuses and marks.is_closed(marks.review(statuses.get(row.get("probe_key")), outcome)):
        return False
    return architecture in ("native", "partial") or lighting.startswith("dark")


def needs_build(row: dict | None, key: str, current_stamp: str, open_only: bool, statuses=None) -> bool:
    """Whether --from rebuilds a context: never built for this probe (its family or context differs), still open,
    or (unless open_only) built before a change."""
    if row is None or row.get("probe_key") != key or is_open(row, statuses):
        return True
    return not open_only and row.get("stamp") != current_stamp


def reusable(row: dict | None, key: str, current_stamp: str, open_only: bool, statuses=None) -> bool:
    """Whether a run keeps a row it already holds (--resume): built for this probe under the current stamp, or,
    in an --open-only run, closed whatever its stamp."""
    if row is None or row.get("probe_key") != key:
        return False
    return row.get("stamp") == current_stamp or (open_only and not is_open(row, statuses))


def previous_meta(folder: Path) -> dict:
    """A report's set and plan: its run.json, or for a report written before runs, its summary's set."""
    if (folder / runs.RUN).exists():
        return runs.load_meta(folder)
    lines = (folder / runs.SUMMARY).read_text(encoding="utf-8").splitlines()
    finishes = next(line for line in lines if line.startswith("Finishes:")).split()[1:]
    return dict(set=lines[0].removeprefix("# Dungeon coverage: ").strip(), finishes=finishes)


def probe_neighbours(probes, cells, frames, portals):
    """Build the whole tile placement and its mouths: a recess's light may belong to a nonadjacent sibling."""
    placements = defaultdict(list)
    def placement(cell):
        return cell >> 16, cells[cell][0] >> 16, frames[cell]
    for cell in frames:
        placements[placement(cell)].append(cell)
    result = {}
    for _, _, cell in probes:
        siblings = placements[placement(cell)]
        nearby = set(siblings)
        nearby.update(other for member in siblings for _, other in portals.get(member, ()) if (other & 0xFFFF) != OUTSIDE)
        result[cell] = sorted(nearby - {cell})
    return result


def build(todo, neighbours, folder: Path, row_stamp: str, done: int, total: int) -> None:
    """Build the probes a chunk at a time, appending each chunk's rows (keyed to their probe) to the run as it lands."""
    RUN_PROGRESS.parent.mkdir(parents=True, exist_ok=True)
    try:
        RUN_PROGRESS.write_text(f"{done} {total}", encoding="ascii")
        for start in range(0, len(todo), CHUNK):
            chunk = todo[start:start + CHUNK]
            rows = request_native(chunk, neighbours)
            done += runs.append_rows(folder, (dict(rows[cell], probe_key=runs.probe_key(family, context))
                                              for family, context, cell in chunk), row_stamp)
            RUN_PROGRESS.write_text(f"{done} {total}", encoding="ascii")
            print(f"{done} of {total} cells built", flush=True)
    finally:
        RUN_PROGRESS.unlink(missing_ok=True)


def request_line(cell: int, neighbours, objects=()) -> str:
    """One ac.DungeonCoverage request: the cell, its neighbours, then the server objects placed in it, joined to the
    last cell by "|" with no space: an editor built before them reads that token's hex up to the "|" and ignores
    the rest, so it builds no stray cell."""
    line = " ".join(hex_id(c) for c in [cell, *neighbours])
    return f"{line}|{server_objects.request_tokens(objects)}" if objects else line


def request_native(probes, neighbours, stall_seconds: float = 660.0, objects=None):
    """Build the probes in the running game; waits while the native job reports progress (a batch may take 600 s).
    objects: cell -> the server objects placed there, whose owners each row then names."""
    from tools.harness.editor_bridge import EditorBridge

    bridge = EditorBridge(timeout=120)
    bridge.connect()
    if not bridge.is_pie_running():
        raise RuntimeError("Start Play in Editor in world: the audit builds the cells through the running game.")
    folder = profile.REPO / "ue/Saved/DungeonCoverage"
    folder.mkdir(parents=True, exist_ok=True)
    token = uuid4().hex
    request, response, progress = (folder / f"{token}{ext}" for ext in (".cells", ".csv", ".progress"))
    lines = [request_line(cell, neighbours[cell], (objects or {}).get(cell, ())) for _, _, cell in probes]
    request.write_text("\n".join(lines) + "\n", encoding="ascii")
    started = False
    try:
        result = str(bridge.exec_console("ac.DungeonCoverage " + token))
        if "AC_DUNGEON_COVERAGE_STARTED" not in result:
            raise RuntimeError(f"The editor did not start the audit (rebuild it, or one is running?): {result}")
        started = True
        seen, last, moved, checked = False, None, time.monotonic(), time.monotonic()
        while not response.exists():
            if time.monotonic() - checked > 30:
                # A closed editor or stopped play session never removes the progress file.
                checked = time.monotonic()
                if not bridge.is_pie_running():
                    raise RuntimeError("Play in Editor stopped during the audit.")
            done = progress.read_text(encoding="utf-8") if progress.exists() else None
            if done is None and seen:
                # The job removes its progress file last, after writing the result.
                if response.exists():
                    break
                raise RuntimeError("The audit stopped before it finished; the editor log says why.")
            seen |= done is not None
            if done != last:
                last, moved = done, time.monotonic()
            elif time.monotonic() - moved > stall_seconds:
                raise TimeoutError("The audit made no progress; the editor log has its state.")
            time.sleep(2)
        with response.open(encoding="utf-8-sig", newline="") as stream:
            rows = {int(row["cell"], 16): row for row in csv.DictReader(stream)}
        if rows.keys() != {cell for _, _, cell in probes}:
            raise ValueError("The editor did not report every requested cell.")
        return rows
    finally:
        try:
            if started and not response.exists():
                bridge.exec_console("ac.DungeonCoverage cancel")
        except Exception:  # noqa: BLE001 -- best effort: the editor may be gone; the files go regardless
            pass
        finally:
            for path in (request, response, progress):
                path.unlink(missing_ok=True)


def drawn_text(drawn) -> str:
    return " ".join(f"{slot}:{surface:08X}" for slot, surface in drawn)


def write_csv(path: Path, rows: list[dict]) -> None:
    with path.open("w", encoding="utf-8", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=list(rows[0]) if rows else ["empty"])
        writer.writeheader()
        writer.writerows(rows)


def report(folder: Path, name: str, finishes, families, probes, rows, statuses=None, roles=None, server=None) -> Counter:
    """cells.csv (one row per probe), families.csv (ranked) and summary.md; returns occurrences by outcome.
    statuses: the set's review marks by probe key (coverage_status); roles: slot_roles, for each context's scope;
    server: server_report's (object rows, dump name, cells built, cells asked about, cells and objects the limit
    left out) for server.csv and its section."""
    scopes = {(family, context): scope(family, context, finishes, roles) for family, contexts in families.items()
              for context in contexts}
    outcomes = {}
    cell_rows = []
    for family, context, cell in probes:
        row = rows.get(cell)
        architecture, lighting, owners = classify(row) if row else ("not probed", "-", [])
        uncovered = uncovered_text(row) if architecture == "partial" else ""
        cell_row = dict(cell=hex_id(cell), shape=hex_id(family[0]), drawn=drawn_text(family[1]), scope=scopes[family, context],
                        context_cells=len(families[family][context]), architecture=architecture,
                        lighting=lighting, owners=" ".join(owners), uncovered=uncovered, review="",
                        **{k: v for k, v in (row or {}).items() if k != "cell"})
        cell_row["probe_key"] = runs.probe_key(family, context)
        cell_row["review"] = marks.review((statuses or {}).get(cell_row["probe_key"]), cell_row)
        outcomes[family, context] = architecture, lighting, owners, uncovered, cell_row["review"]
        cell_rows.append(cell_row)
    occurrences = Counter()
    lighting_occurrences = Counter()
    review_occurrences = Counter()
    family_rows = []
    for family, contexts in families.items():
        cells = [c for members in contexts.values() for c in members]
        seen = [(len(contexts[ctx]), *outcomes[family, ctx], ctx) for ctx in contexts if (family, ctx) in outcomes]
        unprobed = sum(len(members) for ctx, members in contexts.items() if (family, ctx) not in outcomes)
        for count, architecture, lighting, _, _, status, _ in seen:
            occurrences[architecture] += count
            lighting_occurrences[lighting] += count
            review_occurrences[status] += count if status else 0
        occurrences["not probed"] += unprobed
        architectures = sorted({s[1] for s in seen}) or ["not probed"]
        lightings = sorted({s[2] for s in seen}) or ["-"]
        example = min(seen, key=lambda s: (s[1] != "native", -s[0]), default=None)
        # A family is in the set when one of its contexts is; one whose every context caps another palette's room says so.
        family_scopes = {scopes[family, ctx] for ctx in contexts}
        family_rows.append(dict(
            shape=hex_id(family[0]), drawn=drawn_text(family[1]),
            scope="in set" if "in set" in family_scopes else min(family_scopes),
            in_set_cells=sum(len(members) for ctx, members in contexts.items() if scopes[family, ctx] == "in set"),
            occurrences=len(cells),
            landblocks=len({c >> 16 for c in cells}), contexts=len(contexts), probed=len(seen),
            unprobed_cells=unprobed, architecture=" / ".join(architectures), lighting=" / ".join(lightings),
            owners=" ".join(sorted({o for s in seen for o in s[3]})),
            review=" / ".join(sorted({s[5] for s in seen if s[5]})),
            example=hex_id(contexts[example[-1]][0] if example else cells[0])))
    family_rows.sort(key=lambda r: (-r["occurrences"], r["shape"]))
    write_csv(folder / "cells.csv", cell_rows)
    write_csv(folder / "families.csv", family_rows)
    total = sum(r["occurrences"] for r in family_rows)
    lines = [f"# Dungeon coverage: {name}", "",
             f"Finishes: {' '.join(hex_id(s) for s in sorted(finishes))}", "",
             f"{total:,} installed cells in {len(family_rows):,} families (shape and drawn finishes), "
             f"{sum(r['contexts'] for r in family_rows):,} contexts (what they open onto); "
             f"{len(probes):,} cells {'built' if rows else 'planned (--plan)'}.",
             "Counts are cell placements, each counted by the outcome of its context's built cell.", ""]
    carried = Counter(row["carried_from"] for row in rows.values() if row.get("carried_from"))
    if carried:
        lines[-1:-1] = [f"{sum(carried.values()):,} built cells carried from {', '.join(sorted(carried))} "
                        f"(closed and unchanged since); {len(rows) - sum(carried.values()):,} built in this run."]
    lines += ["| Architecture | Cells |", "| --- | ---: |"]
    lines += [f"| {k} | {v:,} |" for k, v in sorted(occurrences.items())]
    lines += ["", "| Lighting | Cells |", "| --- | ---: |"]
    lines += [f"| {k} | {v:,} |" for k, v in sorted(lighting_occurrences.items())]
    if +review_occurrences:
        lines += ["", "| Review | Cells |", "| --- | ---: |"]
        lines += [f"| {k} | {v:,} |" for k, v in sorted((+review_occurrences).items())]
    lines += ["", f"{sum(r['in_set_cells'] for r in family_rows):,} of the cells are in families drawing only the set's "
              "finishes (a ceiling-only cell, over a floor of the set); the rest share some finishes with another palette."]

    def matching(keep, whole_family=False, by_scope=False):
        """Per family, the cells of the probed contexts whose own outcome passes keep (or all its probed cells).
        keep takes (architecture, lighting, review); a context the user closed (approved, intentional) is left out.
        by_scope: a family's contexts in the set and out of it make a row each."""
        selected = []
        for family, contexts in families.items():
            probed = [(ctx, outcomes[family, ctx]) for ctx in contexts
                      if (family, ctx) in outcomes and not marks.is_closed(outcomes[family, ctx][4])]
            chosen = [(ctx, outcome) for ctx, outcome in probed if keep(outcome[0], outcome[1], outcome[4])]
            if not chosen:
                continue
            if whole_family:
                chosen = probed
            groups = defaultdict(list)
            for item in chosen:
                groups[by_scope and scopes[family, item[0]] == "in set"].append(item)
            for group in groups.values():
                cells = [c for ctx, _ in group for c in contexts[ctx]]
                biggest = max(group, key=lambda item: len(contexts[item[0]]))[0]
                selected.append(dict(cells=len(cells), landblocks=len({c >> 16 for c in cells}), shape=hex_id(family[0]),
                                     drawn=drawn_text(family[1]), example=hex_id(contexts[biggest][0]),
                                     owners=" ".join(sorted({o for _, outcome in group for o in outcome[2]})),
                                     uncovered=" / ".join(sorted({outcome[3] for _, outcome in group if outcome[3]})),
                                     review=" / ".join(sorted({outcome[4] for _, outcome in group if outcome[4]})),
                                     in_set=all(scopes[family, ctx] == "in set" for ctx, _ in group)))
        return sorted(selected, key=lambda r: (-r["cells"], r["shape"]))

    def table(title, selected, columns=()):
        """columns: extra (label, field) pairs after Owners."""
        out = ["", f"## {title}", "", "| Cells | Landblocks | Shape | Drawn | Example | Owners |"
               + "".join(f" {label} |" for label, _ in columns),
               "| ---: | ---: | --- | --- | --- | --- |" + " --- |" * len(columns)]
        out += [f"| {r['cells']} | {r['landblocks']} | {r['shape']} | {r['drawn']} | {r['example']} | {r['owners']} |"
                + "".join(f" {r[field]} |" for _, field in columns) for r in selected[:25]]
        return out if selected else []

    # Agent marks first: they wait on the user. Then what a re-check found changed since the user closed it.
    lines += table("Awaiting review", matching(lambda _, __, review: marks.is_awaiting(review)), [("Review", "review")])
    lines += table("Changed since approval", matching(lambda _, __, review: review == marks.CHANGED),
                   [("Review", "review")])
    native = matching(lambda architecture, *_: architecture == "native", by_scope=True)
    lines += table("Native families drawing only the set's finishes", [r for r in native if r["in_set"]])
    lines += table("Native families sharing some finishes with another palette", [r for r in native if not r["in_set"]])
    lines += table("Partly dressed: a role of the shell left uncovered",
                   matching(lambda architecture, *_: architecture == "partial"), [("Uncovered", "uncovered")])
    lines += table("Dressed but dark", matching(
        lambda architecture, lighting, _: architecture in DRESSED and lighting.startswith("dark") and "unsettled" not in lighting))
    # Within one scope only: a cap dressed over the set's floor and native over another palette's is no missed context.
    def same_scope(r):
        return r["shape"], r["drawn"], r["in_set"]
    mixed = {same_scope(r) for r in matching(lambda architecture, *_: architecture in DRESSED, by_scope=True)} & \
        {same_scope(r) for r in native}
    lines += table("Dressed in one context, native in another", [
        r for r in matching(lambda architecture, *_: architecture in DRESSED + ("native",), whole_family=True, by_scope=True)
        if same_scope(r) in mixed])
    if any("not built" in r["architecture"].split(" / ") for r in family_rows):
        lines += ["", "Some built cells did not finish in time (`not built`): run the audit again."]
    # Finishes outside the set that its families also draw: candidates to add to it, or another palette.
    beside = Counter()
    for (shape, drawn), contexts in families.items():
        count = sum(map(len, contexts.values()))
        for surface in {surface for _, surface in drawn if surface not in finishes}:
            beside[surface] += count
    if beside:
        lines += ["", "## Finishes drawn beside the set", "", "| Finish | Cells |", "| --- | ---: |"]
        lines += [f"| {hex_id(surface)} | {count:,} |" for surface, count in beside.most_common(15)]
    if server is not None:
        object_rows, source, built_cells, placed_cells, skipped_cells, skipped_objects = server
        if object_rows:
            write_csv(folder / "server.csv", object_rows)
        lines += server_objects.summary(object_rows, source, built_cells, placed_cells, skipped_cells, skipped_objects)
    (folder / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return occurrences


def server_pass(objects, probes, cells, cell_data, portals) -> dict:
    """Build each cell holding a server object where it stands, with its neighbours, asking each object's owner."""
    environments = {(cell >> 16, family[0] >> 16) for family, _, cell in probes}
    frames = profile.read_cell_frames(cell_data, (cell for cell, (shape, _) in cells.items()
                                                 if (cell >> 16, shape >> 16) in environments))
    neighbours = probe_neighbours(probes, cells, frames, portals)
    built = {}
    for start in range(0, len(probes), CHUNK):
        built.update(request_native(probes[start:start + CHUNK], neighbours, objects=objects))
        print(f"{len(built)} of {len(probes)} server object cells built", flush=True)
    return built


def server_report(objects, rows, families, finishes, roles, source, candidates, statuses=None):
    """report's server argument from the server pass's rows. candidates: every cell holding an object, before the
    limit, so the summary says what the limit left out."""
    where = {cell: (family, context) for family, contexts in families.items() for context, members in contexts.items()
             for cell in members}

    def describe(cell):
        family, context = where[cell]
        return dict(shape=hex_id(family[0]), drawn=drawn_text(family[1]), scope=scope(family, context, finishes, roles))

    object_rows = server_objects.rows(objects, rows, lambda row: classify(row)[0], describe, statuses)
    skipped = {cell: placed for cell, placed in candidates.items() if cell not in objects}
    return object_rows, source, len(rows), len(objects), len(skipped), sum(map(len, skipped.values()))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument("--cell", help="0xLLLLCCCC[,...]: the set is the finishes these cells draw")
    choice.add_argument("--tileset", help="a class of tools/music/interior_tilesets.json")
    choice.add_argument("--surfaces", help="comma-separated 0x08 surface ids")
    choice.add_argument("--resume", type=Path, help="a stopped run's folder: build what it had not built")
    choice.add_argument("--from", dest="source", type=Path,
                        help="a report's folder: audit its set again, rebuilding only what is open or stale")
    parser.add_argument("--contexts", type=int, help="contexts built per family (default 2, or the report's)")
    parser.add_argument("--limit", type=int, help="cells built in all (default 400, or the report's)")
    parser.add_argument("--in-set-only", action="store_true",
                        help="build only families whose drawn finishes all belong to the set; inherited on re-check")
    parser.add_argument("--exclude-room-wall", type=lambda value: int(value, 0),
                        help="skip rooms using this retail wall, including their adjoining floors and ceilings")
    parser.add_argument("--require-room-walls", help="comma-separated retail walls; the room must draw one of them")
    parser.add_argument("--open-only", action="store_true",
                        help="with --from: carry every closed row, even one built before a change")
    parser.add_argument("--plan", action="store_true", help="report the families without the editor")
    parser.add_argument("--server-limit", type=int, default=400, help="cells holding server objects built (default 400)")
    parser.add_argument("--no-server", action="store_true", help="skip the server objects (doors) in the set's cells")
    parser.add_argument("--assets", type=Path, default=profile.DEFAULT_ASSETS)
    args = parser.parse_args()
    cell_data = (args.assets / "landblock_envcells.bin").read_bytes()
    cells = profile.read_cells(cell_data)
    boxes, patches, portals = profile.read_portals((args.assets / "landblock_envcell_portals.bin").read_bytes(),
                                               include_neighbors=True)
    patch_slots = {shape: sorted({p[0] for p in faces}) for shape, faces in patches.items()}
    roles = slot_roles(patches)
    if args.resume or args.source:
        meta = runs.load_meta(args.resume) if args.resume else previous_meta(args.source)
        if args.resume and runs.is_finished(args.resume):
            raise SystemExit(f"{args.resume} has finished; re-check it with --from instead.")
        name, finishes = meta["set"], frozenset(int(value, 16) for value in meta["finishes"])
        open_only = meta.get("open_only", False) if args.resume else args.open_only
    else:
        name, finishes = choose_set(args, cells, patch_slots)
        meta = {}
        open_only = False
    contexts = args.contexts or meta.get("contexts", 2)
    limit = args.limit or meta.get("limit", 400)
    excluded_wall = args.exclude_room_wall or meta.get("excluded_wall")
    required_walls = ([int(value, 16) for value in args.require_room_walls.split(",")]
                      if args.require_room_walls else meta.get("required_walls", []))
    frames = profile.read_cell_frames(cell_data, cells) if excluded_wall or required_walls else {}
    excluded = rooms_with_walls({excluded_wall}, cells, frames, boxes, patches, portals) if excluded_wall else set()
    if required_walls:
        eligible = rooms_with_walls(set(required_walls), cells, frames, boxes, patches, portals)
        excluded.update(cells.keys() - eligible)
    families = group(cells, patch_slots, portals, finishes, excluded)
    in_set_only = args.in_set_only or meta.get("in_set_only", False)
    targets = {key: members for key, members in families.items() if all(s in finishes for _, s in key[1])} if in_set_only else families
    probes = plan(targets, contexts, limit)
    objects, source = ({}, "") if args.no_server else server_objects.load(
        {cell for contexts in targets.values() for members in contexts.values() for cell in members})
    where = {cell: (family, context) for family, contexts in targets.items() for context, members in contexts.items()
             for cell in members}
    # Every Setup in every family first, at most --server-limit cells in all.
    chosen = server_objects.order(objects, lambda cell: where[cell][0])[:args.server_limit]
    candidates, objects = objects, {cell: objects[cell] for cell in chosen}
    server_probes = [(*where[cell], cell) for cell in chosen]
    REPORTS.mkdir(parents=True, exist_ok=True)
    if args.plan:
        folder = REPORTS / f"{name}-{uuid4().hex[:8]}"
        folder.mkdir()
        server = None if args.no_server else server_report(objects, {}, families, finishes, roles, source, candidates,
                                                             marks.load(name))
        print(dict(report(folder, name, finishes, families, probes, {}, marks.load(name), roles, server)),
              folder / runs.SUMMARY, flush=True)
        return
    current = runs.stamp(assets=args.assets)
    keys = {cell: runs.probe_key(family, context) for family, context, cell in probes}
    statuses = marks.load(name)
    if args.resume:
        folder = args.resume
        if meta.get("stamp") != current:
            print("The kits, code or exports changed since this run started: rows built before rebuild.", flush=True)
    else:
        folder = REPORTS / f"{name}-{uuid4().hex[:8]}"
        runs.create(folder, dict(set=name, finishes=[hex_id(s) for s in sorted(finishes)], contexts=contexts,
                                 limit=limit, stamp=current, source=args.source.name if args.source else "",
                                 open_only=open_only, in_set_only=in_set_only, excluded_wall=excluded_wall,
                                 required_walls=required_walls, seed_cells=args.cell or meta.get("seed_cells"),
                                 probes=[hex_id(cell) for _, _, cell in probes]))
        if args.source:
            previous = runs.load_rows(args.source)
            kept = [previous[cell] for _, _, cell in probes
                    if not needs_build(previous.get(cell), keys[cell], current, open_only, statuses)]
            runs.append_rows(folder, kept, current, carried_from=args.source.name)
    # A row counts when it was built for this probe under this stamp; a later row for a cell replaces an earlier one.
    built = {cell: row for cell, row in runs.load_rows(folder).items()
             if cell in keys and reusable(row, keys[cell], current, open_only, statuses)}
    todo = [probe for probe in probes if probe[2] not in built]
    print(f"{folder}: {len(built)} cells already built or carried, {len(todo)} to build", flush=True)
    try:
        environments = {(cell >> 16, family[0] >> 16) for family, _, cell in todo}
        frames = profile.read_cell_frames(cell_data, (cell for cell, (shape, _) in cells.items()
                                                     if (cell >> 16, shape >> 16) in environments))
        build(todo, probe_neighbours(todo, cells, frames, portals), folder, current, len(built), len(probes))
        server_rows = server_pass(objects, server_probes, cells, cell_data, portals) if server_probes else {}
    except (RuntimeError, TimeoutError, ValueError, OSError) as error:
        raise SystemExit(f"Stopped: {error} Resume with --resume {folder}") from error
    server = None if args.no_server else server_report(objects, server_rows, families, finishes, roles, source,
                                                         candidates, statuses)
    counts = report(folder, name, finishes, families, probes,
                    {cell: row for cell, row in runs.load_rows(folder).items() if row.get("probe_key") == keys.get(cell)},
                    statuses, roles, server)
    print(dict(counts), folder / runs.SUMMARY, flush=True)

if __name__ == "__main__":
    main()
