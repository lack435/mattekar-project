"""Identity and cache layout shared by player exports and world components."""

import contextlib
import hashlib
import os
import re
import secrets
import shutil
import stat
import tempfile
import time
from pathlib import Path

from tools.rendition import shared_archives_v1 as shared_archives
from tools.rendition import strict_json
from tools.rendition.activation_v1 import (
    ACTIVE_NAME, EDITOR_SOURCES_NAME, LOCK_NAME, ActivationError, _load_pointer, exclusive_install_lock,
    remove_name, remove_tree, resolve_local_root,
)
from tools.rendition.cookless_export_cache_v1 import (
    INPUT_HASH_CACHE_NAME, _hash_paths, _load_export_cache, _output_stats, _write_export_cache,
)


SOURCE_CACHE_DIRECTORY = "dat-sources"
DAT_OBSERVATIONS_DIRECTORY = "dat-observations"
SLOT_LOCKS_DIRECTORY = "slot-locks"
# A slot's lock in the temporary folder, where the cache's own lock folder cannot be used.
_FALLBACK_LOCK_PREFIX = "mattekar-slot-lock-"
# Shorter than SOURCE_CACHE_DIRECTORY, so an alternate fits the wizard's install path budget
# (wizard/InstallPathLimit.cs).
_ALTERNATE_CACHE_PREFIX = "dat-src-"
SOURCE_CACHE_KEY_FILE = "slot-key.txt"
SOURCE_CACHE_NAME_LENGTH = 32
# A slot that cannot be read and cannot be moved aside (a file still held open) is skipped for the
# next of these alternates, so Setup rebuilds the cache instead of failing (#8985).
SOURCE_CACHE_ALTERNATE_SLOTS = 2
# A set-aside slot keeps a name no longer than a slot's, so InstallPathLimit's bound still holds.
_SET_ASIDE_PREFIX = "unusable-"
EXPORT_CACHE_NAME = "export-cache-v1.json"
LOCAL_SOURCES_NAME = "sources.json"
SOURCES_LOCK_NAME = "sources.lock"
# How long a further folder waits for the default one that is prepared beside it, whose records it shares.
DEFAULT_FOLDER_WAIT_SECONDS = 30 * 60
# What the cache folder held itself before each DAT source had a slot of its own (#7670). The export
# cache comes first: without it no slot adopts what is left of the rest.
_PRE_SLOT_CACHE_NAMES = (EXPORT_CACHE_NAME, INPUT_HASH_CACHE_NAME, "AcAssets", "export-source", "local-work",
                         "scoped-base")
DAT_OVERLAY_MARKER = "last-server"
DAT_OVERLAY_HEADER = b"MKDO\x01\x00\x00\x00"


def dat_overlay_inputs(folder: Path, required_dats):
    """Yield overlay patch files under ``folder`` that carry records beyond the empty header."""
    for name in required_dats:
        path = folder / Path(name).with_suffix(".ovl")
        try:
            with path.open("rb") as stream:
                prefix = stream.read(len(DAT_OVERLAY_HEADER) + 1)
        except FileNotFoundError:
            continue
        if prefix and prefix != DAT_OVERLAY_HEADER:
            yield path


def resolve_dat_overlay(root: Path) -> Path | None:
    """Select the last played server's overlay, which may receive records during export."""
    try:
        key = (Path(root) / DAT_OVERLAY_MARKER).read_text(encoding="ascii").strip()
    except (OSError, UnicodeDecodeError):
        return None
    if not key or key.strip(".") == "" or any(char in key for char in "/\\:"):
        return None
    folder = Path(root) / key
    return folder if folder.is_dir() else None
_DAT_OBSERVATION_SCHEMA = 2
_DAT_OBSERVATION_MAX_BYTES = 64 * 1024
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
        status = path.stat()
        stamps[path.name] = {"bytes": status.st_size, "mtime_ns": str(status.st_mtime_ns)}
    return stamps


def observation_stamps(paths) -> dict[str, dict[str, int | str]] | None:
    """Size, mtime_ns, and OS file identity (dev, ino) for DAT observation caching.

    Returns None when file identity cannot be confirmed (e.g. a filesystem reporting 0 for dev
    or ino), so callers fail closed and hash the files directly."""
    stamps = {}
    for path in paths:
        status = path.stat()
        if not status.st_dev or not status.st_ino:
            return None
        stamps[path.name] = {
            "bytes": status.st_size,
            "mtime_ns": str(status.st_mtime_ns),
            "dev": status.st_dev,
            "ino": status.st_ino,
        }
    return stamps


def _valid_observation_stamps(mapping: object) -> bool:
    if not isinstance(mapping, dict):
        return False
    for name, stamp in mapping.items():
        if (not isinstance(name, str) or not isinstance(stamp, dict)
                or set(stamp) != {"bytes", "mtime_ns", "dev", "ino"}
                or not isinstance(stamp["bytes"], int) or isinstance(stamp["bytes"], bool)
                or stamp["bytes"] < 0
                or not isinstance(stamp["mtime_ns"], str)
                or not isinstance(stamp["dev"], int) or isinstance(stamp["dev"], bool)
                or stamp["dev"] <= 0
                or not isinstance(stamp["ino"], int) or isinstance(stamp["ino"], bool)
                or stamp["ino"] <= 0):
            return False
    return True


@contextlib.contextmanager
def _file_lock(lock_path: Path, *, timeout: float = 30.0):
    """Cross-process exclusive byte-0 lock on ``lock_path``. An empty file gets its byte only once
    locked (Windows locks past the end too): writing it first fails while another caller holds it
    (#10239), as an older version still does until the file has one."""
    lock_path.parent.mkdir(parents=True, exist_ok=True)
    _reject_redirect(lock_path)
    stream = lock_path.open("a+b")
    locked = False
    try:
        deadline = time.monotonic() + timeout
        delay = 0.01
        while True:
            stream.seek(0)
            try:
                if os.name == "nt":
                    import msvcrt
                    msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
                locked = True
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise OSError(f"timed out waiting for {lock_path}")
                time.sleep(delay)
                delay = min(delay * 1.5, 0.2)
        if os.name == "nt" and os.fstat(stream.fileno()).st_size == 0:
            stream.write(b"\0")
            stream.flush()
        yield
    finally:
        try:
            if locked:
                stream.seek(0)
                if os.name == "nt":
                    import msvcrt
                    msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(stream.fileno(), fcntl.LOCK_UN)
        finally:
            stream.close()


@contextlib.contextmanager
def _sources_lock(local_root: Path, *, timeout: float = 30.0):
    """Serialize concurrent read-modify-write updates to ``sources.json`` across parallel DAT
    folder passes. Fails cleanly if the lock path is a redirect or held past ``timeout``."""
    with _file_lock(local_root / SOURCES_LOCK_NAME, timeout=timeout):
        yield


@contextlib.contextmanager
def slot_work_lock(shared_cache: Path, key: str, *, timeout: float = 1800.0):
    """Serialize concurrent processor passes that resolve to the same DAT source slot key.

    Lives in ``<cache>/slot-locks/<slot-hash>.lock`` outside ``dat-sources/`` so it never blocks
    legacy cache adoption or ``set_aside`` on an unwritable slot directory."""
    slot_name = _cache_slot_name(require_slot_key(key))
    lock_dir = shared_cache / SLOT_LOCKS_DIRECTORY
    try:
        if _reject_redirect(lock_dir):
            require_writable_directory(lock_dir)
        else:
            lock_dir.mkdir(parents=True, exist_ok=True)
        lock_path = lock_dir / f"{slot_name}.lock"
    except OSError:
        set_aside(lock_dir)
        try:
            lock_dir.mkdir(parents=True, exist_ok=True)
            lock_path = lock_dir / f"{slot_name}.lock"
        except OSError:
            lock_path = Path(tempfile.gettempdir()) / f"{_FALLBACK_LOCK_PREFIX}{slot_name}.lock"
    with _file_lock(lock_path, timeout=timeout):
        yield


def remove_pre_slot_cache(shared_cache: Path, key: str) -> None:
    """Delete the export cache from before each DAT source had its own slot, up to 4.6 GB of which
    nothing reads a byte once a slot exists (#10448).

    The caller has prepared source ``key`` and holds its slot lock. While another process prepares a
    source, or for a file in use, the rest stays for the next time."""
    names = [name for name in _PRE_SLOT_CACHE_NAMES if os.path.lexists(shared_cache / name)]
    if not names:
        return
    started = time.monotonic()
    own_lock = f"{_cache_slot_name(require_slot_key(key))}.lock"
    try:
        with contextlib.ExitStack() as others:
            for lock_path in (*(shared_cache / SLOT_LOCKS_DIRECTORY).glob("*.lock"),
                              *Path(tempfile.gettempdir()).glob(f"{_FALLBACK_LOCK_PREFIX}*.lock")):
                if lock_path.name.removeprefix(_FALLBACK_LOCK_PREFIX) != own_lock:
                    others.enter_context(_file_lock(lock_path, timeout=0))
            for name in names:
                path = shared_cache / name
                if _reject_redirect(path) and path.is_dir():
                    remove_tree(path)
                else:
                    remove_name(path)
        print(f"[cookless] removed the old export cache in {time.monotonic() - started:.1f}s", flush=True)
    except (OSError, ValueError) as error:
        print(f"[cookless] the rest of the old export cache stays for now ({error})", flush=True)


def _dat_observation_path(shared_cache: Path, dat: str, overlay: str | None) -> Path:
    key = f"{os.path.normcase(os.path.abspath(dat))}\0{os.path.normcase(os.path.abspath(overlay)) if overlay else ''}"
    digest = hashlib.sha256(key.encode("utf-8")).hexdigest()[:24]
    return shared_cache / DAT_OBSERVATIONS_DIRECTORY / f"{digest}.json"


def load_dat_observation(shared_cache: Path, dat: str, overlay: str | None, stamps: dict) -> dict | None:
    """Return a cached DAT observation (iterations, digest, and the datpipe whose check-setup-dats passed)
    when every DAT and overlay file matches its recorded size, mtime_ns, and OS file identity
    (dev, ino). Rejects hits if file identity cannot be confirmed."""
    if (not isinstance(stamps, dict) or not stamps.get("dat_files")
            or not _valid_observation_stamps(stamps.get("dat_files"))
            or not _valid_observation_stamps(stamps.get("overlay_files"))):
        return None
    try:
        directory = shared_cache / DAT_OBSERVATIONS_DIRECTORY
        if _reject_redirect(directory) is False:
            return None
        path = _dat_observation_path(shared_cache, dat, overlay)
        if not _reject_redirect(path):
            return None
        with path.open("rb") as handle:
            data = handle.read(_DAT_OBSERVATION_MAX_BYTES + 1)
        if len(data) > _DAT_OBSERVATION_MAX_BYTES:
            return None
        model = strict_json.loads(data)
        if (not isinstance(model, dict)
                or model.get("schema") != _DAT_OBSERVATION_SCHEMA
                or model.get("dat_files") != stamps["dat_files"]
                or model.get("overlay_files") != stamps["overlay_files"]):
            return None
        iterations = require_source_identity(model.get("iterations"))
        digest = model.get("digest")
        if not isinstance(digest, str):
            return None
        strict_json.hex32(digest, "DAT input digest")
        result = {"iterations": iterations, "digest": digest}
        # check_dats_missing = 0 in an older file may be a check that failed, so it is not read (#10315).
        if isinstance(model.get("check_dats_passed"), str):
            result["check_dats_passed"] = model["check_dats_passed"]
        return result
    except (OSError, ValueError, KeyError):
        return None


def save_dat_observation(shared_cache: Path, dat: str, overlay: str | None, stamps: dict, *,
                         iterations: str, digest: str,
                         check_dats_passed: str | None = None) -> None:
    """Persist one folder's DAT observation atomically (best-effort; never fails Setup)."""
    if (not isinstance(stamps, dict) or not stamps.get("dat_files")
            or not _valid_observation_stamps(stamps.get("dat_files"))
            or not _valid_observation_stamps(stamps.get("overlay_files"))):
        return
    try:
        directory = shared_cache / DAT_OBSERVATIONS_DIRECTORY
        if not _reject_redirect(directory):
            directory.mkdir(parents=True, exist_ok=True)
        path = _dat_observation_path(shared_cache, dat, overlay)
        _reject_redirect(path)
        model = {
            "schema": _DAT_OBSERVATION_SCHEMA,
            "dat_files": stamps["dat_files"],
            "overlay_files": stamps["overlay_files"],
            "iterations": iterations,
            "digest": digest,
        }
        if check_dats_passed is not None:
            model["check_dats_passed"] = check_dats_passed
        strict_json.publish(path, model, label="DAT observation cache")
    except (OSError, ValueError):
        pass


def refresh_slot_stamps(local_root: Path, dat: Path, names) -> bool:
    """Refresh timestamps only when the prepared base still has the same bytes. Setup holds its lock."""
    with _sources_lock(local_root):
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
        if not _shared_bases_usable(local_root / key):
            return False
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


def register_slot(local_root: Path, source: dict, *, make_default: bool,
                  index_name: str = LOCAL_SOURCES_NAME) -> None:
    """Publish the lookup only after the source's Local activation committed. The editor's index
    (EDITOR_SOURCES_NAME) never has a default."""
    with _sources_lock(local_root):
        index = local_root / index_name
        _reject_redirect(index)
        try:
            state = strict_json.loads(index.read_bytes())
        except FileNotFoundError:
            state = {"default": None, "slots": []}

        def same_location(entry):
            return (os.path.normcase(entry["dat"]) == os.path.normcase(source["dat"])
                    and os.path.normcase(entry["overlay"] or "") == os.path.normcase(source["overlay"] or ""))

        state["slots"] = [entry for entry in state["slots"] if not same_location(entry)] + [source]
        if index_name == EDITOR_SOURCES_NAME:
            state["default"] = None
        elif make_default or state["default"] is None:
            state["default"] = source["key"]
        strict_json.publish(index, state, label="Local DAT sources")


def active_set_root(slot_root: Path) -> Path:
    """The folder of a slot's active Local set. Its artifacts are not checked."""
    root = resolve_local_root(slot_root)
    pointer, _record = _load_pointer(root, root / ACTIVE_NAME, validate_artifacts=False)
    return root / pointer.value["set_relative_path"]


def _shared_bases_usable(slot_root: Path) -> bool:
    """False when an archive of the slot's active set shares records with one that is missing or damaged."""
    if not (slot_root / ACTIVE_NAME).is_file():
        return True  # whether a slot is there at all is not decided here
    try:
        return shared_archives.bases_usable(active_set_root(slot_root) / "AcAssets")
    except (OSError, ValueError, ActivationError):
        return False


def default_slot_key(local_root: Path, dat: str | None = None) -> str | None:
    """The default DAT folder's slot once it is complete; with `dat`, only if that is its folder."""
    try:
        state = strict_json.loads((local_root / LOCAL_SOURCES_NAME).read_bytes())
        key = require_slot_key(state["default"])
        folders = {os.path.normcase(os.path.abspath(slot["dat"])) for slot in state["slots"] if slot["key"] == key}
    except (OSError, ValueError, KeyError, TypeError):
        return None
    return key if dat is None or os.path.normcase(os.path.abspath(dat)) in folders else None


def _default_loose_root(local_root: Path, source: dict, shared_cache: Path, beside: str | None,
                        previous_local: Path | None) -> Path | None:
    """The archives of the default DAT folder in this version's Local content, or None when there are none that
    `source` can share. `beside` is that folder when another pass prepares it now: then this waits for it. In the
    background a further folder can come before the default one: then the version before has its archives."""
    def sizes(folder):
        return [os.path.getsize(os.path.join(folder, name)) for name in sorted(source["dat_files"])]

    if beside is not None and sizes(beside) == sizes(source["dat"]):
        beside = None  # perhaps the same bytes: that pass would wait for this one's slot
    deadline = time.monotonic() + DEFAULT_FOLDER_WAIT_SECONDS
    while (key := default_slot_key(local_root, beside)) is None and beside is not None:
        if time.monotonic() > deadline:
            break
        time.sleep(0.2)
    if key is None and previous_local is not None:
        local_root, beside = previous_local, None
        key = default_slot_key(local_root)
    if key is None or key == source["key"]:
        return None
    if beside is not None:
        # In a repair it was complete before, and its pass may still be replacing it.
        with slot_work_lock(shared_cache, key):
            pass
    return active_set_root(local_root / key) / "AcAssets"


def share_records(local_root: Path, source: dict, shared_cache: Path, source_cache: Path,
                  may_share: bool, *, beside: str | None = None, previous_local: Path | None = None,
                  verify: bool = False) -> None:
    """Keep only the records of a further folder that the default folder's archives lack (#10448). Optional: a
    folder that cannot share stays complete by itself."""
    started = time.monotonic()
    cache_path, loose_root = source_cache / EXPORT_CACHE_NAME, source_cache / "AcAssets"
    entries = _load_export_cache(cache_path)
    try:
        default_root = (_default_loose_root(local_root, source, shared_cache, beside, previous_local)
                        if may_share else None)
        if default_root is not None:
            waited = time.monotonic() - started
            count = shared_archives.share_outputs(
                entries, loose_root, default_root, lambda: _write_export_cache(cache_path, entries), verify=verify)
            print(f"[cookless] shared {count} archive(s) with the default folder: "
                  f"{time.monotonic() - started - waited:.1f}s, after waiting {waited:.1f}s", flush=True)
    except (OSError, ValueError, KeyError, ActivationError) as error:
        print(f"[cookless] sharing with the default folder stopped: {type(error).__name__}: {error}", flush=True)
    shared_archives.remove_unused(entries, loose_root)


def register_held_slot(local_root: Path, source: dict, *, make_default: bool) -> bool:
    """Name another DAT folder for a slot a running game holds open. Only for a slot the index names already: it
    is complete, and its key says that both folders have the same bytes. False when it is not."""
    index = local_root / LOCAL_SOURCES_NAME
    _reject_redirect(index)
    try:
        slots = strict_json.loads(index.read_bytes())["slots"]
    except FileNotFoundError:
        return False
    if source["key"] not in [slot["key"] for slot in slots]:
        return False
    register_slot(local_root, source, make_default=make_default)
    return True


def remove_superseded_slots(local_root: Path, shared_cache: Path) -> list[str]:
    """Delete the Local slots and export caches whose key no index names any more, and return their names:
    a server's slot after its next patches were prepared, or one an interrupted run left. An index names a
    slot only once it is complete, and names every server and DAT folder in use. Setup holds its lock, so
    none is being made. The versions of one install share the caches, so a cache stays while any version
    names it. A slot a game still has open, or a file in use, stays for the next time."""
    removed = []
    with _sources_lock(local_root):
        named = _named_slot_keys(local_root)
        if not named:
            return removed
        for slot in list(local_root.iterdir()):
            try:
                if require_slot_key(slot.name) in named or not _reject_redirect(slot):
                    continue
                # Empty it under its lock, the pointer first: a game that still chose it either finds the
                # lock taken or no content, and uses another slot.
                with exclusive_install_lock(slot) as root:
                    for entry in sorted(root.iterdir(), key=lambda path: path.is_dir()):
                        if entry.name == LOCK_NAME:
                            continue
                        if _reject_redirect(entry) and entry.is_dir():
                            remove_tree(entry)
                        else:
                            remove_name(entry)
                remove_tree(slot)
                removed.append(slot.name)
            except (OSError, ValueError, ActivationError) as error:
                if not isinstance(error, ValueError):
                    print(f"[cookless] {slot} stays for now ({error})", flush=True)
        for other in (shared_cache.parent / "versions").glob("*/game/Mattekar/Content/Mattekar/Rendition/Local"):
            named |= _named_slot_keys(other)
        for folder in (SOURCE_CACHE_DIRECTORY,
                       *(f"{_ALTERNATE_CACHE_PREFIX}{index}" for index in range(1, SOURCE_CACHE_ALTERNATE_SLOTS + 1))):
            try:
                caches = list((shared_cache / folder).iterdir()) if _reject_redirect(shared_cache / folder) else []
            except (OSError, ValueError):
                continue
            for cache in caches:
                try:
                    if not _reject_redirect(cache) or not _reject_redirect(cache / SOURCE_CACHE_KEY_FILE):
                        continue
                    key = require_slot_key((cache / SOURCE_CACHE_KEY_FILE).read_text(encoding="ascii").strip())
                    if key in named:
                        continue
                    # A processor holds this lock while it works in the cache. Renamed first, so a
                    # half-deleted cache is never opened again; sweep_set_aside deletes the rest.
                    with slot_work_lock(shared_cache, key, timeout=0):
                        if set_aside(cache):
                            removed.append(cache.name)
                except (OSError, ValueError):
                    continue
    return removed


def _named_slot_keys(local_root: Path) -> set[str]:
    """Every slot key the indexes of a Local root name. An unreadable index is a ValueError or an OSError."""
    named = set()
    for index_name in (LOCAL_SOURCES_NAME, EDITOR_SOURCES_NAME):
        index = local_root / index_name
        if _reject_redirect(index):
            named.update(require_slot_key(slot["key"]) for slot in strict_json.loads(index.read_bytes())["slots"])
    return named


def _reject_redirect(path: Path) -> bool:
    """Whether ``path`` exists; a redirect is a ValueError and an unreadable path an OSError."""
    # lstat, not Path.is_junction (3.12+; #8692): any reparse point is a redirect.
    try:
        status = os.lstat(path)
    except (FileNotFoundError, NotADirectoryError):
        return False
    if stat.S_ISLNK(status.st_mode) or getattr(status, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"DAT source cache contains a redirected path: {path}")
    return True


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


def _cache_slot_names(key: str):
    yield _cache_slot_name(key)
    for index in range(1, SOURCE_CACHE_ALTERNATE_SLOTS + 1):
        yield hashlib.sha256(f"{key}\n{index}".encode("ascii")).hexdigest()[:SOURCE_CACHE_NAME_LENGTH]


def _check_cache_slot(target: Path, key: str) -> None:
    """An unreadable slot is an OSError; a redirect or another source's slot a ValueError."""
    marker = target / SOURCE_CACHE_KEY_FILE
    _reject_redirect(target)
    _reject_redirect(marker)
    expected = f"{key}\n".encode("ascii")
    with marker.open("rb") as stream:
        recorded = stream.read(len(expected) + 1)
    if recorded != expected:
        raise ValueError(f"DAT source cache slot {target} belongs to a different source")
    # A readable key does not make the slot usable: an elevated run can leave the folders an export
    # writes into unwritable to this account (#9055). Probe them so prepare_cache rebuilds the slot.
    for name in ("", "AcAssets", "export-source", "local-work"):
        directory = target / name if name else target
        if _reject_redirect(directory):
            require_writable_directory(directory)
    cache_file = target / EXPORT_CACHE_NAME
    if _reject_redirect(cache_file):
        for attempt in range(3):
            try:
                os.close(os.open(cache_file, os.O_RDWR | getattr(os, "O_BINARY", 0)))
                break
            except PermissionError:
                # A scanner holding the file a moment is not a reason to rebuild the slot.
                if attempt == 2:
                    raise
                time.sleep(0.2)


def require_writable_directory(directory: Path) -> None:
    """OSError unless this account can create and remove a file in directory. One attempt: on Windows
    tempfile.mkstemp retries a denied folder thousands of times."""
    probe = Path(directory) / f".write-probe-{secrets.token_hex(8)}"
    os.close(os.open(probe, os.O_CREAT | os.O_EXCL | os.O_WRONLY))
    os.unlink(probe)


def new_unique_directory(parent: Path, prefix: str) -> Path:
    """A new folder named prefix plus a random suffix under parent, in one attempt (tempfile.mkdtemp
    retries a denied folder thousands of times on Windows)."""
    directory = Path(parent) / f"{prefix}{secrets.token_hex(8)}"
    directory.mkdir()
    return directory


def sweep_set_aside(directory: Path) -> None:
    """Retry deleting what set_aside moved out of the way in directory; whatever is still held stays
    for the next run."""
    try:
        leftovers = list(directory.glob(f"{_SET_ASIDE_PREFIX}*"))
    except OSError:
        return
    for leftover in leftovers:
        shutil.rmtree(leftover, ignore_errors=True)


def sweep_interrupted_exports(source_cache: Path) -> None:
    """Delete the half-written files an ended run left beside the exports: datpipe writes each output under a
    name of its own first, up to 1.4 GB, and no later run reuses it. The caller holds the slot's work lock."""
    exports = source_cache / "AcAssets"
    with contextlib.suppress(OSError, ValueError):
        if _reject_redirect(exports):
            for leftover in list(exports.glob("*.tmp")):
                with contextlib.suppress(OSError):
                    leftover.unlink()


def set_aside(target: Path) -> bool:
    """Move a cache entry this account cannot use out of the way (#8985) and delete what can be
    deleted. False when it cannot be moved, such as while another process holds a file in it."""
    aside = target.parent / f"{_SET_ASIDE_PREFIX}{secrets.token_hex(11)}"
    try:
        target.rename(aside)
    except OSError:
        return False
    shutil.rmtree(aside, ignore_errors=True)
    return True


def _usable_slots_directory(cache: Path) -> Path:
    """The folder every slot lives in. One this account cannot use is moved aside whole; one that
    cannot be moved either (a file in it still held) gives way to the next alternate name, so
    Setup continues with a cache miss (#9055). A redirect stays a ValueError."""
    for index in range(SOURCE_CACHE_ALTERNATE_SLOTS + 1):
        slots = cache / (SOURCE_CACHE_DIRECTORY if index == 0 else f"{_ALTERNATE_CACHE_PREFIX}{index}")
        try:
            if _reject_redirect(slots):
                require_writable_directory(slots)
            return slots
        except OSError as error:
            print(f"[cookless] DAT source cache {slots} cannot be used ({error}); rebuilding it",
                  flush=True)
            if set_aside(slots):
                return slots
    raise OSError(f"no DAT source cache folder under {cache} can be written or moved aside; "
                  "run Setup again without administrator")


def prepare_cache(cache: Path, key: str, *, adopt_legacy: bool, create: bool = True) -> Path:
    """Open or create a compact cache slot bound to the full logical source key. A slot that
    cannot be read is a cache miss: it is moved aside and rebuilt, or, when it cannot be moved
    (a file still held open), the next alternate slot is used (#8985)."""
    key = require_slot_key(key)
    slots = _usable_slots_directory(cache)
    sweep_set_aside(slots)
    for name in _cache_slot_names(key):
        target = slots / name
        try:
            if _reject_redirect(target):
                _check_cache_slot(target, key)
                return target
        except OSError as error:
            print(f"[cookless] DAT source cache slot {target} cannot be read ({error}); rebuilding it",
                  flush=True)
            if not set_aside(target):
                continue
        if not create:
            return target
        if (created := _create_slot(cache, slots, target, key, adopt_legacy=adopt_legacy)) is not None:
            return created
    raise OSError(f"no DAT source cache slot under {slots} can be read or replaced")


def _create_slot(cache: Path, slots: Path, target: Path, key: str, *, adopt_legacy: bool) -> Path | None:
    """The new slot, or None when another run created it first and it cannot be read."""
    slots.mkdir(parents=True, exist_ok=True)
    entries = _load_export_cache(cache / EXPORT_CACHE_NAME) if adopt_legacy and not any(slots.iterdir()) else {}
    with tempfile.TemporaryDirectory(prefix="slot-", dir=cache) as temporary:
        staged = Path(temporary) / "source"
        staged.mkdir()
        (staged / SOURCE_CACHE_KEY_FILE).write_bytes(f"{key}\n".encode("ascii"))
        if entries:
            try:
                for name in ("AcAssets", "export-source"):
                    source = cache / name
                    _reject_redirect(source)
                    if source.is_dir():
                        shutil.copytree(source, staged / name, copy_function=_link_or_copy,
                                        ignore=_copy_regular_children)
            except OSError as error:
                # Adopting the legacy cache only saves time; a file this account cannot read
                # starts the slot empty instead (#9055).
                print(f"[cookless] the legacy export cache cannot be adopted ({error}); starting empty",
                      flush=True)
                entries = {}
                for name in ("AcAssets", "export-source"):
                    shutil.rmtree(staged / name, ignore_errors=True)
        if entries:
            _relocate_entries(entries, cache, staged, target)
            _write_export_cache(staged / EXPORT_CACHE_NAME, entries)
        try:
            staged.rename(target)
        except OSError:
            if not target.is_dir():
                raise
            try:
                _check_cache_slot(target, key)
            except OSError as error:
                print(f"[cookless] DAT source cache slot {target} cannot be read ({error}); "
                      "trying the next slot", flush=True)
                return None
    return target
