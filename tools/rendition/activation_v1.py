"""Recoverable ADR 0028 P4 Local-set activation.

The activator stages one exact, content-addressed artifact set into the Local root,
publishes an Incomplete then Complete install record, and commits only by replacing
``active.json``. Every artifact is copied, except that a player install (ADR 0047) may
hard-link its loose artifacts from the shared export cache: activation then seals the
shared file against in-place writes before validating it. Artifact paths are never
flattened.
"""

from __future__ import annotations

import contextlib
import ctypes
import hashlib
import os
import shutil
import stat
import struct
import sys
import time
import uuid
from dataclasses import dataclass
from enum import IntEnum
from pathlib import Path
from typing import Callable

from tools.rendition import active_record_v1 as active_record
from tools.rendition import artifact_v1 as artifact
from tools.rendition import install_record_v1 as install_record


ACTIVE_NAME = "active.json"
BACKUP_NAME = "active.backup.json"
LOCK_NAME = "install.lock"
SETS_NAME = "Sets"
STAGING_NAME = "Staging"
HISTORY_NAME = "History"
# A dev checkout's custom-DAT slots beside its legacy Local (tools/dev_custom_world.py): the editor
# switches to one for a session on that folder and keeps the legacy set otherwise. No default.
EDITOR_SOURCES_NAME = "editor-sources.json"
RETIRED_SUFFIX = ".retired.json"
BOOTSTRAP_RECORD_NAME = "bootstrap.v1.bin"
_BOOTSTRAP_HEADER = struct.Struct("<4sIQ32s32s32s")
# A scanner or indexer briefly holding a just-written file fails a rename or reopen with
# access denied (5), a sharing violation (32) or a lock violation (33) (#9056).
_TRANSIENT_WINERRORS = frozenset((5, 32, 33))
_TRANSIENT_RETRY_DELAYS = (0.05, 0.1, 0.2, 0.4)
_ERROR_ACCESS_DENIED = 5
_ERRORS_HELD = frozenset((32, 33))


def _retry_transient(operation: Callable[[], object]):
    """Run ``operation``, retrying a few times while Windows reports a transient hold."""
    for delay in _TRANSIENT_RETRY_DELAYS:
        try:
            return operation()
        except PermissionError as error:
            if getattr(error, "winerror", None) not in _TRANSIENT_WINERRORS:
                raise
        time.sleep(delay)
    return operation()


class ActivationError(RuntimeError):
    """A candidate cannot be activated without risking mixed content bytes."""


class InstallLockHeld(ActivationError):
    """A running game or another activator holds ``path``; it is free again once that process ends."""

    def __init__(self, message: str, path: Path):
        super().__init__(message)
        self.path = path


class CandidateMismatch(ActivationError):
    """Candidate bytes differ from its record before any activation commit."""


class RecoveryOutcome(IntEnum):
    NO_LOCAL_CONTENT = 0
    ACTIVE_VALID = 1
    ACTIVE_POINTER_RECOVERED = 2
    REPAIR_REQUIRED = 3


@dataclass(frozen=True)
class RecoveryResult:
    outcome: RecoveryOutcome
    active: active_record.ActivePackRecord | None = None
    diagnostic: str = ""


@dataclass(frozen=True)
class ActivationResult:
    active: active_record.ActivePackRecord
    changed: bool
    recovered_interrupted_transaction: bool
    set_path: Path


def _raise(message):
    raise ActivationError(message)


def _entry(path: Path, relative_name: str) -> artifact.ArtifactEntry:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return artifact.ArtifactEntry(relative_name, path.stat().st_size, digest.digest())


def _flush_file(path: Path, *, retry: bool = True) -> None:
    def flush():
        with path.open("rb+") as stream:
            os.fsync(stream.fileno())
    if retry:
        _retry_transient(flush)
    else:
        flush()


def _publish_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".{path.name}.{uuid.uuid4().hex}.tmp")
    try:
        with temporary.open("xb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        _replace_write_through(temporary, path)
        _flush_file(path)
    finally:
        # A leftover temporary is harmless; failing here would hide the real error.
        with contextlib.suppress(OSError):
            temporary.unlink()


def _kernel32():
    return ctypes.WinDLL("kernel32", use_last_error=True)


def _replace_write_through(source: Path, destination: Path) -> None:
    """Atomically publish one same-volume path and wait for Windows metadata IO."""
    if os.name == "nt":
        flags = 0x1 | 0x8  # MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH
        move_file = _kernel32().MoveFileExW
        move_file.argtypes = [ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_uint32]
        move_file.restype = ctypes.c_int

        def move():
            if not move_file(str(source), str(destination), flags):
                raise ctypes.WinError(ctypes.get_last_error())
        _retry_transient(move)
        return
    os.replace(source, destination)
    try:
        descriptor = os.open(destination.parent, os.O_RDONLY)
    except OSError:
        return
    try:
        os.fsync(descriptor)
    finally:
        os.close(descriptor)


def _extended(path: Path) -> Path:
    r"""The absolute form of ``path`` that Windows file APIs accept past MAX_PATH (260).

    A Local set's deepest artifact paths exceed MAX_PATH under an ordinary player root, and
    most machines are not opted in to Windows long paths (``LongPathsEnabled`` is off by
    default), so every Local path carries the extended-length ``\\?\`` prefix (``\\?\UNC\``
    for a share). The prefix turns off Win32 normalization, so ``abspath`` first makes the
    path absolute with backslashes and no ``..``; paths derived from the result keep the
    prefix. Elsewhere the path is only made absolute."""
    absolute = os.path.abspath(path)
    if os.name != "nt" or absolute.startswith("\\\\?\\"):
        return Path(absolute)
    if absolute.startswith("\\\\"):
        return Path("\\\\?\\UNC\\" + absolute[2:])
    return Path("\\\\?\\" + absolute)


def _is_reparse(path: Path) -> bool:
    metadata = path.lstat()
    attributes = getattr(metadata, "st_file_attributes", 0)
    reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    return stat.S_ISLNK(metadata.st_mode) or bool(attributes & reparse_flag)


def _is_ordinary_directory(path: Path) -> bool:
    """A real directory, removed with ``shutil.rmtree``. Anything else -- a symbolic link or
    junction to a directory included -- is removed by unlinking the entry itself, so a removal
    never follows a link out of the Local root. ``rmtree`` does not follow one inside an
    ordinary directory either: it unlinks a symbolic link or junction instead of descending."""
    return path.is_dir() and not _is_reparse(path)


def _report(message: str) -> None:
    # stderr, never stdout: the unreal-mcp proxy reconciles the editor set in-process and owns
    # stdout as its JSON-RPC channel. Setup's processor log captures both streams.
    print(f"[activation] {message}", file=sys.stderr, flush=True)


def resolve_local_root(root: Path, *, create: bool = False) -> Path:
    """Resolve an ordinary Local root, optionally creating it for activation."""
    absolute = _extended(root)
    # The caller chose the install location. Its ancestors can be junctions or mounted volumes
    # (Wine's Z: drive is itself reparse-backed). Check the Local boundary before resolving it.
    try:
        reparse = _is_reparse(absolute)
    except FileNotFoundError:
        if not create:
            raise
        absolute.mkdir(parents=True, exist_ok=True)
        reparse = _is_reparse(absolute)
    if reparse or not absolute.is_dir():
        _raise("Local activation root is not an ordinary directory")
    return absolute.resolve(strict=True)


def _open_install_lock(path: Path, root: Path):
    if os.name != "nt":
        if path.exists() and _is_reparse(path):
            _raise("Local install lock is a symbolic/reparse point")
        return path.open("a+b")
    create_file = _kernel32().CreateFileW
    create_file.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                            ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
                            ctypes.c_void_p]
    create_file.restype = ctypes.c_void_p
    handle = create_file(str(path), 0xC0000000, 0, None, 4, 0x80 | 0x200000, None)
    if handle == ctypes.c_void_p(-1).value:
        error = ctypes.get_last_error()
        if error == _ERROR_ACCESS_DENIED:
            # An administrator run can leave the lock owned by another account (#9056): waiting for
            # the runtime to exit would never help.
            _raise(f"Local install lock {path} is not accessible to this account; "
                   "run Mattekar Setup again without administrator")
        if error in _ERRORS_HELD:
            raise InstallLockHeld(
                f"Local install lock is in use by the runtime or another installer (error {error})", path)
        _raise(f"Local install lock could not be opened (error {error})")
    try:
        if _is_reparse(path):
            _raise("Local install lock is a symbolic/reparse point")
        final_path_name = ctypes.windll.kernel32.GetFinalPathNameByHandleW
        final_path_name.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p,
                                    ctypes.c_uint32, ctypes.c_uint32]
        final_path_name.restype = ctypes.c_uint32
        required = final_path_name(handle, None, 0, 0)
        buffer = ctypes.create_unicode_buffer(required + 1)
        if not required or not final_path_name(handle, buffer, len(buffer), 0):
            _raise("Local install lock final path is unavailable")
        final_path = buffer.value.removeprefix("\\\\?\\")
        expected_root = str(root).removeprefix("\\\\?\\")
        if not final_path.casefold().startswith(expected_root.casefold() + "\\"):
            _raise("Local install lock escapes the activation root")
        import msvcrt
        descriptor = msvcrt.open_osfhandle(handle, os.O_RDWR | os.O_BINARY)
        handle = None
        return os.fdopen(descriptor, "r+b", buffering=0)
    finally:
        if handle is not None:
            ctypes.windll.kernel32.CloseHandle(handle)


def _ensure_directory(root: Path, relative: str) -> Path:
    current = root
    for segment in relative.split("/"):
        current /= segment
        try:
            current.mkdir()
        except FileExistsError:
            pass
        if _is_reparse(current) or not current.is_dir():
            _raise(f"Local directory is not an ordinary directory: {relative}")
    return current


def _safe_existing(root: Path, relative: str) -> Path:
    artifact.normalized_relative_name(relative)
    current = root
    for segment in relative.split("/"):
        current /= segment
        try:
            reparse = _is_reparse(current)
        except FileNotFoundError:
            _raise(f"Local path is missing: {relative}")
        except OSError as exc:
            # An access failure is not evidence that the artifact is absent.
            _raise(f"Local path is unreadable: {relative} ({exc})")
        if reparse:
            _raise(f"Local path is reparse-backed: {relative}")
    return current


def _path_artifact_exists(path: Path) -> bool:
    """Return true for ordinary paths and dangling symbolic/reparse artifacts."""
    return os.path.lexists(path)


@contextlib.contextmanager
def exclusive_install_lock(root: Path):
    """Acquire the Local publication lock without waiting.

    Windows ``msvcrt.locking`` is advisory within Python but interoperates with the
    shipped wizard. Every running game holds this file open (sharing read and write with other
    games, so several can run from one install, #1778) plus a shared byte lease; this handle asks
    for no sharing at all, so the open fails while any game runs -- before any staged bytes are
    copied.
    """
    root = resolve_local_root(root, create=True)
    path = root / LOCK_NAME
    stream = _open_install_lock(path, root)
    locked = False
    try:
        stream.seek(0, os.SEEK_END)
        if stream.tell() == 0:
            stream.write(b"\0")
            stream.flush()
        stream.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            locked = True
        except OSError as exc:
            raise InstallLockHeld("Local content is in use or another activator owns install.lock", path) from exc
        yield root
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


def _load_pointer(root: Path, pointer_path: Path, *, validate_artifacts: bool = True,
                  ) -> tuple[active_record.ActivePackRecord, install_record.InstallRecord]:
    """Load a pointer and its install record, and validate the set it names.

    ``validate_artifacts=False`` skips re-hashing the set and re-binding its envelope and
    catalog, for a caller that already validated this very set under the same install lock."""
    pointer_relative = pointer_path.relative_to(root).as_posix()
    _safe_existing(root, pointer_relative)
    pointer = active_record.parse(pointer_path.read_bytes())
    install_path = _safe_existing(root, pointer.value["install_record_path"])
    install_bytes = install_path.read_bytes()
    record = pointer.validate(install_bytes)
    set_root = _safe_existing(root, pointer.value["set_relative_path"])
    for entry in (record.envelope, record.catalog, *record.containers, *record.loose):
        _safe_existing(set_root, entry.relative_name)
    if validate_artifacts:
        artifact.validate_artifact_files(set_root, record.artifact_table())
        envelope_bytes = (set_root / install_record.ENVELOPE_NAME).read_bytes()
        catalog_bytes = (set_root / install_record.CATALOG_NAME).read_bytes()
        record.bind(envelope_bytes, catalog_bytes)
    _validate_bootstrap_record(set_root, pointer, record)
    return pointer, record


def _history_path(root: Path, pointer: active_record.ActivePackRecord) -> Path:
    return root / HISTORY_NAME / (
        f"{pointer.content_id}-{pointer.commit_generation:020d}.json")


def _retired_path(root: Path, content_id: str, generation: int) -> Path:
    """The authoritative ``Retired`` terminal for one ancestry link: that node's own active
    record, kept after retention removed its set."""
    return root / HISTORY_NAME / f"{content_id}-{generation:020d}{RETIRED_SUFFIX}"


def _retired_outcome(root: Path, content_id: str, generation: int):
    """``RETIRED`` for a valid terminal naming this link, ``MISSING_OR_CORRUPT`` for an invalid
    one, ``None`` when the link has no terminal."""
    path = _retired_path(root, content_id, generation)
    if not _path_artifact_exists(path):
        return None
    try:
        if _is_reparse(path) or not path.is_file():
            return active_record.AncestryOutcome.MISSING_OR_CORRUPT
        row = active_record.parse(path.read_bytes())
    except (OSError, ValueError):
        return active_record.AncestryOutcome.MISSING_OR_CORRUPT
    if (row.content_id, row.commit_generation) != (content_id, generation):
        return active_record.AncestryOutcome.MISSING_OR_CORRUPT
    return active_record.AncestryOutcome.RETIRED


def _ancestry_resolver(root: Path, roots: tuple[active_record.ActivePackRecord, ...]):
    known = {(row.content_id, row.commit_generation): row.canonical_json() for row in roots}
    history = root / HISTORY_NAME
    if history.exists() and (_is_reparse(history) or not history.is_dir()):
        _raise("Local History path is not an ordinary directory")
    if history.is_dir():
        for path in sorted(history.glob("*.json")):
            if path.name.endswith(RETIRED_SUFFIX) or not path.is_file() or _is_reparse(path):
                continue
            try:
                row = active_record.parse(path.read_bytes())
            except (OSError, ValueError):
                continue
            known[(row.content_id, row.commit_generation)] = row.canonical_json()

    def resolve(content_id, generation):
        retired = _retired_outcome(root, content_id, generation)
        if retired is not None:
            return retired, None, None
        key = (content_id, generation)
        pointer_bytes = known.get(key)
        if pointer_bytes is None:
            return active_record.AncestryOutcome.MISSING_OR_CORRUPT, None, None
        try:
            pointer = active_record.parse(pointer_bytes)
            install_bytes = _safe_existing(
                root, pointer.value["install_record_path"]).read_bytes()
        except (OSError, ValueError, ActivationError):
            return active_record.AncestryOutcome.MISSING_OR_CORRUPT, None, None
        return active_record.AncestryOutcome.RESOLVED, pointer_bytes, install_bytes

    return resolve


def _validate_ancestry(root: Path, pointer: active_record.ActivePackRecord, record: install_record.InstallRecord,
                       additional: tuple[active_record.ActivePackRecord, ...] = ()) -> None:
    pointer.validate_ancestry(
        record.canonical_json(), _ancestry_resolver(root, (pointer, *additional)))


def _referenced_content_ids(root: Path, active: active_record.ActivePackRecord,
                            ) -> tuple[int, frozenset[str]]:
    """The number of previous links ``active``'s ancestry walk crosses (a ``Retired`` terminal
    edge counts, as the depth bound counts it) and every content id a pointer references (that
    chain, its terminal and the backup). Recovery validated the chain under this same lock, so
    the walk only reads it."""
    backup = ()
    backup_path = root / BACKUP_NAME
    if backup_path.is_file() and not _is_reparse(backup_path):
        with contextlib.suppress(ValueError):
            backup = (active_record.parse(backup_path.read_bytes()),)
    resolve = _ancestry_resolver(root, (active, *backup))
    chain = [active.content_id]
    terminal = ()
    node = active
    while node.previous_content_id is not None and len(chain) <= active_record.MAX_ANCESTRY_DEPTH:
        outcome, pointer_bytes, _install_bytes = resolve(
            node.previous_content_id, node.previous_generation)
        if outcome != active_record.AncestryOutcome.RESOLVED:
            # The acyclicity check runs before a Retired edge ends the walk, so a retired
            # content id still counts as referenced.
            terminal = (node.previous_content_id,)
            break
        node = active_record.parse(pointer_bytes)
        chain.append(node.content_id)
    return (len(chain) - 1 + len(terminal),
            frozenset((*chain, *terminal, *(row.content_id for row in backup))))


def _remove_entry(path: Path) -> None:
    if _is_ordinary_directory(path):
        remove_tree(path)
    else:
        remove_name(path)


def _retire_locked(root: Path, active: active_record.ActivePackRecord,
                   backup: active_record.ActivePackRecord) -> None:
    """Retire every set older than the last-known-good ``backup``, under the held lock, after
    ``active`` committed (ADR 0028 section 9).

    The backup's previous link becomes an authoritative ``Retired`` terminal -- that node's own
    record, published to ``History/`` before anything is removed -- so the active and backup
    ancestries still validate. Then every set other than ``active`` and ``backup`` and every
    other ``History/`` entry goes. A crash part-way leaves only unreferenced sets and history,
    which the next activation removes. Retention is best-effort: a failure is reported and left
    for the next activation, never undoing the commit."""
    keep_terminal = None
    if backup.previous_content_id is not None:
        link = (backup.previous_content_id, backup.previous_generation)
        try:
            outcome, pointer_bytes, _install_bytes = _ancestry_resolver(root, (active, backup))(*link)
            if outcome == active_record.AncestryOutcome.RESOLVED:
                _publish_bytes(_retired_path(root, *link), pointer_bytes)
            elif outcome != active_record.AncestryOutcome.RETIRED:
                _report("cannot retire older Local sets: the backup's predecessor does not resolve")
                return
        except (OSError, ActivationError) as exc:
            _report(f"cannot retire older Local sets ({exc}); left for the next activation")
            return
        keep_terminal = _retired_path(root, *link).name
    keep_sets = {active.content_id, backup.content_id}
    for parent, keep in ((root / SETS_NAME, keep_sets), (root / HISTORY_NAME, {keep_terminal})):
        try:
            if not _is_ordinary_directory(parent):
                continue
            entries = sorted(parent.iterdir())
        except OSError as exc:
            _report(f"cannot list {parent.name} to retire older Local sets ({exc})")
            continue
        for entry in entries:
            if entry.name in keep:
                continue
            try:
                _remove_entry(entry)
            except OSError as exc:
                _report(f"cannot retire {parent.name}/{entry.name} ({exc}); "
                        "left for the next activation")


def _recover_locked(root: Path) -> RecoveryResult:
    active_path = root / ACTIVE_NAME
    backup_path = root / BACKUP_NAME
    if not _path_artifact_exists(active_path) and not _path_artifact_exists(backup_path):
        return RecoveryResult(RecoveryOutcome.NO_LOCAL_CONTENT)

    active_failure = "active pointer is absent"
    if active_path.is_file() and not _is_reparse(active_path):
        try:
            pointer, record = _load_pointer(root, active_path)
            additional = ()
            if backup_path.is_file() and not _is_reparse(backup_path):
                try:
                    additional = (active_record.parse(backup_path.read_bytes()),)
                except ValueError:
                    additional = ()
            _validate_ancestry(root, pointer, record, additional)
            return RecoveryResult(RecoveryOutcome.ACTIVE_VALID, pointer)
        except (OSError, ValueError, ActivationError) as exc:
            active_failure = str(exc)

    if backup_path.is_file() and not _is_reparse(backup_path):
        try:
            backup, record = _load_pointer(root, backup_path)
            _validate_ancestry(root, backup, record)
            _publish_bytes(active_path, backup.canonical_json())
            return RecoveryResult(
                RecoveryOutcome.ACTIVE_POINTER_RECOVERED,
                backup,
                f"active rejected ({active_failure}); restored last-known-good",
            )
        except (OSError, ValueError, ActivationError) as exc:
            return RecoveryResult(
                RecoveryOutcome.REPAIR_REQUIRED,
                diagnostic=f"active rejected ({active_failure}); backup rejected ({exc})",
            )

    return RecoveryResult(
        RecoveryOutcome.REPAIR_REQUIRED,
        diagnostic=f"active rejected ({active_failure}); no valid backup exists",
    )


def recover(local_root: Path) -> RecoveryResult:
    with exclusive_install_lock(local_root) as root:
        return _recover_locked(root)


def reset_repair_required(local_root: Path) -> RecoveryOutcome:
    """Clear an UNRECOVERABLE Local set, in one lock-held step, so the next activation rebuilds cleanly.

    A REPAIR_REQUIRED root (neither the active pointer nor its backup is valid) would otherwise make
    ``next_generation`` raise on every reconcile, so the set could never rebuild. This runs entirely
    while holding ``install.lock``: recovery is re-checked under the lock, and only a still
    REPAIR_REQUIRED root is cleared, so another publisher can never observe a half-deleted root -- it
    sees either the full prior state or a clean root. Every entry under the root is removed EXCEPT the
    lock file itself (which is held open and preserved). A recoverable root is left intact; a root held
    by a runtime or another installer surfaces as ``ActivationError`` and is not touched. Returns the
    recovery outcome observed under the lock."""
    with exclusive_install_lock(local_root) as root:
        recovery = _recover_locked(root)
        if recovery.outcome != RecoveryOutcome.REPAIR_REQUIRED:
            return recovery.outcome
        _clear_root_locked(root)
        return RecoveryOutcome.REPAIR_REQUIRED


def _clear_root_locked(root: Path) -> None:
    """Clear a Local root under the lock, pointers first.

    There is no journal: the pointer files go first so that a crash part-way leaves a root
    with no active or backup pointer and only orphan directories (sets, history, staging),
    which the next activation replaces rather than trusts (see activate). A crash before the
    pointers are gone leaves the previous state intact.

    A dev checkout's Local also holds custom-DAT slots, listed in EDITOR_SOURCES_NAME. Each slot is
    an activation root of its own, checked against the Base when a session selects it, so clearing
    the set beside them keeps the index and the slots (#9088). A player's Local has no such index."""
    entries = [entry for entry in root.iterdir() if entry.name != LOCK_NAME]
    if (root / EDITOR_SOURCES_NAME).is_file():
        own_directories = (SETS_NAME, STAGING_NAME, HISTORY_NAME)
        entries = [entry for entry in entries if entry.name != EDITOR_SOURCES_NAME
                   and (entry.name in own_directories or not _is_ordinary_directory(entry))]
    for entry in entries:
        if not _is_ordinary_directory(entry):
            remove_name(entry)
    for entry in entries:
        if _is_ordinary_directory(entry):
            remove_tree(entry)


def _remove_stale_staging_locked(root: Path) -> None:
    """Remove every ``Staging/`` entry, under the held install lock.

    Only activation stages, and it holds ``install.lock`` -- which also excludes every running
    game -- from before it creates its staging directory until its cleanup removes it. An entry
    present when the lock is taken was therefore left by an activation that died before that
    cleanup (a killed setup, a power loss). Sealed hard links remove like any other file: the
    seal refuses writes, not removal, and the export cache's name keeps the file. A
    ``Staging`` path that is itself a link is not entered (staging then refuses it). An entry
    that cannot be removed now is reported and left for the next activation; it never blocks
    this one, which stages under a fresh name."""
    staging_parent = root / STAGING_NAME
    try:
        if not _is_ordinary_directory(staging_parent):
            return
        entries = sorted(staging_parent.iterdir())
    except OSError as exc:
        _report(f"cannot list {STAGING_NAME} for stale entries ({exc}); left for the next activation")
        return
    for entry in entries:
        try:
            if _is_ordinary_directory(entry):
                remove_tree(entry)
            else:
                remove_name(entry)
        except OSError as exc:
            _report(f"cannot remove stale {STAGING_NAME}/{entry.name} ({exc}); "
                    "left for the next activation")
            continue
        _report(f"removed stale {STAGING_NAME}/{entry.name}, left by an interrupted activation")


def inspect_active(local_root: Path) -> tuple[
        active_record.ActivePackRecord, install_record.InstallRecord]:
    """Validate the current pointer and immutable set without repairing or writing."""
    try:
        root = resolve_local_root(local_root)
        active_path = root / ACTIVE_NAME
        if not active_path.is_file() or _is_reparse(active_path):
            _raise("active pointer is absent or reparse-backed")
        pointer, record = _load_pointer(root, active_path)
        additional = ()
        backup_path = root / BACKUP_NAME
        if backup_path.is_file() and not _is_reparse(backup_path):
            try:
                additional = (active_record.parse(backup_path.read_bytes()),)
            except ValueError:
                additional = ()
        _validate_ancestry(root, pointer, record, additional)
        return pointer, record
    except (OSError, RuntimeError) as exc:
        if isinstance(exc, ActivationError):
            raise
        raise ActivationError(f"active Local set is unavailable: {exc}") from exc


def require_unheld(local_root: Path) -> None:
    """Raise ``InstallLockHeld`` when a running game holds an existing Local root, so an installer can
    stop before it does any work. Any other problem is left for activation to report."""
    if not (local_root / LOCK_NAME).is_file():
        return
    try:
        with exclusive_install_lock(local_root):
            pass
    except InstallLockHeld:
        raise
    except (OSError, ActivationError):
        pass


def reuse_unchanged_active(local_root: Path, content_id: str, base_content_id: str,
                           loose_sources: dict[str, Path], *,
                           before_return: Callable[[], None] | None = None,
                           ) -> active_record.ActivePackRecord | None:
    """The active set, when it is already the candidate an activation would publish (issue #8016):
    `content_id` built against `base_content_id`, its every loose artifact the very file at
    `loose_sources` (a hard link a player install's activation sealed, ADR 0047). None, with
    nothing changed, when anything differs, so the caller assembles and activates as usual.

    The check is cheap: under the install lock the pointer, its install record, the set's
    structure and ancestry load as recovery loads them, the small envelope and catalog are
    hashed, and each loose artifact is compared by file identity and size instead of re-hashing
    a few GiB. A sealed link refuses in-place writes, and an export replaces a changed output
    under a new file, so the same file holds the bytes activation validated when it staged it.
    `before_return` runs under the lock on a reuse, as activation's `before_pointer_commit` does
    for a same-content candidate."""
    try:
        with exclusive_install_lock(local_root) as root:
            active_path = root / ACTIVE_NAME
            if not active_path.is_file() or _is_reparse(active_path):
                return None
            pointer, record = _load_pointer(root, active_path, validate_artifacts=False)
            additional = ()
            backup_path = root / BACKUP_NAME
            if backup_path.is_file() and not _is_reparse(backup_path):
                with contextlib.suppress(ValueError):
                    additional = (active_record.parse(backup_path.read_bytes()),)
            _validate_ancestry(root, pointer, record, additional)
            if (pointer.content_id != content_id or record.containers
                    or record.value["built_against_base_content_id"] != base_content_id
                    or {entry.relative_name for entry in record.loose} != set(loose_sources)):
                return None
            set_root = root / pointer.value["set_relative_path"]
            for entry in (record.envelope, record.catalog):
                if _entry(set_root / entry.relative_name, entry.relative_name) != entry:
                    return None
            record.bind((set_root / install_record.ENVELOPE_NAME).read_bytes(),
                        (set_root / install_record.CATALOG_NAME).read_bytes())
            for entry in record.loose:
                staged = set_root / entry.relative_name
                source = Path(loose_sources[entry.relative_name])
                if (_is_reparse(staged) or staged.stat().st_size != entry.bytes
                        or not os.path.samefile(staged, source)):
                    return None
            if before_return is not None:
                before_return()
            return pointer
    except (OSError, ValueError, ActivationError):
        return None


def _expected_sources(record: install_record.InstallRecord) -> set[str]:
    return {
        install_record.ENVELOPE_NAME,
        install_record.CATALOG_NAME,
        *(entry.relative_name for entry in record.containers),
        *(entry.relative_name for entry in record.loose),
    }


def _validate_sources(record: install_record.InstallRecord, sources: dict[str, Path]) -> None:
    expected = _expected_sources(record)
    if set(sources) != expected:
        missing = sorted(expected - set(sources))
        extra = sorted(set(sources) - expected)
        _raise(f"candidate source table differs from install record: missing={missing} extra={extra}")
    for name, path in sources.items():
        artifact.normalized_relative_name(name)
        if not path.is_file() or _is_reparse(path):
            _raise(f"candidate artifact is missing or reparse-backed: {name}")
    # Sizes only: the payload digests and the envelope/catalog binding are checked once, on the
    # staged set after it is sealed (ADR 0028 section 9). A same-content activation returns the
    # already validated active set and never uses the sources.
    table = {entry.relative_name: entry for entry in record.containers + record.loose}
    for name, expected_entry in table.items():
        if sources[name].stat().st_size != expected_entry.bytes:
            raise CandidateMismatch(f"candidate artifact differs from install record: {name}")
    if _entry(sources[install_record.ENVELOPE_NAME], install_record.ENVELOPE_NAME) != record.envelope:
        raise CandidateMismatch("candidate envelope differs from install record")
    if _entry(sources[install_record.CATALOG_NAME], install_record.CATALOG_NAME) != record.catalog:
        raise CandidateMismatch("candidate catalog differs from install record")


class _Trustee(ctypes.Structure):
    _fields_ = [("multiple_trustee", ctypes.c_void_p), ("operation", ctypes.c_int),
                ("form", ctypes.c_int), ("kind", ctypes.c_int), ("name", ctypes.c_void_p)]


class _ExplicitAccess(ctypes.Structure):
    _fields_ = [("permissions", ctypes.c_uint32), ("mode", ctypes.c_int),
                ("inheritance", ctypes.c_uint32), ("trustee", _Trustee)]


def _deny_writes_windows(path: Path) -> None:
    """Add one explicit Everyone entry denying write and append data to the file's DACL."""
    advapi32 = ctypes.WinDLL("advapi32", use_last_error=True)
    local_free = ctypes.WinDLL("kernel32").LocalFree
    local_free.argtypes = [ctypes.c_void_p]
    local_free.restype = ctypes.c_void_p
    create_sid = advapi32.CreateWellKnownSid
    create_sid.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p,
                           ctypes.POINTER(ctypes.c_uint32)]
    create_sid.restype = ctypes.c_int
    get_security = advapi32.GetNamedSecurityInfoW
    get_security.argtypes = [ctypes.c_wchar_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_void_p,
                             ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.c_void_p,
                             ctypes.POINTER(ctypes.c_void_p)]
    get_security.restype = ctypes.c_uint32
    set_entries = advapi32.SetEntriesInAclW
    set_entries.argtypes = [ctypes.c_uint32, ctypes.POINTER(_ExplicitAccess), ctypes.c_void_p,
                            ctypes.POINTER(ctypes.c_void_p)]
    set_entries.restype = ctypes.c_uint32
    set_security = advapi32.SetNamedSecurityInfoW
    set_security.argtypes = [ctypes.c_wchar_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_void_p,
                             ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    set_security.restype = ctypes.c_uint32

    everyone = ctypes.create_string_buffer(68)  # SECURITY_MAX_SID_SIZE
    size = ctypes.c_uint32(len(everyone))
    if not create_sid(1, None, everyone, ctypes.byref(size)):  # WinWorldSid
        raise ctypes.WinError(ctypes.get_last_error())
    dacl, descriptor, sealed = ctypes.c_void_p(), ctypes.c_void_p(), ctypes.c_void_p()
    # SE_FILE_OBJECT, DACL_SECURITY_INFORMATION
    error = get_security(str(path), 1, 4, None, None, ctypes.byref(dacl), None,
                         ctypes.byref(descriptor))
    if error:
        raise ctypes.WinError(error)
    try:
        # FILE_WRITE_DATA | FILE_APPEND_DATA, DENY_ACCESS, NO_INHERITANCE, for the Everyone SID
        # (TRUSTEE_IS_SID, TRUSTEE_IS_WELL_KNOWN_GROUP). Re-sealing merges into the same entry.
        entry = _ExplicitAccess(0x2 | 0x4, 3, 0,
                                _Trustee(None, 0, 0, 5, ctypes.cast(everyone, ctypes.c_void_p)))
        error = set_entries(1, ctypes.byref(entry), dacl, ctypes.byref(sealed))
        if not error:
            error = set_security(str(path), 1, 4, None, None, sealed, None)
        if error:
            raise ctypes.WinError(error)
    finally:
        if sealed:
            local_free(sealed)
        local_free(descriptor)


class _AclSizeInformation(ctypes.Structure):
    _fields_ = [("ace_count", ctypes.c_uint32), ("acl_bytes_in_use", ctypes.c_uint32),
                ("acl_bytes_free", ctypes.c_uint32)]


class _AceHeader(ctypes.Structure):
    _fields_ = [("ace_type", ctypes.c_ubyte), ("ace_flags", ctypes.c_ubyte),
                ("ace_size", ctypes.c_uint16)]


class _AccessDeniedAce(ctypes.Structure):
    _fields_ = [("header", _AceHeader), ("mask", ctypes.c_uint32), ("sid_start", ctypes.c_uint32)]


_WIN_SEAL_API = None


def _windows_seal_api():
    global _WIN_SEAL_API
    if _WIN_SEAL_API is not None:
        return _WIN_SEAL_API
    advapi32 = ctypes.WinDLL("advapi32", use_last_error=True)
    local_free = ctypes.WinDLL("kernel32").LocalFree
    local_free.argtypes = [ctypes.c_void_p]
    local_free.restype = ctypes.c_void_p
    create_sid = advapi32.CreateWellKnownSid
    create_sid.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p,
                           ctypes.POINTER(ctypes.c_uint32)]
    create_sid.restype = ctypes.c_int
    get_security = advapi32.GetNamedSecurityInfoW
    get_security.argtypes = [ctypes.c_wchar_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_void_p,
                             ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.c_void_p,
                             ctypes.POINTER(ctypes.c_void_p)]
    get_security.restype = ctypes.c_uint32
    get_acl_info = advapi32.GetAclInformation
    get_acl_info.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int]
    get_acl_info.restype = ctypes.c_int
    get_ace = advapi32.GetAce
    get_ace.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_void_p)]
    get_ace.restype = ctypes.c_int
    equal_sid = advapi32.EqualSid
    equal_sid.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    equal_sid.restype = ctypes.c_int
    everyone = ctypes.create_string_buffer(68)  # SECURITY_MAX_SID_SIZE
    size = ctypes.c_uint32(len(everyone))
    if not create_sid(1, None, everyone, ctypes.byref(size)):  # WinWorldSid
        raise ctypes.WinError(ctypes.get_last_error())
    _WIN_SEAL_API = (get_security, get_acl_info, get_ace, equal_sid, local_free, everyone)
    return _WIN_SEAL_API


def is_sealed(path: Path) -> bool:
    """True only when ``path`` is positively confirmed sealed against in-place writes.

    On Windows, verifies an active (non-inherit-only) Everyone ACCESS_DENIED ACE covering
    FILE_WRITE_DATA | FILE_APPEND_DATA on the file's DACL. On POSIX, verifies no write mode bits
    are set on a non-symlink file. Fails closed (False) on any error or unsupported filesystem."""
    try:
        if os.name != "nt":
            metadata = path.lstat()
            if stat.S_ISLNK(metadata.st_mode) or not stat.S_ISREG(metadata.st_mode):
                return False
            return (stat.S_IMODE(metadata.st_mode) & (stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH)) == 0
        if _is_reparse(path):
            return False
        get_security, get_acl_info, get_ace, equal_sid, local_free, everyone = _windows_seal_api()
        dacl, descriptor = ctypes.c_void_p(), ctypes.c_void_p()
        # SE_FILE_OBJECT = 1, DACL_SECURITY_INFORMATION = 4
        if get_security(str(_extended(path)), 1, 4, None, None, ctypes.byref(dacl), None,
                        ctypes.byref(descriptor)):
            return False
        try:
            if not dacl:
                return False
            info = _AclSizeInformation()
            if not get_acl_info(dacl, ctypes.byref(info), ctypes.sizeof(info), 2):  # AclSizeInformation
                return False
            for index in range(info.ace_count):
                ace_ptr = ctypes.c_void_p()
                if not get_ace(dacl, index, ctypes.byref(ace_ptr)):
                    continue
                header = _AceHeader.from_address(ace_ptr.value)
                # ACCESS_DENIED_ACE_TYPE = 1, INHERIT_ONLY_ACE = 0x08
                if header.ace_type != 1 or (header.ace_flags & 0x08):
                    continue
                ace = _AccessDeniedAce.from_address(ace_ptr.value)
                sid_addr = ace_ptr.value + _AccessDeniedAce.sid_start.offset
                # FILE_WRITE_DATA (0x2) | FILE_APPEND_DATA (0x4)
                if (ace.mask & 0x6) == 0x6 and equal_sid(ctypes.c_void_p(sid_addr), everyone):
                    return True
            return False
        finally:
            if descriptor:
                local_free(descriptor)
    except OSError:
        return False


def seal_loose_source(path: Path) -> bool:
    """Flush and seal a loose cache source file before hashing; return whether it is confirmed sealed."""
    if is_sealed(path):
        return True
    try:
        with contextlib.suppress(PermissionError):
            _flush_file(path, retry=False)
        _seal(path)
    except OSError:
        return False
    return is_sealed(path)


def load_trusted_sealed_loose(previous_local_root: Path,
                              source_key: str | None = None) -> dict[str, tuple[int, bytes, int, int]]:
    """Return ``relative_name -> (bytes, sha256, st_dev, st_ino)`` for loose files in a previously
    activated Local set that are confirmed sealed and match their committed install record.

    Fail-closed: returns an empty dict if the previous Local root is absent, unverified, or unreadable."""
    try:
        target = previous_local_root / source_key if source_key is not None else previous_local_root
        root = resolve_local_root(target, create=False)
        active_path = root / ACTIVE_NAME
        if not active_path.is_file() or _is_reparse(active_path):
            return {}
        pointer, record = _load_pointer(root, active_path, validate_artifacts=False)
        if record.state != install_record.InstallState.COMPLETE or record.containers:
            return {}
        set_root = _safe_existing(root, pointer.value["set_relative_path"])
        trusted: dict[str, tuple[int, bytes, int, int]] = {}
        for entry in record.loose:
            staged = set_root.joinpath(*entry.relative_name.split("/"))
            if _is_reparse(staged) or not staged.is_file():
                continue
            status = staged.stat()
            if status.st_size == entry.bytes and is_sealed(staged):
                trusted[entry.relative_name] = (entry.bytes, entry.sha256, status.st_dev, status.st_ino)
        return trusted
    except (OSError, ValueError, ActivationError):
        return {}


def _seal(path: Path) -> None:
    """Refuse every later in-place write to ``path``'s file, through any of its names.

    Both the Windows DACL and POSIX mode bits belong to the file, not to one link, so sealing
    the staged name seals the export cache's name too. Unlike the read-only attribute, neither
    stops a name from being removed or replaced, so the cache writers (which replace or remove
    a file, never rewrite it), set retirement and rollback work unchanged."""
    if os.name == "nt":
        _deny_writes_windows(path)
        return
    mode = stat.S_IMODE(path.stat().st_mode)
    path.chmod(mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))


# Wine keeps the seal's DACL as Unix mode bits, so under Proton a sealed file -- every name of it,
# the export cache's included -- reports the read-only attribute, and Wine (like Windows) refuses
# to rename over or delete a read-only name (#7802). The helpers below replace or remove such a
# name by clearing the attribute first. That lifts the Wine seal on the file's other names too;
# nothing rewrites those in place (every writer replaces a name), and the next activation seals
# what it stages again. On Windows the seal is the DACL, which clearing the attribute leaves.
_READ_ONLY_ATTRIBUTE = getattr(stat, "FILE_ATTRIBUTE_READONLY", 0x1)


def _clear_read_only_if_set(path) -> bool:
    """Clear ``path``'s read-only attribute; whether it had one (never true off Windows)."""
    try:
        metadata = os.lstat(path)
    except OSError:
        return False
    attributes = getattr(metadata, "st_file_attributes", 0)
    reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    # os.chmod follows a link (3.12 has no follow_symlinks on Windows): never touch its target.
    if not attributes & _READ_ONLY_ATTRIBUTE or stat.S_ISLNK(metadata.st_mode) or attributes & reparse_flag:
        return False
    os.chmod(path, stat.S_IREAD | stat.S_IWRITE)  # on Windows this sets only the attribute
    return True


def replace_name(source, destination) -> None:
    """``os.replace``, also over a read-only destination name (a sealed file under Wine), retried
    while a scanner briefly holds either name."""
    try:
        os.replace(source, destination)
    except PermissionError:
        _clear_read_only_if_set(destination)
        _retry_transient(lambda: os.replace(source, destination))


def remove_name(path, *, missing_ok: bool = False) -> None:
    """Unlink one name, also a read-only one (a sealed file under Wine), retried while a scanner
    briefly holds it."""
    try:
        os.unlink(path)
    except FileNotFoundError:
        if not missing_ok:
            raise
    except PermissionError:
        _clear_read_only_if_set(path)
        try:
            _retry_transient(lambda: os.unlink(path))
        except FileNotFoundError:
            if not missing_ok:
                raise


def remove_tree(path) -> None:
    """``shutil.rmtree``, also removing read-only files (sealed files under Wine), retrying a
    file a scanner briefly holds."""
    def retry_read_only(function, failed, error):
        if function in (os.unlink, os.remove, os.rmdir) and isinstance(error, PermissionError):
            if function is not os.rmdir:
                _clear_read_only_if_set(failed)
            _retry_transient(lambda: function(failed))
        else:
            raise error
    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=retry_read_only)
    else:
        # The editor launcher runs this under the engine's Python 3.11, which has only onerror
        # (whose third argument is the exc_info tuple) (#8018).
        shutil.rmtree(path, onerror=lambda function, failed, info: retry_read_only(function, failed, info[1]))


def _link_sealed(source: Path, destination: Path) -> bool:
    """Stage ``destination`` as a sealed hard link to ``source``.

    Returns False with nothing staged when this volume cannot link or seal it (the source is
    on another volume, or the file system has no hard links or ACLs); the caller copies
    instead. A file an earlier activation sealed was flushed then and already carries its seal
    DACL across all hard links, so only an unsealed one is flushed and sealed."""
    try:
        os.link(source, destination)
    except OSError:
        return False
    if is_sealed(destination):
        return True
    try:
        # A sealed link refuses the open for good: no transient retry (it would only add delay).
        with contextlib.suppress(PermissionError):
            _flush_file(destination, retry=False)
        _seal(destination)
    except OSError:
        remove_name(destination)
        return False
    return True


def _stage_sources(staging: Path, sources: dict[str, Path], linked: frozenset[str]) -> None:
    """Copy each source into staging, or hard-link the ``linked`` names when the volume allows.

    Every staged file ends up sealed, copies included: the runtime bootstrap trusts a set's
    payload bytes at launch and checks only their presence and length (ADR 0028 section 9).
    A volume that cannot seal leaves its copies unsealed, as it already does for a link it
    cannot seal."""
    for name in sorted(sources, key=lambda value: value.encode("ascii")):
        destination = staging.joinpath(*name.split("/"))
        destination.parent.mkdir(parents=True, exist_ok=True)
        if name in linked and _link_sealed(sources[name], destination):
            continue
        shutil.copyfile(sources[name], destination)
        _flush_file(destination)
        with contextlib.suppress(OSError):
            _seal(destination)


def _bootstrap_record(pointer: active_record.ActivePackRecord,
                      record: install_record.InstallRecord) -> bytes:
    install_bytes = record.canonical_json()
    active_bytes = pointer.canonical_json()
    header = _BOOTSTRAP_HEADER.pack(
        b"MTRB", 1, pointer.commit_generation, bytes.fromhex(pointer.content_id),
        hashlib.sha256(install_bytes).digest(), hashlib.sha256(active_bytes).digest())
    return header + hashlib.sha256(b"MattekarLocalBootstrapV1\0" + header).digest()


def _validate_bootstrap_record(set_root: Path, pointer: active_record.ActivePackRecord,
                               record: install_record.InstallRecord) -> None:
    try:
        actual = (set_root / BOOTSTRAP_RECORD_NAME).read_bytes()
    except OSError as exc:
        raise ActivationError("content set omits its bootstrap receipt") from exc
    if actual != _bootstrap_record(pointer, record):
        _raise("content set bootstrap receipt differs from the activation identity")


def _verified_skip_hash_names(staging: Path, record: install_record.InstallRecord,
                              linked: frozenset[str],
                              trusted_sealed: dict[str, tuple[int, bytes, int, int]] | None,
                              ) -> frozenset[str]:
    """Loose artifact names whose staged file is confirmed to be the exact sealed file already
    validated post-seal (same volume/inode, same byte length, not a reparse point, still sealed)."""
    if not trusted_sealed or not linked:
        return frozenset()
    skip: set[str] = set()
    for entry in record.loose:
        name = entry.relative_name
        if name not in linked:
            continue
        trusted = trusted_sealed.get(name)
        if trusted is None:
            continue
        expected_bytes, expected_sha256, expected_dev, expected_ino = trusted
        if entry.bytes != expected_bytes or entry.sha256 != expected_sha256:
            continue
        staged = staging.joinpath(*name.split("/"))
        try:
            if _is_reparse(staged) or not staged.is_file():
                continue
            status = staged.stat()
            if (status.st_size == expected_bytes
                    and status.st_dev == expected_dev
                    and status.st_ino == expected_ino
                    and is_sealed(staged)):
                skip.add(name)
        except OSError:
            continue
    return frozenset(skip)


def activate(local_root: Path, complete_record: install_record.InstallRecord,
             sources: dict[str, Path], *,
             before_pointer_commit: Callable[[], None] | None = None,
             rebind_base_content_id: str | None = None,
             hardlink_loose: bool = False,
             trusted_sealed: dict[str, tuple[int, bytes, int, int]] | None = None) -> ActivationResult:
    """Activate ``complete_record`` (assembled in ``sources``) under the exclusive install lock.

    Under that lock it first removes whatever an interrupted activation left in ``Staging/``.

    ``hardlink_loose``: stage the record's loose artifacts as hard links to their sources (a
    player install's export cache, ADR 0047) instead of copies. Every staged file, linked or
    copied, is sealed against in-place writes before the staged set is validated; a source this
    volume cannot link is copied. The envelope and catalog are always copied.

    ``rebind_base_content_id``: the Base content id the candidate was built against. Sets are
    keyed by Local content id, which covers the catalog and the loose corpora but not the Base,
    so when the installed Base identity has moved while the corpora have not (a re-bound shipped
    meshrep cache, a Base update with unchanged DATs) a same-content candidate would otherwise be
    answered with the existing set, whose install record still names the previous Base. With the
    id given, an active set built against a different Base is retired -- the whole root cleared,
    under this same lock, after the candidate is complete and before the new set is published --
    and the candidate is activated as the first generation. A runtime or another installer
    holding the root fails the lock before anything is removed.

    A candidate whose content id the active ancestry already names (re-activating an earlier
    set), or one that would take the ancestry past its depth bound, clears the root the same
    way and starts a fresh chain, since a set is immutable and the chain must stay acyclic.

    After a commit that has a backup, every older set is retired (``_retire_locked``): the
    root keeps only the new active set and its last-known-good backup.
    """
    if complete_record.state != install_record.InstallState.COMPLETE:
        _raise("activation requires a Complete install record")
    sources = {name: _extended(path) for name, path in sources.items()}
    _validate_sources(complete_record, sources)

    with exclusive_install_lock(local_root) as root:
        # First, so an interrupted run's leftovers go even when this run stages nothing.
        _remove_stale_staging_locked(root)
        recovery = _recover_locked(root)
        if recovery.outcome == RecoveryOutcome.REPAIR_REQUIRED:
            _raise(recovery.diagnostic)
        if rebind_base_content_id is not None and recovery.active is not None:
            # _recover_locked just validated this set under the same lock.
            _pointer, active_install = _load_pointer(
                root, root / ACTIVE_NAME, validate_artifacts=False)
            if active_install.value["built_against_base_content_id"] != rebind_base_content_id:
                _clear_root_locked(root)
                recovery = _recover_locked(root)
        previous = recovery.active
        content_id = complete_record.value["local_content_id"]
        referenced: frozenset[str] = frozenset()
        if previous is not None:
            if complete_record.value["commit_generation"] <= previous.commit_generation:
                _raise("candidate commit generation is not newer than active")
            if content_id == previous.content_id:
                if before_pointer_commit is not None:
                    before_pointer_commit()
                return ActivationResult(
                    previous, False,
                    recovery.outcome == RecoveryOutcome.ACTIVE_POINTER_RECOVERED,
                    root / previous.value["set_relative_path"],
                )
            links, referenced = _referenced_content_ids(root, previous)
            # The ancestry must stay acyclic and within its depth bound, and a set is
            # immutable, so a candidate that re-activates a set the ancestry still references
            # (switching back to a commit built before) starts a fresh chain: the root is
            # cleared, as for a Base rebind, and the candidate becomes a first-generation
            # record that keeps its commit generation (issue #2610). Retention keeps the chain
            # at two sets, so the depth bound is only a backstop.
            if content_id in referenced or links + 1 >= active_record.MAX_ANCESTRY_DEPTH:
                reason = ("is already in the active ancestry" if content_id in referenced
                          else "would exceed the ancestry depth bound")
                _report(f"content set {content_id[:12]} {reason}; clearing the Local root "
                        "and starting a fresh ancestry chain")
                _clear_root_locked(root)
                previous = None
                referenced = frozenset()

        active_snapshot = (root / ACTIVE_NAME).read_bytes() if (root / ACTIVE_NAME).is_file() else None
        new_active = active_record.ActivePackRecord.create(
            commit_generation=complete_record.value["commit_generation"],
            pack_id=complete_record.value["local_pack_id"],
            content_id=content_id,
            install_record_sha256=hashlib.sha256(complete_record.canonical_json()).digest(),
            previous_content_id=previous.content_id if previous else None,
            previous_generation=previous.commit_generation if previous else None,
        )
        sets_parent = _ensure_directory(root, SETS_NAME)
        final_set = sets_parent / content_id
        if final_set.exists():
            # The candidate is neither the active set nor referenced by any pointer (that started
            # a fresh chain above), so this is an orphan -- an interrupted clear, or an activation
            # that died before its pointer commit, whose install record may name another
            # generation -- not an immutable set to trust: replace it.
            if content_id in referenced:
                _raise("existing content-id set is still referenced by a Local pointer")
            _safe_existing(root, f"{SETS_NAME}/{content_id}")
            if not final_set.is_dir():
                _raise("existing content-id path is not an immutable directory")
            remove_tree(final_set)
        staging_parent = _ensure_directory(root, STAGING_NAME)
        staging = staging_parent / uuid.uuid4().hex
        staging.mkdir()
        linked = (frozenset(entry.relative_name for entry in complete_record.loose)
                  if hardlink_loose else frozenset())
        try:
            _stage_sources(staging, sources, linked)
            incomplete = complete_record.with_state(install_record.InstallState.INCOMPLETE)
            _publish_bytes(staging / install_record.RECORD_NAME, incomplete.canonical_json())
            # The one post-seal validation of the staged set's bytes (ADR 0028 section 9).
            # Files already confirmed sealed and identical in file identity to a prior post-seal
            # validation (same inode, same size, seal intact) skip redundant re-hashing.
            skip_hash = _verified_skip_hash_names(staging, incomplete, linked, trusted_sealed)
            try:
                artifact.validate_artifact_files(staging, incomplete.artifact_table(),
                                                 skip_hash_names=skip_hash)
            except artifact.ArtifactError as exc:
                raise CandidateMismatch(f"staged artifact differs from install record: {exc}") from exc
            incomplete.bind(
                (staging / install_record.ENVELOPE_NAME).read_bytes(),
                (staging / install_record.CATALOG_NAME).read_bytes(),
            )
            _publish_bytes(staging / install_record.RECORD_NAME, complete_record.canonical_json())
            _publish_bytes(
                staging / BOOTSTRAP_RECORD_NAME,
                _bootstrap_record(new_active, complete_record))
            _validate_bootstrap_record(staging, new_active, complete_record)
            _ensure_directory(root, SETS_NAME)
            _replace_write_through(staging, final_set)
        finally:
            # A staging folder still held by a scanner is left for the next run; failing here
            # would hide the activation's own result or error (#9056).
            try:
                if staging.exists():
                    remove_tree(staging)
            except OSError as error:
                _report(f"staging folder {staging} could not be removed ({error}); leaving it")

        current_snapshot = (root / ACTIVE_NAME).read_bytes() if (root / ACTIVE_NAME).is_file() else None
        if current_snapshot != active_snapshot:
            _raise("active pointer changed before commit")

        # Migration cleanup belongs to the same exclusive transaction and runs
        # only after the immutable set is durable, but before active.json commits.
        # An interruption therefore leaves Base-only (and is diagnosed on boot),
        # never an active set plus an auto-mounted fixed-path chunk.
        if before_pointer_commit is not None:
            before_pointer_commit()

        if previous is not None:
            old_backup_path = root / BACKUP_NAME
            if old_backup_path.is_file() and not _is_reparse(old_backup_path):
                try:
                    old_backup = active_record.parse(old_backup_path.read_bytes())
                    _ensure_directory(root, HISTORY_NAME)
                    _publish_bytes(_history_path(root, old_backup), old_backup.canonical_json())
                except ValueError:
                    pass
                except OSError as error:
                    # History is a convenience; an unreadable old backup must not block the commit.
                    _report(f"previous backup {old_backup_path} could not be kept in history ({error})")
            _publish_bytes(old_backup_path, previous.canonical_json())
        _publish_bytes(root / ACTIVE_NAME, new_active.canonical_json())

        # The committed pointer must load; the set's bytes were validated above, under this lock.
        _load_pointer(root, root / ACTIVE_NAME, validate_artifacts=False)
        additional = (previous,) if previous else ()
        _validate_ancestry(root, new_active, complete_record, additional)
        if previous is not None:
            _retire_locked(root, new_active, previous)
        return ActivationResult(
            new_active,
            True,
            recovery.outcome == RecoveryOutcome.ACTIVE_POINTER_RECOVERED,
            final_set,
        )
