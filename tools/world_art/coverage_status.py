"""Review marks on a dungeon coverage set's contexts (docs/dungeon-coverage-audit.md "Reviewing the pass").

One file per set under tools/world_art/coverage_status/, committed so every session and machine sees the same
marks. A mark belongs to a context (its probe key: the family and what it opens onto), or to a server object the
audit found in a fitted room (server:<guid>, from the report's server.csv):

    agent fit, agent lit   an agent finished fitting or lighting it; it waits for review
    approved               the user accepted it as it plays
    intentional            the user keeps it as it is (native, partial or dark), with a reason

approved and intentional close a context while the audit still measures what was recorded with them; a different
outcome reopens it as "changed since approval". From the repository root:

    py -m tools.world_art.coverage_status mark out/dungeon-coverage/<report> 0x005B0132 agent-fit
    py -m tools.world_art.coverage_status mark out/dungeon-coverage/<report> 0x005B0132 intentional --reason "..."
    py -m tools.world_art.coverage_status mark out/dungeon-coverage/<report> server:7604B0E0 intentional --reason "..."
    py -m tools.world_art.coverage_status list out/dungeon-coverage/<report>

Agents write agent marks; approved and intentional are the user's (the Dungeon Atlas panel), or an agent's only on
the user's explicit word.
"""
from __future__ import annotations

import argparse
import csv
import json
from datetime import datetime, timezone
from pathlib import Path

from tools.rendition.settings_apply_v1 import writer_lock
from tools.world_art import envcell_profile as profile
from ue.Tools.manifest_io import write_json_atomic

STATUS = profile.REPO / "tools/world_art/coverage_status"
AGENT = ("fit", "lit")
REVIEWS = ("approved", "intentional")
MARKS = ("agent-fit", "agent-lit", "approved", "intentional", "clear")
CHANGED = "changed since approval"
UNMEASURED = ("not built", "not probed")
# A server object's probe key: the prefix, then its guid (08X).
SERVER = "server:"
# The Dungeon Atlas's Review filter: one state per status review() returns.
STATES = {"": "unmarked", "agent fit": "agent-fit", "agent lit": "agent-lit", "agent fit, lit": "agent-fit-lit",
          "approved": "approved", "intentional": "intentional", CHANGED: "changed"}


def path(set_name: str, root: Path = STATUS) -> Path:
    return root / f"{set_name}.json"


def load(set_name: str, root: Path = STATUS) -> dict[str, dict]:
    """The set's marks by probe key; none when it has no file yet."""
    file = path(set_name, root)
    return json.loads(file.read_text(encoding="utf-8"))["contexts"] if file.exists() else {}


def save(set_name: str, contexts: dict[str, dict], root: Path = STATUS) -> None:
    root.mkdir(parents=True, exist_ok=True)
    write_json_atomic(str(path(set_name, root)), dict(set=set_name, contexts=dict(sorted(contexts.items()))),
                      indent=1, encoding="utf-8", trailing_newline=True)


def outcome(row: dict) -> str:
    """What the audit measured for a report row, as a mark records it: architecture, lighting and what is uncovered;
    for a server object, its outcome and owner. An unsettled row is the same outcome, not settled yet."""
    if row.get("probe_key", "").startswith(SERVER):
        return f"server | {row.get('status', '')} | {row.get('owner', '')}"
    lighting = row.get("lighting", "").replace(" (unsettled)", "")
    return f"{row.get('architecture', '')} | {lighting} | {row.get('uncovered', '')}"


def review(entry: dict | None, row: dict) -> str:
    """A context's review status against its current report row: "" (no mark), agent fit / agent lit /
    agent fit, lit, approved, intentional, or changed since approval."""
    if not entry:
        return ""
    if entry.get("review"):
        if row.get("architecture") in UNMEASURED or entry.get("outcome") == outcome(row):
            return entry["review"]
        return CHANGED
    # In AGENT order, whatever order a hand-edited file keeps them in.
    stages = [stage for stage in AGENT if stage in entry.get("agent", ())]
    return "agent " + ", ".join(stages) if stages else ""


def is_closed(status: str) -> bool:
    """A context the user closed: approved or kept as it is, and still measuring what they saw."""
    return status in REVIEWS


def is_awaiting(status: str) -> bool:
    return status.startswith("agent ")


def state(status: str) -> str:
    """The Review filter state of a status review() returned."""
    return STATES[status]


def apply(contexts: dict[str, dict], row: dict, mark: str, reason: str = "", by: str = "", now: str = "") -> dict | None:
    """Set mark on the row's context and return its entry (None once cleared). An agent mark asks for a new review
    (it drops an earlier approval); a review takes over the agent marks."""
    key = row["probe_key"]
    if mark == "clear":
        contexts.pop(key, None)
        return None
    now = now or datetime.now(timezone.utc).isoformat(timespec="seconds")
    entry = contexts.setdefault(key, {})
    entry.update(shape=row["shape"], drawn=row["drawn"], cell=row["cell"], context_cells=int(row.get("context_cells") or 0))
    if mark.startswith("agent-"):
        done = set(entry.get("agent", [])) | {mark.removeprefix("agent-")}
        entry["agent"] = [stage for stage in AGENT if stage in done]
        for field in ("review", "reason", "outcome"):
            entry.pop(field, None)
    else:
        entry.pop("agent", None)
        entry.update(review=mark, reason=reason, outcome=outcome(row))
    entry.update(by=by, at=now)
    return entry


def warning(row: dict, mark: str) -> str:
    """Why an agent mark looks early: the report still measures the work as open (re-check before marking)."""
    if mark == "agent-fit" and row.get("architecture") in ("native", "partial"):
        return f"this report still reads {row['architecture']}: re-check the set (--from) before marking it fit"
    if mark == "agent-lit" and row.get("lighting", "").startswith("dark"):
        return "this report still reads it dark: re-check the set (--from) before marking it lit"
    return ""


def report_rows(report: Path) -> dict[str, dict]:
    """A report's cells.csv rows by cell id (08X)."""
    with (report / "cells.csv").open(encoding="utf-8", newline="") as stream:
        return {row["cell"].upper(): row for row in csv.DictReader(stream)}


def report_server_rows(report: Path) -> dict[str, dict]:
    """A report's server.csv rows by probe key (server:<guid>); none for a report without one."""
    file = report / "server.csv"
    if not file.exists():
        return {}
    with file.open(encoding="utf-8", newline="") as stream:
        return {SERVER + row["guid"].upper(): dict(row, probe_key=SERVER + row["guid"].upper())
                for row in csv.DictReader(stream)}


def report_set(report: Path) -> str:
    from tools.world_art import audit_dungeon_coverage as audit

    return audit.previous_meta(report)["set"]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    marking = commands.add_parser("mark", help="mark the context a report's probe cell stands for")
    marking.add_argument("report", type=Path)
    marking.add_argument("cell", help="probe cell (0xLLLLCCCC) or server object (server:GUID), or @file containing one "
                                      "per line")
    marking.add_argument("mark", choices=MARKS)
    marking.add_argument("--reason", default="", help="why (required for intentional)")
    marking.add_argument("--by", default="agent", help="who marks: agent (default) or panel")
    listing = commands.add_parser("list", help="the report's contexts with a mark")
    listing.add_argument("report", type=Path)
    args = parser.parse_args()
    set_name = report_set(args.report)
    rows = report_rows(args.report)
    server_rows = report_server_rows(args.report)
    if args.command == "list":
        contexts = load(set_name)
        by_key = {row.get("probe_key"): row for row in rows.values()} | server_rows
        for key, entry in contexts.items():
            # The report's own probe cell when it holds the context: the one to pass to mark.
            row = by_key.get(key)
            cell, shape = (row["cell"], row["shape"]) if row else (entry["cell"], entry["shape"])
            status = review(entry, row) if row else "not in this report"
            target = key if key.startswith(SERVER) else f"0x{cell}"
            print(f"{target}  {shape}  {status}  {entry.get('reason', '')}")
        return
    cells = Path(args.cell[1:]).read_text(encoding="utf-8-sig").splitlines() if args.cell.startswith("@") else [args.cell]
    if not cells:
        raise SystemExit("Select at least one probe cell.")
    if args.mark == "intentional" and not args.reason.strip():
        raise SystemExit("intentional needs a --reason")
    selected = {}
    for cell in cells:
        target = cell.strip()
        if target.lower().startswith(SERVER):
            row = server_rows.get(SERVER + target[len(SERVER):].upper().removeprefix("0X").zfill(8))
            if not row:
                raise SystemExit(f"{target} is not a server object of {args.report}")
            selected[row["probe_key"]] = row
            continue
        row = rows.get(target.upper().removeprefix("0X").zfill(8))
        if not row:
            raise SystemExit(f"{cell} is not a probe cell of {args.report}")
        if not row.get("probe_key"):
            raise SystemExit(f"{args.report} was written before rows kept their probe key: re-check it (--from) first")
        if note := warning(row, args.mark):
            print(f"Note: {note}")
        selected[row["probe_key"]] = row
    with writer_lock(profile.REPO / "ue/Saved/DungeonAtlas"):
        contexts = load(set_name)
        for row in selected.values():
            apply(contexts, row, args.mark, args.reason.strip(), args.by)
        save(set_name, contexts)
    print(f"{args.mark.capitalize()}: {len(selected)} selected.")


if __name__ == "__main__":
    main()
