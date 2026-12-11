"""Identity and cache layout shared by player exports and world components."""

import hashlib
import os
import re
import shutil
import tempfile
from pathlib import Path

from tools.rendition import strict_json
from tools.rendition.cookless_export_cache_v1 import (
    _hash_paths, _load_export_cache, _output_stats, _write_export_cache,
)


SOURCE_CACHE_DIRECTORY = "dat-sources"
SOURCE_CACHE_KEY_FILE = "slot-key.txt"
SOURCE_CACHE_NAME_LENGTH = 32
EXPORT_CACHE_NAME = "export-cache-v1.json"
LOCAL_SOURCES_NAME = "sources.json"
_ITERATIONS = re.compile(r"([1-9][0-9]{0,9})-([1-9][0-9]{0,9})-(0|[1-9][0-9]{0,9})\Z")


def require_source_identity(value: object) -> str:
    match = _ITERATIONS.fullmatch(value) if isinstance(value, str) else None
    if not match or any(int(iteration) > 0xFFFF_FFFF for iteration in match.groups()):
        raise ValueError("world source identity must be portal-cell-language DAT iterations")
    return value


def require_slot_key(key: str) -> str:
    iterations, _, digest = key.rpartition("-")
    require_source_identity(iterations)
    strict_json.hex32(digest, "DAT input digest")
    return key


def file_stamps(paths) -> dict[str, dict[str, int | str]]:
    stamps = {}
    for path in paths:
        stat = path.stat()
        stamps[path.name] = {"bytes": stat.st_size, "mtime_ns": str(stat.st_mtime_ns)}
    return stamps


def refresh_slot_stamps(local_root: Path, dat: Path, names) -> bool:
    """Refresh timestamps only when the prepared base still has the same bytes. Setup holds its lock."""
    index = local_root / LOCAL_SOURCES_NAME
    _reject_redirect(index)
    state = strict_json.loads(index.read_bytes())
    matching = []
    for slot in state["slots"]:
        try:
            if dat.samefile(slot["dat"]):
                matching.append(slot)
        except FileNotFoundError:
            continue
    source = next((slot for slot in reversed(matching) if slot["overlay"] is None), None)
    if source is None:
        return False
    key = require_slot_key(source["key"])
    paths = [dat / name for name in names]
    recorded = source["dat_files"]
    current = file_stamps(paths)
    if recorded == current:
        return True
    if recorded.keys() != current.keys() or any(
            recorded[name]["bytes"] != stamp["bytes"] for name, stamp in current.items()):
        return False
    if _hash_paths(paths, root=dat) != key.rsplit("-", 1)[1] or file_stamps(paths) != current:
        return False
    for slot in matching:
        if slot["dat_files"] == recorded:
            slot["dat_files"] = current
    strict_json.publish(index, state, label="Local DAT sources")
    return True


def register_slot(local_root: Path, source: dict, *, make_default: bool) -> None:
    """Publish the lookup only after the source's Local activation committed."""
    index = local_root / LOCAL_SOURCES_NAME
    _reject_redirect(index)
    try:
        state = strict_json.loads(index.read_bytes())
    except FileNotFoundError:
        state = {"default": None, "slots": []}

    def same_location(entry):
        return (os.path.normcase(entry["dat"]) == os.path.normcase(source["dat"])
                and os.path.normcase(entry["overlay"] or "") == os.path.normcase(source["overlay"] or ""))

    state["slots"] = [entry for entry in state["slots"] if not same_location(entry)] + [source]
    if make_default or state["default"] is None:
        state["default"] = source["key"]
    strict_json.publish(index, state, label="Local DAT sources")


def _reject_redirect(path: Path) -> None:
    if path.is_symlink() or getattr(path, "is_junction", lambda: False)():
        raise ValueError(f"DAT source cache contains a redirected path: {path}")


def _copy_regular_children(directory, names):
    for name in names:
        _reject_redirect(Path(directory) / name)
    return ()


def _link_or_copy(source, destination):
    try:
        os.link(source, destination)
    except OSError:
        shutil.copy2(source, destination)


def _relocate_entries(entries, source: Path, staged: Path, target: Path) -> None:
    for entry in entries.values():
        if not isinstance(entry, dict) or not isinstance(entry.get("outputs"), list):
            continue
        for output in entry["outputs"]:
            if not isinstance(output, dict) or not isinstance(output.get("path"), str):
                continue
            path = Path(output["path"])
            if not path.is_relative_to(source):
                continue
            relative = path.relative_to(source)
            if not relative.parts or ".." in relative.parts:
                continue
            copied = staged / relative
            if _output_stats((copied,)) == [{**output, "path": str(copied)}]:
                output["path"] = str(target / relative)


def _cache_slot_name(key: str) -> str:
    # Hash the full logical key, including the DAT iterations. Keep Windows export
    # paths short while checking the full key before opening an existing slot.
    return hashlib.sha256(key.encode("ascii")).hexdigest()[:SOURCE_CACHE_NAME_LENGTH]


def _check_cache_slot(target: Path, key: str) -> None:
    marker = target / SOURCE_CACHE_KEY_FILE
    _reject_redirect(target)
    _reject_redirect(marker)
    expected = f"{key}\n".encode("ascii")
    try:
        with marker.open("rb") as stream:
            recorded = stream.read(len(expected) + 1)
    except OSError as error:
        raise ValueError(f"cannot read the full DAT source key for cache slot {target}: {error}") from error
    if recorded != expected:
        raise ValueError(f"DAT source cache slot {target} belongs to a different source")


def prepare_cache(cache: Path, key: str, *, adopt_legacy: bool, create: bool = True) -> Path:
    """Open or create a compact cache slot bound to the full logical source key."""
    key = require_slot_key(key)
    slots = cache / SOURCE_CACHE_DIRECTORY
    target = slots / _cache_slot_name(key)
    _reject_redirect(slots)
    _reject_redirect(target)
    if target.exists():
        _check_cache_slot(target, key)
        return target
    if not create:
        return target

    slots.mkdir(parents=True, exist_ok=True)
    entries = _load_export_cache(cache / EXPORT_CACHE_NAME) if adopt_legacy and not any(slots.iterdir()) else {}
    with tempfile.TemporaryDirectory(prefix="slot-", dir=cache) as temporary:
        staged = Path(temporary) / "source"
        staged.mkdir()
        (staged / SOURCE_CACHE_KEY_FILE).write_bytes(f"{key}\n".encode("ascii"))
        if entries:
            for name in ("AcAssets", "export-source"):
                source = cache / name
                _reject_redirect(source)
                if source.is_dir():
                    shutil.copytree(source, staged / name, copy_function=_link_or_copy,
                                    ignore=_copy_regular_children)
            _relocate_entries(entries, cache, staged, target)
            _write_export_cache(staged / EXPORT_CACHE_NAME, entries)
        try:
            staged.rename(target)
        except OSError:
            if not target.is_dir():
                raise
            _check_cache_slot(target, key)
    return target
