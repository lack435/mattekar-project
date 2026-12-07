"""Walk a dungeon coverage report's families in play: one stop per built context, the character standing in it.

From the repository root, after an audit (tools.world_art.audit_dungeon_coverage):

    py -m tools.world_art.dungeon_atlas out/dungeon-coverage/<report>
    py -m tools.world_art.dungeon_atlas out/dungeon-coverage/<report> --show native --shared
    py -m tools.world_art.dungeon_atlas out/dungeon-coverage/<report> --show dressed --review approved

This writes the stops to ue/Saved/DungeonAtlas/atlas.json and, with the editor up, loads them. In Play in
Editor, `ac.DungeonAtlas next` (`prev`, `go <n>`, `here`, `list`) teleports the character onto the floor of
that stop's cell, so the game streams the real dungeon around it: the shape, its neighbours, its lights and
its dressing exactly as in play. The stop's family, finishes, counts and kits stay on screen. The report's server
doors left retail in a fitted room (server.csv, #4727) follow the contexts, each a stop facing the door.
docs/dungeon-coverage-audit.md "Walking the families".
"""
from __future__ import annotations

import argparse
import csv
import math
from collections import Counter, defaultdict
from pathlib import Path

from tools.world_art import audit_dungeon_coverage as audit
from tools.world_art import coverage_runs as runs
from tools.world_art import coverage_status as marks
from tools.world_art import envcell_profile as profile
from ue.Tools.manifest_io import write_json_atomic

ATLAS = profile.REPO / "ue/Saved/DungeonAtlas/atlas.json"
SHOWS = ("native", "partial", "dark", "mixed", "review", "changed", "dressed", "server", "all")
DEFAULT_SHOWS = "native,partial,dark,mixed,review,changed,server"
# The server objects (server_objects.status) the "server" show visits: the gaps in fitted rooms.
SERVER_STATUSES = ("retail in a fitted room",)
# The Review filter, by the state the Review column shows. A context the user closed (approved, intentional) stays
# out unless asked for.
REVIEW_STATES = tuple(marks.STATES.values())
OPEN_REVIEWS = frozenset(REVIEW_STATES) - {"approved", "intentional"}
DEFAULT_REVIEWS = ",".join(state for state in REVIEW_STATES if state in OPEN_REVIEWS)
# A context some kit dressed: fully, or leaving a role of the shell uncovered.
DRESSED = ("dressed", "partial")
# Stand just above the floor, as a retail placement does.
STAND_CM = 0.6
# A floor the character can stand on: an upward face (a ramp's 42 degrees included) of at least STANDABLE_M2.
# A window alcove's sill (1.4 m2) is not one the client places the character on; level floors come first.
UPWARD = 0.7
LEVEL = 0.95
STANDABLE_M2 = 3.0
OUTSIDE = 0xFFFF


def read_csv(path: Path) -> list[dict]:
    with path.open(encoding="utf-8", newline="") as stream:
        return list(csv.DictReader(stream))


def rotate(rotation, point):
    """Point rotated by the quaternion (w, x, y, z)."""
    w, x, y, z = rotation
    px, py, pz = point
    # v + 2 r x (r x v + w v), r = (x, y, z)
    cx, cy, cz = y * pz - z * py + w * px, z * px - x * pz + w * py, x * py - y * px + w * pz
    return (px + 2 * (y * cz - z * cy), py + 2 * (z * cx - x * cz), pz + 2 * (x * cy - y * cx))


def patch_point(normal, distance, a, b):
    """A point of a patch's plane from its frame coordinates, in the shell's frame (AC metres)."""
    u = profile.along(normal)
    v = (normal[1] * u[2] - normal[2] * u[1], normal[2] * u[0] - normal[0] * u[2], normal[0] * u[1] - normal[1] * u[0])
    return tuple(normal[axis] * distance + u[axis] * a + v[axis] * b for axis in range(3))


def floor_point(shape_patches) -> tuple[float, float, float] | None:
    """The centre of the shape's best standable patch (level first, then the largest), in the shell's frame, or None."""
    best = None
    for _, normal, distance, outline in shape_patches:
        if normal[2] < UPWARD or len(outline) < 3:
            continue
        area = cx = cy = 0.0
        for index, (a, b) in enumerate(outline):
            c, d = outline[(index + 1) % len(outline)]
            cross = a * d - c * b
            area += cross
            cx += (a + c) * cross
            cy += (b + d) * cross
        if abs(area) < 1e-6:
            continue
        if abs(area) / 2 < STANDABLE_M2:
            continue
        cx, cy = cx / (3 * area), cy / (3 * area)
        point = patch_point(normal, distance, cx, cy)
        rank = (normal[2] >= LEVEL, abs(area))
        if best is None or rank > best[0]:
            best = rank, point
    return best[1] if best else None


def shape_centre(shape_patches) -> tuple[float, float, float]:
    """The mean of the shape's patch corners, in the shell's frame; its origin when it has none."""
    points = [patch_point(normal, distance, a, b) for _, normal, distance, outline in shape_patches for a, b in outline]
    if not points:
        return (0.0, 0.0, 0.0)
    return tuple(sum(point[axis] for point in points) / len(points) for axis in range(3))


def to_landblock(frame, local):
    position, rotation = frame
    offset = rotate(rotation, local)
    return tuple(position[axis] + offset[axis] for axis in range(3))


def facing(source, target) -> list[float]:
    """The heading (w, x, y, z) that turns a placement at source toward target: a yaw about up, 0 facing +Y."""
    dx, dy = target[0] - source[0], target[1] - source[1]
    if abs(dx) + abs(dy) < 1e-6:
        return [1.0, 0.0, 0.0, 0.0]
    yaw = math.atan2(-dx, dy)
    return [round(math.cos(yaw / 2), 6), 0.0, 0.0, round(math.sin(yaw / 2), 6)]


def standing(cell, shape, frames, patches, cells=None, portals=None, *, within_room=False):
    """Use the cell's floor, then a neighbour's. Within a scoped room, frames holds only eligible cells:
    follow stacked bays to a floor, returning None if none is reachable. Other reports fall back to the origin."""
    own = floor_point(patches.get(shape, ()))
    if own is not None:
        return cell, to_landblock(frames[cell], own), [1.0, 0.0, 0.0, 0.0], False
    target = to_landblock(frames[cell], shape_centre(patches.get(shape, ())))
    frontier = {cell}
    seen = {cell}
    while frontier:
        frontier = {other for member in frontier for _, other in (portals or {}).get(member, ())
                    if (other & 0xFFFF) != OUTSIDE and other in frames and other in (cells or {}) and other not in seen}
        candidates = []
        for other in frontier:
            local = floor_point(patches.get(cells[other][0], ()))
            if local is not None:
                point = to_landblock(frames[other], local)
                candidates.append((math.dist(point, target), other, point))
        if candidates:
            _, other, point = min(candidates)
            return other, point, facing(point, target), True
        if not within_room:
            break
        seen.update(frontier)
    if within_room:
        return None
    return cell, to_landblock(frames[cell], (0.0, 0.0, 0.0)), [1.0, 0.0, 0.0, 0.0], False


def select(cells: list[dict], families: list[dict], shows: set[str], shared: bool, statuses=None,
           reviews=OPEN_REVIEWS) -> list[dict]:
    """The built contexts to visit, most frequent family first, then its biggest context. statuses: the set's review
    marks (coverage_status); each picked row gains its review. A row shows when one of shows picks it and its review
    state (coverage_status.state) is one of reviews: by default every state but approved and intentional."""
    family_of = {(f["shape"], f["drawn"]): f for f in families}
    by_family = defaultdict(list)
    for row in cells:
        row = dict(row, review=marks.review((statuses or {}).get(row.get("probe_key")), row) if row.get("probe_key") else "")
        by_family[row["shape"], row["drawn"]].append(row)
    picked = []
    for key, rows in by_family.items():
        family = family_of.get(key)
        if not family:
            continue
        # A context's own scope (a report from before contexts had one: its family's). Mixed compares contexts of one
        # scope: a cap dressed over the set's floor and native over another palette's is no missed context.
        for row in rows:
            row["scope"] = row.get("scope") or family["scope"]
        outcomes = defaultdict(set)
        for row in rows:
            if not marks.is_closed(row["review"]):
                outcomes[row["scope"]].add(row["architecture"])
        for row in rows:
            if not shared and row["scope"] != "in set":
                continue
            mixed = "native" in outcomes[row["scope"]] and bool(outcomes[row["scope"]] & set(DRESSED))
            if row["architecture"] not in DRESSED + ("native",) or marks.state(row["review"]) not in reviews:
                continue
            dark = row["architecture"] in DRESSED and row["lighting"].startswith("dark") and "unsettled" not in row["lighting"]
            if "all" in shows or row["architecture"] in shows or ("dark" in shows and dark) or ("mixed" in shows and mixed) \
                    or ("review" in shows and marks.is_awaiting(row["review"])) \
                    or ("changed" in shows and row["review"] == marks.CHANGED):
                picked.append((family, row))
    picked.sort(key=lambda item: (-int(item[0]["occurrences"]), item[0]["shape"], item[0]["drawn"], -int(item[1]["context_cells"])))
    return [dict(family=family, row=row) for family, row in picked]


def stops(picked: list[dict], frames, patches, cells=None, portals=None, landings=None) -> list[dict]:
    """The atlas stops. frames must hold every stop cell (and, for the fallback, the cells they open onto)."""
    out = []
    for number, item in enumerate(picked, 1):
        family, row = item["family"], item["row"]
        outcome = row["architecture"]
        if row.get("uncovered"):
            outcome += f" ({row['uncovered']})"
        review = row.get("review", "")
        cell = int(row["cell"], 16)
        shape = int(row["shape"], 16)
        stand_cell, point, heading, seen_from = landings[cell] if landings is not None else standing(cell, shape, frames, patches, cells, portals)
        scope = row.get("scope") or family["scope"]
        stand = [round(value, 4) for value in point]
        stand[2] = round(stand[2] + STAND_CM / 100, 4)
        note = ([f"Seen from 0x{stand_cell:08X}: this shape has no floor of its own, so look toward it."]
                if seen_from else [])
        out.append(dict(
            cell=f"0x{cell:08X}", stand_cell=f"0x{stand_cell:08X}", position=stand, rotation=heading,
            # The editor panel's columns.
            outcome=outcome, lighting=row["lighting"], review=review, probe_key=row.get("probe_key", ""),
            review_outcome=marks.outcome(row), shape=family["shape"], scope=scope,
            drawn=family["drawn"], cells=int(family["occurrences"]), landblocks=int(family["landblocks"]),
            context_cells=int(row["context_cells"]), kits=row["owners"],
            lines=[f"Atlas stop {number} of {len(picked)}: {outcome}, lighting {row['lighting']}",
                   f"Shape {family['shape']} ({scope}), drawn {family['drawn']}",
                   f"{family['occurrences']} cells in {family['landblocks']} landblocks; "
                   f"this context {row['context_cells']} cells; cell 0x{cell:08X}",
                   f"Kits: {row['owners'] or 'none'}"]
                  + ([f"Review: {review}"] if review else []) + note))
    return out


def select_server(rows: list[dict], shows: set[str], shared: bool, statuses=None, reviews=OPEN_REVIEWS) -> list[dict]:
    """The server objects to visit: with "server" (or "all") shown, each one left retail in a fitted room whose review
    state is one of reviews, in the set (or shared), most common Setup first. Each gains its review."""
    if not shows & {"server", "all"}:
        return []
    picked = []
    for row in rows:
        row = dict(row, review=marks.review((statuses or {}).get(row["probe_key"]), row))
        if row["status"] in SERVER_STATUSES and (shared or row["scope"] == "in set") and marks.state(row["review"]) in reviews:
            picked.append(row)
    setups = Counter(row["setup"] for row in picked)
    return sorted(picked, key=lambda row: (-setups[row["setup"]], row["setup"], row["cell"], row["guid"]))


def server_stops(picked: list[dict], frames, patches, cells=None, portals=None, first: int = 1, total: int = 0, landings=None) -> list[dict]:
    """A stop per server object: standing on its cell's floor (or beside it), facing the object. first and total
    number the stops after the contexts'."""
    out = []
    for number, row in enumerate(picked, first):
        cell = int(row["cell"], 16)
        shape = int(row["shape"], 16)
        stand_cell, point, _, _ = landings[cell] if landings is not None else standing(cell, shape, frames, patches, cells, portals)
        target = tuple(float(value) for value in row["position"].split())
        stand = [round(value, 4) for value in point]
        stand[2] = round(stand[2] + STAND_CM / 100, 4)
        outcome = f"server {row['kind']}: {row['status']}"
        review = row.get("review", "")
        out.append(dict(
            cell=f"0x{cell:08X}", stand_cell=f"0x{stand_cell:08X}", position=stand, rotation=facing(point, target),
            outcome=outcome, lighting="", review=review, probe_key=row["probe_key"],
            review_outcome=marks.outcome(row), shape=row["shape"], scope=row["scope"], drawn=row["drawn"],
            cells=1, landblocks=1, context_cells=1, kits=row["owner"],
            lines=[f"Atlas stop {number} of {total or len(picked)}: {outcome}",
                   f"{row['classname']} 0x{row['guid']} (Setup {row['setup']}) at {row['position']} in cell 0x{cell:08X}",
                   f"Room shape {row['shape']} ({row['scope']}), {row['architecture']}, drawn {row['drawn']}",
                   "No Remastered owner takes it here: fit it, or keep it (Intentional) with a reason."]
                  + ([f"Review: {review}"] if review else [])))
    return out


def locate_stops(picked: list[dict], assets: Path, server: list[dict] | None = None, meta=None) -> list[dict]:
    server = server or []
    if not picked and not server:
        return []
    envcells = (assets / "landblock_envcells.bin").read_bytes()
    cells = profile.read_cells(envcells)
    boxes, patches, portals = profile.read_portals((assets / "landblock_envcell_portals.bin").read_bytes(),
                                               include_neighbors=True)
    wanted = {int(item["row"]["cell"], 16) for item in picked} | {int(row["cell"], 16) for row in server}
    # A stop with no floor stands in a cell it opens onto: read those frames too.
    landings = None
    if meta and meta.get("required_walls"):
        frames = profile.read_cell_frames(envcells, cells)
        eligible = audit.rooms_with_walls(set(meta["required_walls"]), cells, frames, boxes, patches, portals)
        if meta.get("excluded_wall"):
            eligible -= audit.rooms_with_walls({meta["excluded_wall"]}, cells, frames, boxes, patches, portals)
        slots = {shape: {patch[0] for patch in faces} for shape, faces in patches.items()}
        finishes = {int(value, 16) for value in meta["finishes"]}
        frames = {cell: frames[cell] for cell in eligible
                  if all(s in finishes for _, s in audit.drawn_finishes(*cells[cell], slots))}
        landings = {cell: standing(cell, cells[cell][0], frames, patches, cells, portals, within_room=True)
                    for cell in wanted if cell in frames}
        picked = [item for item in picked if landings.get(int(item["row"]["cell"], 16))]
        server = [row for row in server if landings.get(int(row["cell"], 16))]
    else:
        wanted |= {other for cell in list(wanted) for _, other in portals.get(cell, ()) if (other & 0xFFFF) != OUTSIDE}
        frames = profile.read_cell_frames(envcells, wanted)
    total = len(picked) + len(server)
    contexts = stops(picked, frames, patches, cells, portals, landings)
    for stop in contexts:
        stop["lines"][0] = stop["lines"][0].replace(f" of {len(picked)}:", f" of {total}:", 1)
    return contexts + server_stops(server, frames, patches, cells, portals, len(picked) + 1, total, landings)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("report", type=Path, help="an out/dungeon-coverage/<report> folder")
    parser.add_argument("--show", default=DEFAULT_SHOWS,
                        help=f"comma-separated, from {', '.join(SHOWS)} (default {DEFAULT_SHOWS})")
    parser.add_argument("--review", default=DEFAULT_REVIEWS,
                        help=f"comma-separated review states to keep, from {', '.join(REVIEW_STATES)}, or all "
                             f"(default {DEFAULT_REVIEWS})")
    parser.add_argument("--shared", action="store_true", help="include families that share finishes with another palette")
    parser.add_argument("--assets", type=Path, default=profile.DEFAULT_ASSETS)
    parser.add_argument("--no-load", action="store_true", help="write the stops without asking the editor to load them")
    args = parser.parse_args()
    shows = set(args.show.split(",")) if args.show else set()
    if shows - set(SHOWS):
        parser.error(f"--show takes {', '.join(SHOWS)}")
    reviews = set(REVIEW_STATES) if args.review == "all" else set(args.review.split(",")) if args.review else set()
    if reviews - set(REVIEW_STATES):
        parser.error(f"--review takes {', '.join(REVIEW_STATES)} or all")
    set_name = marks.report_set(args.report)
    statuses = marks.load(set_name)
    picked = select(read_csv(args.report / "cells.csv"), read_csv(args.report / "families.csv"), shows, args.shared,
                    statuses, reviews)
    server = select_server(list(marks.report_server_rows(args.report).values()), shows, args.shared, statuses, reviews)
    meta = runs.load_meta(args.report) if (args.report / runs.RUN).exists() else {}
    atlas = dict(report=str(args.report.resolve()), review_file=str(marks.path(set_name)),
                 stops=locate_stops(picked, args.assets, server, meta))
    write_json_atomic(str(ATLAS), atlas, indent=1, encoding="utf-8", trailing_newline=True)
    print(f"{len(atlas['stops'])} stops -> {ATLAS}")
    if not args.no_load:
        from tools.harness.editor_bridge import EditorBridge, EditorBridgeError

        try:
            bridge = EditorBridge(timeout=60)
            bridge.connect()
            print(bridge.exec_console("ac.DungeonAtlas load"))
        except (EditorBridgeError, OSError) as error:
            print(f"Editor not reached ({error}); run `ac.DungeonAtlas load` in it.")


if __name__ == "__main__":
    main()
