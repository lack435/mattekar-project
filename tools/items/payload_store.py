"""The Remastered item payloads' pins (ADR 0052).

ue/SourceArt/Mattekar/Items/manifest.json (tracked) pins every released payload file -- <slug>/mesh.json, its
maps and the budget LOD's lod1/ maps, each with its baked .dds and the level's textures.json (#4394) -- by SHA-256
and size; the files themselves are gitignored and live in the art-lab LFS store under release/items/, where
tools/items/fetch_payloads.py fetches them by that identity.

`pipeline payload` drops a rewritten payload's pins (unpin) and `pipeline release <art-lab checkout>` bakes the maps
of every registered payload that has no pins (or none for its bake), pins it and copies it into art-lab (release).
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import re
import shutil
import sys

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
from manifest_io import write_json_atomic  # noqa: E402
sys.path.insert(0, str(REPO))
from tools import payload_textures as textures  # noqa: E402

ITEMS = REPO / "ue" / "SourceArt" / "Mattekar" / "Items"
RELEASE = Path("release") / "items"
# The maps of each level (the payload directory and its budget LOD's lod1/), baked to <map>.dds beside each PNG; an
# optional mail.png (the shared mail mask, ADR 0056) ships when the level has one, and ao.png, the level's baked
# occlusion (tools/payload_ao.py, #8962).
MAPS = ("base-color.png", "normal.png", "roughness.png", "metallic.png", "regions-skin-cloth-metal.png", "mail.png", "ao.png")
LEVELS = ("", "lod1/")
# The released files of each registered directory: what AcBridge.Build.cs stages from it (a game build only the .dds
# of a baked map), with textures.json, which pins each level's PNG/DDS pairs.
FILES = ("mesh.json", "palette.json") + tuple(level + name for level in LEVELS
                               for name in MAPS + tuple(textures.dds_name(png) for png in MAPS) + (textures.MANIFEST,))
SLUG = re.compile(r"\A[a-z0-9]+(?:-[a-z0-9]+)*\Z")


class StoreError(RuntimeError):
    """An unreadable manifest or registrations, or a payload that cannot be released."""


def _file_ok(name) -> bool:
    if not isinstance(name, str) or "/" not in name:
        return False
    slug, rest = name.split("/", 1)
    return len(slug) <= 64 and bool(SLUG.match(slug)) and rest in FILES


def _slug(entry: dict) -> str:
    return entry["file"].split("/", 1)[0]


def load_manifest(items: Path = ITEMS) -> list[dict]:
    """The pinned payload files ({"file": "<slug>/<name>", "sha256", "size"}); none before the first release."""
    path = items / "manifest.json"
    if not path.exists():
        return []
    try:
        record = json.loads(path.read_text(encoding="utf-8"))
        if record["version"] != 1:
            raise ValueError("version")
        files = record["files"]
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise StoreError(f"unreadable payload manifest ({type(error).__name__})") from None
    entries = []
    for entry in files:
        name, digest, size = entry.get("file"), entry.get("sha256"), entry.get("size")
        if (not _file_ok(name) or not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest)
                or type(size) is not int or size <= 0):
            raise StoreError(f"invalid manifest entry: {name!r}")
        entries.append({"file": name, "sha256": digest, "size": size})
    return entries


def _write_manifest(entries: list[dict], items: Path) -> None:
    write_json_atomic(items / "manifest.json", {"version": 1, "files": sorted(entries, key=lambda e: e["file"])},
                      indent=1, encoding="utf-8", newline="\n", trailing_newline=True)


def registered(items: Path = ITEMS) -> set[str]:
    """Every payload directory registrations.json names (aliases name their base's), with each material payload a
    row lists (#4293) and each weenie variant's."""
    path = items / "registrations.json"
    if not path.exists():
        return set()
    try:
        rows = json.loads(path.read_text(encoding="utf-8"))["items"]
        directories = {row["directory"] for row in rows}
        directories |= {material["directory"] for row in rows for material in row.get("materials", [])}
        directories |= {entry["directory"] for row in rows for entry in row.get("weenies", []) if "directory" in entry}
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        raise StoreError(f"unreadable item registrations ({type(error).__name__})") from None
    # The slug grammar AcBridge.Build.cs enforces; release joins these into paths.
    invalid = [directory for directory in directories
               if not isinstance(directory, str) or len(directory) > 64 or not SLUG.match(directory)]
    if invalid:
        raise StoreError(f"invalid registered payload directory: {invalid[0]!r}")
    return directories


def unreleased(items: Path, entries: list[dict]) -> list[str]:
    """Registered payload directories with no pins (written here and not released yet), or released before their
    maps were baked (no pinned textures.json)."""
    baked = {_slug(entry) for entry in entries if entry["file"].endswith("/" + textures.MANIFEST)}
    return sorted(registered(items) - baked)


def _levels(items: Path, slug: str) -> list[Path]:
    """The payload's map directories: its own and, for a two-LOD payload, lod1/."""
    return [items / slug / level for level in LEVELS if (items / slug / level / MAPS[0]).is_file()]


def _older_bake(items: Path, slug: str) -> bool:
    """Whether a released payload's local textures.json is from an older bake format, which check() refuses (a -1
    bake converted the data maps): release bakes and pins it again. A payload not fetched here is left alone."""
    for level in _levels(items, slug):
        try:
            record = json.loads((level / textures.MANIFEST).read_text(encoding="ascii"))
        except FileNotFoundError:
            continue
        except (OSError, ValueError):
            return True
        if not isinstance(record, dict) or record.get("format") != textures.FORMAT:
            return True
    return False


def unpin(slug: str, items: Path = ITEMS) -> None:
    """Forget a rewritten payload's pins, so a fetch leaves the new files alone and release pins them."""
    entries = load_manifest(items)
    kept = [entry for entry in entries if _slug(entry) != slug]
    if len(kept) != len(entries):
        _write_manifest(kept, items)


def release(artlab: Path, items: Path = ITEMS, bake=textures.bake_many) -> list[str]:
    """Bake the maps of every registered payload that has no pins yet (or was released unbaked, or with an older bake),
    pin it, copy it into
    the art-lab checkout's release/items/, and drop the pins of directories no longer registered. Returns the
    directories released."""
    if not (artlab / ".git").exists() or not (artlab / "release").is_dir():
        raise StoreError(f"{artlab} is not an art-lab checkout (no release/ folder)")
    directories = registered(items)
    entries = [entry for entry in load_manifest(items) if _slug(entry) in directories]
    pending = sorted(set(unreleased(items, entries)) |
                     {slug for slug in {_slug(entry) for entry in entries} if _older_bake(items, slug)})
    missing = [slug for slug in pending if not (items / slug / "mesh.json").is_file()]
    if missing:
        raise StoreError(f"registered but no mesh.json to release: {', '.join(missing)}")
    # A payload released before its bake (or with an older one) re-releases from the pinned files: fetched, not
    # edited since.
    for entry in entries:
        path = items / entry["file"]
        if _slug(entry) in pending and (not path.is_file() or path.stat().st_size != entry["size"]
                                        or hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]):
            raise StoreError(f"{entry['file']} differs from its pin; fetch the payloads first")
    # One editor start bakes every level that is not baked, or was edited after its bake.
    unbaked = []
    for slug in pending:
        for level in _levels(items, slug):
            try:
                textures.check(level, required=True)
            except ValueError:
                unbaked.append(level)
    if unbaked:
        try:
            bake(unbaked)
        except (ValueError, RuntimeError) as error:
            raise StoreError(str(error)) from None
    entries = [entry for entry in entries if _slug(entry) not in pending]
    for slug in pending:
        for name in FILES:
            source = items / slug / name
            if not source.is_file():
                continue
            data = source.read_bytes()
            target = artlab / RELEASE / slug / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
            entries.append({"file": f"{slug}/{name}", "sha256": hashlib.sha256(data).hexdigest(), "size": len(data)})
    _write_manifest(entries, items)
    return pending
