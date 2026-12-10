"""Identity and cache layout shared by player exports and world components."""

import os
import re
import shutil
import tempfile
from pathlib import Path

from tools.rendition import strict_json
from tools.rendition.cookless_export_cache_v1 import (
    _load_export_cache, _output_stats, _write_export_cache,
)


SOURCE_CACHE_DIRECTORY = "dat-sources"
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


def prepare_cache(cache: Path, key: str, *, adopt_legacy: bool) -> Path:
    """Seed the first keyed cache atomically. Export still verifies every seeded step."""
    slots = cache / SOURCE_CACHE_DIRECTORY
    target = slots / require_slot_key(key)
    _reject_redirect(slots)
    _reject_redirect(target)
    if target.exists() or not adopt_legacy or (slots.is_dir() and any(slots.iterdir())):
        return target

    entries = _load_export_cache(cache / EXPORT_CACHE_NAME)
    if not entries:
        return target

    slots.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="adopt-", dir=cache) as temporary:
        staged = Path(temporary) / "source"
        staged.mkdir()
        for name in ("AcAssets", "export-source"):
            source = cache / name
            _reject_redirect(source)
            if source.is_dir():
                shutil.copytree(source, staged / name, copy_function=_link_or_copy,
                                ignore=_copy_regular_children)
        _relocate_entries(entries, cache, staged, target)
        _write_export_cache(staged / EXPORT_CACHE_NAME, entries)
        staged.rename(target)
    return target
