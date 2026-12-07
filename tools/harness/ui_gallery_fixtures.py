"""UI gallery fixture staging (ADR 0046 P3-07, P3-25): local files a run puts in place before its PIE.

The Map's marker_remove row adds a personal marker and removes it, and the marker store rewrites
`Saved/Mattekar/Accounts/<token>/markers.json` (and `.lkg`) as it does. A run with that row stages
an empty marker file there the same way, so the player's own markers are never touched.

The Journal's page tabs show the local page store, `Saved/Mattekar/Accounts/<token>/Journal/
<player iid as %08X>.json` (and its `.lkg` recovery copy), which the Journal domain loads when the
player first appears in-world. So a run that captures those tabs stages the gallery's own pages
(`fixtures/journal_pages.json`) there before StartPIE, and puts the developer's files, or their
absence, back after PIE stops.

That file is a real local character's when the synthetic player's GID is (ACE hands out GIDs from
0x50000001), so staging is crash-safe and never decides ahead of time what is there:
plan_journal() names each target and where its original will go, the run records that plan in its
marker, stage() moves aside whatever is there when it runs and records what it moved, writes the
fixture only where nothing has appeared since, and records the plan staged; restore() works from
the recorded plan alone, whatever point a killed run reached, and never overwrites or removes a
file it cannot tell is the run's own.
"""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path

JOURNAL_FIXTURE = Path(__file__).resolve().parent / "fixtures" / "journal_pages.json"
# The page store's document schema (FAcJournalPageStore::SaveDocument).
JOURNAL_SCHEMA = 1
# An empty personal marker document, byte for byte as FAcMapMarkerStore writes one (its JSON
# writer's CRLF lines, then a LF), so a replayed restore can tell the store's own empty file is the
# run's.
MAP_MARKERS_DOCUMENT = '{\r\n\t"schema": 1,\r\n\t"markers": []\r\n}\n'


class StagingConflict(OSError):
    """A developer's original and a file the run cannot account for both claim one path."""


def journal_paths(saved_dir: Path, token: str, player_iid: int) -> tuple:
    """The page store's file for this account token and player, and its recovery copy."""
    journal = (Path(saved_dir) / "Mattekar" / "Accounts" / token / "Journal" /
               f"{player_iid:08X}.json")
    return journal, journal.with_name(journal.name + ".lkg")


def journal_document(fixture: Path, player_iid: int) -> str:
    """The page store's document for the fixture's pages, owned by player_iid (the store loads a
    document only for the player it names). Raises ValueError on a fixture the store would refuse
    by its shape: no pages, or pages not numbered 1..n."""
    data = json.loads(Path(fixture).read_text(encoding="ascii"))
    pages = data.get("pages") if isinstance(data, dict) else None
    if not isinstance(pages, list) or not pages or data.get("schema") != JOURNAL_SCHEMA:
        raise ValueError(f"{Path(fixture).name}: expected schema {JOURNAL_SCHEMA} with pages")
    if [page.get("page") for page in pages] != list(range(1, len(pages) + 1)):
        raise ValueError(f"{Path(fixture).name}: pages must be numbered 1..{len(pages)}")
    return json.dumps({"schema": JOURNAL_SCHEMA, "player_iid": f"0x{player_iid:08X}",
                       "pages": pages}, indent=2) + "\n"


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def map_marker_paths(saved_dir: Path, token: str) -> tuple:
    """The Map's personal marker file for this account token (FAcMapMarkerStore), and its recovery
    copy. The store writes both on every add, save, move and delete, and rewrites the recovery copy
    (or removes it, with no marker file) each time it loads."""
    markers = Path(saved_dir) / "Mattekar" / "Accounts" / token / "markers.json"
    return markers, markers.with_name(markers.name + ".lkg")


def plan_journal(saved_dir: Path, token: str, player_iid: int, backup_dir: Path,
                 content: str) -> dict:
    """What staging content as the Journal's page store will do (plan_files)."""
    return plan_files(journal_paths(saved_dir, token, player_iid), backup_dir, content)


def plan_map_markers(saved_dir: Path, token: str, backup_dir: Path,
                     content: str = MAP_MARKERS_DOCUMENT) -> dict:
    """What staging an empty marker file for the account will do (plan_files): the Map's
    marker_remove row adds a marker and removes it, which rewrites the file."""
    return plan_files(map_marker_paths(saved_dir, token), backup_dir, content)


def plan_files(targets: tuple, backup_dir: Path, content: str) -> dict:
    """What staging content at targets[0] will do, before anything is touched: each target (the
    staged file first, then its recovery copy) and where whatever is there goes, the staged
    content's hash, the directories staging will create (deepest first), and the backup directory.
    JSON-serializable, for the run's marker. Its phase is `planned` (nothing touched yet, as far as
    the marker knows), then `moved` (the originals are aside, and the file may be written), then
    `staged` (the file is written), and finally `restored` (restore() has settled every target,
    each marked `restored` as it goes)."""
    created = []
    directory = targets[0].parent
    while not directory.exists():
        created.append(str(directory))
        directory = directory.parent
    return {"phase": "planned",
            "files": [{"path": str(target), "backup": str(Path(backup_dir) / target.name)}
                      for target in targets],
            "staged_sha256": _sha256(content.encode("ascii")),
            "created_dirs": created,
            "backup_dir": str(backup_dir)}


def stage(plan: dict, content: str, record) -> None:
    """Move aside whatever each target holds now (a move, not a check and then a move, so nothing
    that appears after planning is missed) and record(plan) as `moved`, with which targets had an
    original (record is the run's marker write); write content as the page file only if nothing
    has appeared there since; then record the plan `staged`. The recovery copy is only moved aside:
    with the page file present the store never reads it.
    Raises FileExistsError (nothing written) when a file appears at the page file's path after it
    was cleared, and StagingConflict when a backup already exists."""
    Path(plan["backup_dir"]).mkdir(parents=True, exist_ok=True)
    for entry in plan["files"]:
        if Path(entry["backup"]).exists():
            raise StagingConflict(f"{entry['backup']} already exists; refusing to overwrite it")
        try:
            os.replace(entry["path"], entry["backup"])
            entry["moved"] = True
        except FileNotFoundError:
            entry["moved"] = False  # nothing there to keep
    # Recorded before the page file can exist: only from here may restore take a file that is
    # byte for byte the staged content for the run's own.
    plan["phase"] = "moved"
    record(plan)
    journal = Path(plan["files"][0]["path"])
    journal.parent.mkdir(parents=True, exist_ok=True)
    with open(journal, "x", encoding="ascii", newline="\n") as document:
        document.write(content)
    plan["phase"] = "staged"
    record(plan)


def _is_staged_bytes(plan: dict, index: int, path: Path) -> bool:
    """The page file is byte for byte the staged content (removing it loses nothing of anyone's)."""
    return index == 0 and path.exists() and _sha256(path.read_bytes()) == plan["staged_sha256"]


def _may_be_staged_page(plan: dict, index: int, path: Path) -> bool:
    """The run may have written this page file and it is byte for byte what the run staged: the
    marker says the originals were aside (so the write could have happened) but not yet that it
    did. Before that (`planned`) the run has written nothing, whatever the bytes."""
    return plan.get("phase") == "moved" and _is_staged_bytes(plan, index, path)


def restore(plan: dict, record=lambda plan: None, own_session: bool = False) -> list:
    """Put every target back as the plan found it, from the plan alone: an original that was moved
    aside goes back over the run's own file, and a run's file with no original behind it is
    removed. A file the run cannot account for (it appeared at a target while an original waits
    in its backup) is never overwritten: StagingConflict is raised with both left in place. Then
    the directories staging created go, if empty, and the backup directory.

    own_session: the run's own play session has just ended and nothing else has run since (the
    run's teardown, or a cleanup that has just stopped the run's PIE), so a file at a target with
    no original behind it is the run's. Otherwise (a replay) such a file could have been written
    after the run by anyone, and is removed only when it is byte for byte the staged page; else
    it is left where it is, and the result says so.

    Each target settled is marked `restored` and record(plan) (the run's marker) is called at once,
    and the plan ends `restored`: a replay of the same plan skips what is done. A removal is
    recorded as intended (`removing`) before it happens, so even the run's own session never
    removes a file it may already have removed once. Returns what it did. Raises OSError when a
    file cannot be put back; the caller keeps the plan to retry."""
    if plan.get("phase") == "restored":
        return []
    staged = plan.get("phase") == "staged"
    actions = []
    conflicts = []
    for index, entry in enumerate(plan["files"]):
        if entry.get("restored"):
            continue
        path = Path(entry["path"])
        backup = Path(entry["backup"])
        if backup.exists():
            # An original waits: once staged, what is at the target is the run's (its page file or
            # what its PIE saved); before that, only a page file the run may have just written.
            if path.exists() and not (staged or _may_be_staged_page(plan, index, path)):
                conflicts.append(f"{path} (the original is {backup})")
                continue
            os.replace(backup, path)
            actions.append(f"put back {path.name}")
        elif entry.get("moved") is False and path.exists() and (
                staged or _may_be_staged_page(plan, index, path)):
            # Nothing was there before the run: what is there now is the run's. A moved original
            # whose backup is gone is already back, and is never taken for the run's.
            if not (_is_staged_bytes(plan, index, path) or
                    (own_session and not entry.get("removing"))):
                # This may be a file written since the run (or since an earlier restore removed
                # the run's): left where it is.
                actions.append(f"left {path} in place: it may not be the gallery's (delete it by "
                               "hand if it is the staged page file)")
            else:
                entry["removing"] = True
                record(plan)
                try:
                    path.unlink()
                except OSError:
                    # Not removed: it is still the run's, and a retry may remove it.
                    entry["removing"] = False
                    record(plan)
                    raise
                actions.append(f"removed the staged {path.name}")
        entry["restored"] = True
        record(plan)
    if conflicts:
        raise StagingConflict("a file the gallery did not write is in the way of a developer file "
                              "it moved aside; nothing was overwritten, resolve by hand: "
                              + "; ".join(conflicts))
    for directory in [*plan.get("created_dirs", ()), plan["backup_dir"]]:
        try:
            Path(directory).rmdir()
        except OSError:
            pass  # not empty (something else lives there) or already gone
    plan["phase"] = "restored"
    record(plan)
    return actions
