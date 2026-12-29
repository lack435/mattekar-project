"""ADR 0028 P1 recoverable two-file settings transaction reference."""

from __future__ import annotations

import hashlib
import os
import stat
import shutil
import uuid
from contextlib import contextmanager
from dataclasses import dataclass, replace
from enum import Enum
from pathlib import Path, PurePosixPath

from tools.rendition import strict_json


SCHEMA = "mattekar.settings-apply.v1"
VERSION = 1
JOURNAL_NAME = "MattekarSettingsApplyV1.json"
LOCK_NAME = "MattekarSettingsApplyV1.lock"
WORK_DIRECTORY = "MattekarSettingsApplyV1"
GAME_USER_NAME = "GameUserSettings.ini"
MATTEKAR_USER_NAME = "MattekarUser.ini"
MAX_SETTINGS_FILE_BYTES = 1024 * 1024
MAX_JOURNAL_BYTES = 1024 * 1024
MAX_QUARANTINE_SETS = 2
ZERO_SHA256 = "0" * 64


class SettingsApplyError(RuntimeError):
    """A settings pair or journal cannot be trusted or committed."""


class InjectedCrash(SettingsApplyError):
    """A deterministic crash point stopped a transaction without cleanup."""


class Phase(str, Enum):
    PREPARED = "Prepared"
    FILES_REPLACED = "FilesReplaced"
    COMMITTED = "Committed"


class CommittedPair(str, Enum):
    NONE = "None"
    CANDIDATE = "Candidate"
    BASELINE = "Baseline"


@dataclass(frozen=True)
class FileRef:
    path: str
    exists: bool
    bytes: int
    sha256: str

    def to_json(self):
        return {
            "bytes": self.bytes,
            "exists": self.exists,
            "path": self.path,
            "sha256": self.sha256,
        }


@dataclass(frozen=True)
class PairRef:
    game_user: FileRef
    mattekar_user: FileRef

    def to_json(self):
        return {
            "game_user": self.game_user.to_json(),
            "mattekar_user": self.mattekar_user.to_json(),
        }


@dataclass(frozen=True)
class SettingsApplyRecord:
    transaction_id: int
    settings_commit_generation: int
    phase: Phase
    committed_pair: CommittedPair
    baseline: PairRef
    backup: PairRef
    candidate: PairRef

    def body_json(self):
        return {
            "backup": self.backup.to_json(),
            "baseline": self.baseline.to_json(),
            "candidate": self.candidate.to_json(),
            "committed_pair": self.committed_pair.value,
            "phase": self.phase.value,
            "schema": SCHEMA,
            "settings_commit_generation": self.settings_commit_generation,
            "transaction_id": self.transaction_id,
            "version": VERSION,
        }

    def checksum(self):
        encoded = strict_json.canonical_bytes(
            self.body_json(), max_bytes=MAX_JOURNAL_BYTES,
            label="settings apply checksum preimage",
        )
        return hashlib.sha256(encoded).hexdigest()

    def to_json(self):
        result = self.body_json()
        result["checksum"] = self.checksum()
        return result


@dataclass(frozen=True)
class RecoveryResult:
    outcome: str
    record: SettingsApplyRecord | None
    reported_corruption: bool


def _normalized_relative(value, label):
    if not isinstance(value, str) or not value:
        raise SettingsApplyError(f"{label} is not bounded ASCII text")
    try:
        encoded = value.encode("ascii", "strict")
    except UnicodeEncodeError as exc:
        raise SettingsApplyError(f"{label} is not bounded ASCII text") from exc
    if len(encoded) > 240:
        raise SettingsApplyError(f"{label} is not bounded ASCII text")
    if "\\" in value or ":" in value or value.startswith("/"):
        raise SettingsApplyError(f"{label} is not a normalized relative path")
    path = PurePosixPath(value)
    if any(part in ("", ".", "..") for part in path.parts) or str(path) != value:
        raise SettingsApplyError(f"{label} is not a normalized relative path")
    return value


def _sha256(data):
    return hashlib.sha256(data).hexdigest()


def _file_ref(path, data=None):
    _normalized_relative(path, "settings file path")
    if data is None:
        return FileRef(path, False, 0, ZERO_SHA256)
    if not isinstance(data, bytes) or len(data) > MAX_SETTINGS_FILE_BYTES:
        raise SettingsApplyError("settings file bytes exceed the v1 bound")
    return FileRef(path, True, len(data), _sha256(data))


def _pair_paths(transaction_id, kind):
    prefix = f"{WORK_DIRECTORY}/{transaction_id:020d}"
    return (
        f"{prefix}/{GAME_USER_NAME}.{kind}",
        f"{prefix}/{MATTEKAR_USER_NAME}.{kind}",
    )


def _read_bounded(path, maximum, label):
    try:
        info = path.stat()
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise SettingsApplyError(f"{label} is not a regular file: {path}")
    if info.st_size > maximum:
        raise SettingsApplyError(f"{label} exceeds the v1 bound: {path}")
    with path.open("rb") as handle:
        data = handle.read(maximum + 1)
    if len(data) > maximum:
        raise SettingsApplyError(f"{label} exceeds the v1 bound: {path}")
    return data


def _read_optional(path):
    return _read_bounded(path, MAX_SETTINGS_FILE_BYTES, "settings file")


def _read_journal(path):
    return _read_bounded(path, MAX_JOURNAL_BYTES, "settings apply journal")


def _read_active_pair(root):
    return (
        _read_optional(root / GAME_USER_NAME),
        _read_optional(root / MATTEKAR_USER_NAME),
    )


def _pair_ref(paths, values):
    return PairRef(_file_ref(paths[0], values[0]), _file_ref(paths[1], values[1]))


def _active_ref(values):
    return _pair_ref((GAME_USER_NAME, MATTEKAR_USER_NAME), values)


def _require_file_ref(value, label):
    strict_json.require_members(value, ("bytes", "exists", "path", "sha256"), label)
    path = _normalized_relative(value["path"], f"{label} path")
    exists = value["exists"]
    if not isinstance(exists, bool):
        raise SettingsApplyError(f"{label} exists is not boolean")
    byte_count = strict_json.uint(value["bytes"], f"{label} bytes", MAX_SETTINGS_FILE_BYTES)
    digest = value["sha256"]
    try:
        strict_json.hex32(digest, f"{label} sha256")
    except strict_json.StrictJsonError as exc:
        raise SettingsApplyError(str(exc)) from exc
    if not exists and (byte_count != 0 or digest != ZERO_SHA256):
        raise SettingsApplyError(f"{label} missing-file identity is noncanonical")
    return FileRef(path, exists, byte_count, digest)


def _require_pair(value, label):
    strict_json.require_members(value, ("game_user", "mattekar_user"), label)
    return PairRef(
        _require_file_ref(value["game_user"], f"{label} game_user"),
        _require_file_ref(value["mattekar_user"], f"{label} mattekar_user"),
    )


def parse_record(data):
    try:
        value = strict_json.loads(data, max_bytes=MAX_JOURNAL_BYTES)
        strict_json.require_members(value, (
            "backup", "baseline", "candidate", "checksum", "committed_pair",
            "phase", "schema", "settings_commit_generation", "transaction_id",
            "version",
        ), "settings apply record")
    except strict_json.StrictJsonError as exc:
        raise SettingsApplyError(str(exc)) from exc
    if value["schema"] != SCHEMA or value["version"] != VERSION:
        raise SettingsApplyError("settings apply schema/version is unsupported")
    try:
        phase = Phase(value["phase"])
        committed_pair = CommittedPair(value["committed_pair"])
    except (TypeError, ValueError) as exc:
        raise SettingsApplyError("settings apply phase/pair is unknown") from exc
    try:
        transaction_id = strict_json.uint(
            value["transaction_id"], "settings transaction id", strict_json.U64_MAX)
        generation = strict_json.uint(
            value["settings_commit_generation"], "settings commit generation",
            strict_json.U64_MAX)
        baseline = _require_pair(value["baseline"], "baseline pair")
        backup = _require_pair(value["backup"], "backup pair")
        candidate = _require_pair(value["candidate"], "candidate pair")
    except strict_json.StrictJsonError as exc:
        raise SettingsApplyError(str(exc)) from exc
    if transaction_id == 0 or generation == 0:
        raise SettingsApplyError("settings transaction ids and generations start at one")
    record = SettingsApplyRecord(
        transaction_id,
        generation,
        phase,
        committed_pair,
        baseline,
        backup,
        candidate,
    )
    expected_paths = _pair_paths(transaction_id, "backup")
    if (record.backup.game_user.path, record.backup.mattekar_user.path) != expected_paths:
        raise SettingsApplyError("backup paths do not match the transaction id")
    expected_paths = _pair_paths(transaction_id, "candidate")
    if (record.candidate.game_user.path, record.candidate.mattekar_user.path) != expected_paths:
        raise SettingsApplyError("candidate paths do not match the transaction id")
    if (record.baseline.game_user.path, record.baseline.mattekar_user.path) != (
            GAME_USER_NAME, MATTEKAR_USER_NAME):
        raise SettingsApplyError("baseline paths are not the fixed active pair")
    for baseline, backup in (
            (record.baseline.game_user, record.backup.game_user),
            (record.baseline.mattekar_user, record.backup.mattekar_user)):
        if (baseline.exists, baseline.bytes, baseline.sha256) != (
                backup.exists, backup.bytes, backup.sha256):
            raise SettingsApplyError("baseline and backup identities disagree")
    if phase == Phase.COMMITTED and committed_pair == CommittedPair.NONE:
        raise SettingsApplyError("a committed journal must name its committed pair")
    if phase != Phase.COMMITTED and committed_pair != CommittedPair.NONE:
        raise SettingsApplyError("an incomplete journal cannot name a committed pair")
    if value["checksum"] != record.checksum():
        raise SettingsApplyError("settings apply checksum mismatch")
    return record


def encode_record(record):
    return strict_json.canonical_bytes(
        record.to_json(), max_bytes=MAX_JOURNAL_BYTES, label="settings apply record")


def _publish_record(root, record):
    path = root / JOURNAL_NAME
    strict_json.publish(
        path, record.to_json(), max_bytes=MAX_JOURNAL_BYTES,
        label="settings apply record",
    )
    with path.open("r+b") as handle:
        os.fsync(handle.fileno())
    _sync_directory(path.parent)


def _sync_directory(path):
    if os.name == "nt":
        return
    flags = os.O_RDONLY | getattr(os, "O_DIRECTORY", 0)
    descriptor = os.open(path, flags)
    try:
        os.fsync(descriptor)
    finally:
        os.close(descriptor)


def _ensure_directory(path):
    if path.is_dir():
        return
    _ensure_directory(path.parent)
    path.mkdir(exist_ok=True)
    _sync_directory(path.parent)


def _atomic_write(path, data):
    _ensure_directory(path.parent)
    temp = path.with_name(f"{path.name}.{os.getpid()}.{uuid.uuid4().hex}.tmp")
    try:
        with temp.open("xb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temp, path)
        _sync_directory(path.parent)
    finally:
        try:
            temp.unlink()
        except FileNotFoundError:
            pass


def _materialize(root, ref, data):
    path = root / ref.path
    if not ref.exists:
        try:
            path.unlink()
            _sync_directory(path.parent)
        except FileNotFoundError:
            pass
        return
    if data is None or len(data) != ref.bytes or _sha256(data) != ref.sha256:
        raise SettingsApplyError("materialized bytes do not match their file identity")
    _atomic_write(path, data)


def _matches_file(root, ref):
    try:
        data = _read_optional(root / ref.path)
    except (OSError, SettingsApplyError):
        return False
    if not ref.exists:
        return data is None
    return data is not None and len(data) == ref.bytes and _sha256(data) == ref.sha256


def _matches_pair(root, pair):
    return _matches_file(root, pair.game_user) and _matches_file(root, pair.mattekar_user)


def _active_matches(root, pair):
    active = PairRef(
        replace(pair.game_user, path=GAME_USER_NAME),
        replace(pair.mattekar_user, path=MATTEKAR_USER_NAME),
    )
    return _matches_pair(root, active)


def _load_pair(root, pair):
    values = []
    for ref in (pair.game_user, pair.mattekar_user):
        value = _read_optional(root / ref.path)
        if ref.exists and (value is None or len(value) != ref.bytes or _sha256(value) != ref.sha256):
            raise SettingsApplyError("retained settings pair is corrupt")
        if not ref.exists and value is not None:
            raise SettingsApplyError("retained settings pair has an unexpected file")
        values.append(value)
    return tuple(values)


def _install_active(root, source_pair, failpoint=None):
    values = _load_pair(root, source_pair)
    for index, (name, ref, data) in enumerate(zip(
            (GAME_USER_NAME, MATTEKAR_USER_NAME),
            (source_pair.game_user, source_pair.mattekar_user), values)):
        active = root / name
        if ref.exists:
            _atomic_write(active, data)
        else:
            try:
                active.unlink()
                _sync_directory(active.parent)
            except FileNotFoundError:
                pass
        if index == 0:
            _crash(failpoint, "after_recovery_first_replace")
        else:
            _crash(failpoint, "after_recovery_second_replace")


def _next_transaction_id(root, minimum=0):
    maximum = minimum
    work = root / WORK_DIRECTORY
    if work.is_dir():
        for entry in work.iterdir():
            if (entry.is_dir() and len(entry.name) == 20 and
                    entry.name.isascii() and entry.name.isdigit()):
                maximum = max(maximum, int(entry.name))
    journal_data = _read_journal(root / JOURNAL_NAME)
    if journal_data is not None:
        try:
            maximum = max(maximum, parse_record(journal_data).transaction_id)
        except SettingsApplyError:
            pass
    if maximum >= strict_json.U64_MAX:
        raise SettingsApplyError("settings transaction id exhausted")
    return maximum + 1


def _cleanup_old_transactions(root, keep_transaction_id):
    work = root / WORK_DIRECTORY
    if not work.is_dir():
        return
    keep = f"{keep_transaction_id:020d}"
    for entry in work.iterdir():
        if entry.is_dir() and entry.name != keep:
            shutil.rmtree(entry)
            _sync_directory(work)


@contextmanager
def writer_lock(root):
    root.mkdir(parents=True, exist_ok=True)
    path = root / LOCK_NAME
    handle = path.open("a+b")
    acquired = False
    try:
        if os.name == "nt":
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX)
        acquired = True
        # Only once locked: writing first fails while another caller holds the byte (#10239), as an
        # older version still does until the file has one.
        if os.name == "nt" and os.fstat(handle.fileno()).st_size == 0:
            handle.write(b"\0")
            handle.flush()
        yield
    finally:
        if acquired and os.name == "nt":
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
        elif acquired:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_UN)
        handle.close()


def _crash(failpoint, expected):
    if failpoint == expected:
        raise InjectedCrash(f"injected crash at {expected}")


def _validate_candidate_pair(game_user, mattekar_user):
    if not isinstance(game_user, bytes) or not isinstance(mattekar_user, bytes):
        raise SettingsApplyError("candidate settings must be byte strings")
    if not game_user or not mattekar_user:
        raise SettingsApplyError("candidate settings files must be nonempty")
    if len(game_user) > MAX_SETTINGS_FILE_BYTES or len(mattekar_user) > MAX_SETTINGS_FILE_BYTES:
        raise SettingsApplyError("candidate settings file exceeds the v1 bound")


def _commit_locked(
        root, game_user, mattekar_user, generation, failpoint=None,
        minimum_transaction_id=0):
    try:
        generation = strict_json.uint(
            generation, "settings commit generation", strict_json.U64_MAX)
    except strict_json.StrictJsonError as exc:
        raise SettingsApplyError(str(exc)) from exc
    if generation == 0:
        raise SettingsApplyError("settings commit generations start at one")
    _validate_candidate_pair(game_user, mattekar_user)
    transaction_id = _next_transaction_id(root, minimum_transaction_id)
    baseline_values = _read_active_pair(root)
    if (baseline_values[0] is None) != (baseline_values[1] is None):
        raise SettingsApplyError("active settings baseline is an incomplete pair")
    baseline = _active_ref(baseline_values)
    backup_paths = _pair_paths(transaction_id, "backup")
    candidate_paths = _pair_paths(transaction_id, "candidate")
    backup = _pair_ref(backup_paths, baseline_values)
    candidate_values = (game_user, mattekar_user)
    candidate = _pair_ref(candidate_paths, candidate_values)
    for ref, data in zip((backup.game_user, backup.mattekar_user), baseline_values):
        _materialize(root, ref, data)
    for ref, data in zip((candidate.game_user, candidate.mattekar_user), candidate_values):
        _materialize(root, ref, data)
    record = SettingsApplyRecord(
        transaction_id, generation, Phase.PREPARED, CommittedPair.NONE,
        baseline, backup, candidate,
    )
    _publish_record(root, record)
    _crash(failpoint, "after_prepared")
    _atomic_write(root / GAME_USER_NAME, game_user)
    _crash(failpoint, "after_first_replace")
    _atomic_write(root / MATTEKAR_USER_NAME, mattekar_user)
    _crash(failpoint, "after_second_replace")
    record = replace(record, phase=Phase.FILES_REPLACED)
    _publish_record(root, record)
    _crash(failpoint, "after_files_replaced")
    if not _active_matches(root, candidate):
        raise SettingsApplyError("active files do not match the candidate pair")
    record = replace(
        record, phase=Phase.COMMITTED, committed_pair=CommittedPair.CANDIDATE)
    _publish_record(root, record)
    _cleanup_old_transactions(root, transaction_id)
    _crash(failpoint, "after_committed")
    return record


def commit_pair(root, game_user, mattekar_user, generation, failpoint=None):
    root = Path(root)
    with writer_lock(root):
        journal = root / JOURNAL_NAME
        if journal.exists():
            journal_data = _read_journal(journal)
            record = parse_record(journal_data)
            expected = record.candidate if record.committed_pair == CommittedPair.CANDIDATE \
                else record.baseline
            if record.phase != Phase.COMMITTED or not _active_matches(root, expected):
                raise SettingsApplyError("startup recovery must resolve the previous journal first")
            if generation <= record.settings_commit_generation:
                if record.settings_commit_generation >= strict_json.U64_MAX:
                    raise SettingsApplyError("settings commit generation is exhausted")
                generation = record.settings_commit_generation + 1
        return _commit_locked(root, game_user, mattekar_user, generation, failpoint)


def rebaseline_and_commit_pair(
        root, game_user, mattekar_user, generation, failpoint=None):
    root = Path(root)
    _validate_candidate_pair(game_user, mattekar_user)
    with writer_lock(root):
        journal = root / JOURNAL_NAME
        if not journal.exists():
            raise SettingsApplyError("only a valid committed journal may be re-baselined")
        record = parse_record(_read_journal(journal))
        if record.phase != Phase.COMMITTED:
            raise SettingsApplyError("only a valid committed journal may be re-baselined")
        if generation <= record.settings_commit_generation:
            if record.settings_commit_generation >= strict_json.U64_MAX:
                raise SettingsApplyError("settings commit generation is exhausted")
            generation = record.settings_commit_generation + 1
        active = _read_active_pair(root)
        if (active[0] is None) != (active[1] is None):
            if active[0] is None:
                _atomic_write(root / GAME_USER_NAME, game_user)
            else:
                _atomic_write(root / MATTEKAR_USER_NAME, mattekar_user)
            _crash(failpoint, "after_rebaseline_peer_fill")
        return _commit_locked(
            root, game_user, mattekar_user, generation, failpoint,
            minimum_transaction_id=record.transaction_id,
        )


def _quarantine(root, transaction_id, names=(GAME_USER_NAME, MATTEKAR_USER_NAME, JOURNAL_NAME)):
    base_suffix = str(transaction_id) if transaction_id else "corrupt"
    suffix = base_suffix
    discriminator = 0
    all_names = (GAME_USER_NAME, MATTEKAR_USER_NAME, JOURNAL_NAME)
    while any((root / f"{name}.quarantine.{suffix}").exists() for name in all_names):
        discriminator += 1
        suffix = f"{base_suffix}.{discriminator}"
    moved = False
    for name in names:
        source = root / name
        if source.exists():
            destination = root / f"{name}.quarantine.{suffix}"
            os.replace(source, destination)
            os.utime(destination, None)
            _sync_directory(root)
            moved = True
    if moved:
        _cleanup_quarantine(root, suffix)
    return suffix


def _quarantine_suffix(name):
    for source_name in (GAME_USER_NAME, MATTEKAR_USER_NAME, JOURNAL_NAME):
        prefix = f"{source_name}.quarantine."
        if not name.startswith(prefix):
            continue
        suffix = name[len(prefix):]
        parts = suffix.split(".")
        if len(parts) not in (1, 2):
            return None
        if parts[0] != "corrupt" and not (
                parts[0].isascii() and parts[0].isdigit()):
            return None
        if len(parts) == 2 and not (
                parts[1].isascii() and parts[1].isdigit()):
            return None
        return suffix
    return None


def _cleanup_quarantine(root, protect_suffix):
    groups = {}
    for entry in root.iterdir():
        suffix = _quarantine_suffix(entry.name)
        if suffix is None or not entry.is_file():
            continue
        groups.setdefault(suffix, []).append(entry)
    if len(groups) <= MAX_QUARANTINE_SETS:
        return
    def order(suffix):
        parts = suffix.split(".")
        base = -1 if parts[0] == "corrupt" else int(parts[0])
        discriminator = int(parts[1]) if len(parts) == 2 else 0
        modified = max(path.stat().st_mtime_ns for path in groups[suffix])
        return modified, base, discriminator
    newest = sorted(
        groups,
        key=order,
        reverse=True,
    )
    keep_ordered = [protect_suffix] if protect_suffix in groups else []
    keep_ordered.extend(
        suffix for suffix in newest if suffix != protect_suffix)
    keep = set(keep_ordered[:MAX_QUARANTINE_SETS])
    for suffix, paths in groups.items():
        if suffix in keep:
            continue
        for path in paths:
            path.unlink()
            _sync_directory(root)


def _repair_defaults(root, defaults, transaction_id, generation, reason):
    _validate_candidate_pair(defaults[0], defaults[1])
    _quarantine(root, transaction_id)
    record = _commit_locked(
        root, defaults[0], defaults[1], generation,
        minimum_transaction_id=transaction_id)
    return RecoveryResult(reason, record, True)


def _recovery_active_state(root):
    try:
        values = _read_active_pair(root)
    except (OSError, SettingsApplyError):
        return "invalid", (None, None)
    if values == (None, None):
        return "absent", values
    if (values[0] is None) != (values[1] is None):
        return "incomplete", values
    if values[0] == b"" or values[1] == b"":
        return "invalid", values
    return "complete", values


def _orphaned_transaction_pair(root):
    work = root / WORK_DIRECTORY
    if not work.is_dir():
        return 0, None, None
    transaction_ids = []
    for entry in work.iterdir():
        if (entry.is_dir() and len(entry.name) == 20 and
                entry.name.isascii() and entry.name.isdigit()):
            transaction_ids.append(int(entry.name))
    if not transaction_ids:
        return 0, None, None
    maximum = max(transaction_ids)
    active_state, active = _recovery_active_state(root)
    candidate_paths = _pair_paths(maximum, "candidate")
    try:
        candidate = (
            _read_optional(root / candidate_paths[0]),
            _read_optional(root / candidate_paths[1]),
        )
    except (OSError, SettingsApplyError):
        candidate = (None, None)
    if (active_state == "complete" and candidate[0] and candidate[1] and
            active == candidate):
        return maximum, "candidate", active
    backup_paths = _pair_paths(maximum, "backup")
    try:
        backup = (
            _read_optional(root / backup_paths[0]),
            _read_optional(root / backup_paths[1]),
        )
    except (OSError, SettingsApplyError):
        backup = (None, None)
    if backup[0] and backup[1]:
        return maximum, "backup", backup
    return maximum, None, None


def _repair_pair(root, pair, transaction_id, generation, reason):
    _validate_candidate_pair(pair[0], pair[1])
    _quarantine(root, transaction_id)
    record = _commit_locked(
        root, pair[0], pair[1], generation,
        minimum_transaction_id=transaction_id)
    return RecoveryResult(reason, record, True)


def _republish_pair(root, pair, transaction_id, generation, reason):
    _validate_candidate_pair(pair[0], pair[1])
    if (root / JOURNAL_NAME).exists():
        _quarantine(root, transaction_id, names=(JOURNAL_NAME,))
    record = _commit_locked(
        root, pair[0], pair[1], generation,
        minimum_transaction_id=transaction_id)
    return RecoveryResult(reason, record, True)


def _complete_unjournaled_pair(root, active, defaults):
    completed = (
        active[0] if active[0] is not None else defaults[0],
        active[1] if active[1] is not None else defaults[1],
    )
    try:
        _validate_candidate_pair(completed[0], completed[1])
    except SettingsApplyError:
        return _repair_defaults(
            root, defaults, 0, 1, "incomplete_unjournaled_pair_defaults")
    if active[0] is None:
        _atomic_write(root / GAME_USER_NAME, completed[0])
    if active[1] is None:
        _atomic_write(root / MATTEKAR_USER_NAME, completed[1])
    record = _commit_locked(root, completed[0], completed[1], 1)
    return RecoveryResult("completed_unjournaled_pair", record, False)


def recover(root, default_game_user, default_mattekar_user, failpoint=None):
    root = Path(root)
    defaults = (default_game_user, default_mattekar_user)
    _validate_candidate_pair(defaults[0], defaults[1])
    with writer_lock(root):
        journal = root / JOURNAL_NAME
        if not journal.exists():
            orphaned_transaction_id, orphaned_kind, orphaned_pair = \
                _orphaned_transaction_pair(root)
            if orphaned_transaction_id:
                if orphaned_pair is not None:
                    reason = "orphaned_transaction_republished_candidate" \
                        if orphaned_kind == "candidate" \
                        else "orphaned_transaction_restored_backup"
                    repair = _republish_pair if orphaned_kind == "candidate" \
                        else _repair_pair
                    return repair(
                        root, orphaned_pair, orphaned_transaction_id, 1, reason)
                return _repair_defaults(
                    root, defaults, orphaned_transaction_id, 1,
                    "orphaned_transaction_defaults")
            active_state, active = _recovery_active_state(root)
            if active_state == "incomplete":
                return _complete_unjournaled_pair(root, active, defaults)
            if active_state == "invalid":
                return _repair_defaults(
                    root, defaults, 0, 1, "incomplete_unjournaled_pair_defaults")
            return RecoveryResult("no_journal", None, False)
        try:
            journal_data = _read_journal(journal)
            record = parse_record(journal_data)
        except (OSError, SettingsApplyError):
            orphaned_transaction_id, orphaned_kind, orphaned_pair = \
                _orphaned_transaction_pair(root)
            if orphaned_transaction_id:
                if orphaned_pair is not None:
                    reason = "invalid_journal_republished_orphaned_candidate" \
                        if orphaned_kind == "candidate" \
                        else "invalid_journal_restored_orphaned_backup"
                    repair = _republish_pair if orphaned_kind == "candidate" \
                        else _repair_pair
                    return repair(
                        root, orphaned_pair, orphaned_transaction_id, 1, reason)
                return _repair_defaults(
                    root, defaults, orphaned_transaction_id, 1,
                    "invalid_journal_defaults")
            active_state, active = _recovery_active_state(root)
            if active_state == "complete":
                _quarantine(root, 0, names=(JOURNAL_NAME,))
                record = _commit_locked(root, active[0], active[1], 1)
                return RecoveryResult("invalid_journal_active_preserved", record, True)
            return _repair_defaults(root, defaults, 0, 1, "invalid_journal_defaults")
        candidate_matches = _active_matches(root, record.candidate)
        baseline_matches = _active_matches(root, record.baseline)
        backup_matches = _matches_pair(root, record.backup)
        if record.phase != Phase.COMMITTED:
            if candidate_matches:
                committed = replace(
                    record, phase=Phase.COMMITTED,
                    committed_pair=CommittedPair.CANDIDATE)
                _publish_record(root, committed)
                _cleanup_old_transactions(root, record.transaction_id)
                return RecoveryResult("completed_candidate", committed, False)
            if backup_matches:
                _install_active(root, record.backup, failpoint)
                committed = replace(
                    record, phase=Phase.COMMITTED,
                    committed_pair=CommittedPair.BASELINE)
                _publish_record(root, committed)
                _cleanup_old_transactions(root, record.transaction_id)
                return RecoveryResult("restored_baseline", committed, False)
            if record.settings_commit_generation >= strict_json.U64_MAX:
                raise SettingsApplyError("settings commit generation exhausted during recovery")
            return _repair_defaults(
                root, defaults, record.transaction_id,
                record.settings_commit_generation + 1,
                "incomplete_pair_defaults",
            )
        expected = record.candidate if record.committed_pair == CommittedPair.CANDIDATE \
            else record.baseline
        if _active_matches(root, expected):
            _cleanup_old_transactions(root, record.transaction_id)
            return RecoveryResult("validated_committed", record, False)
        if baseline_matches:
            committed = replace(record, committed_pair=CommittedPair.BASELINE)
            _publish_record(root, committed)
            _cleanup_old_transactions(root, record.transaction_id)
            return RecoveryResult("committed_baseline_reclassified", committed, True)
        active_state, active = _recovery_active_state(root)
        if active_state == "complete":
            if record.settings_commit_generation >= strict_json.U64_MAX:
                raise SettingsApplyError(
                    "settings commit generation exhausted during recovery")
            return _republish_pair(
                root, active, record.transaction_id,
                record.settings_commit_generation + 1,
                "committed_active_preserved",
            )
        if backup_matches:
            _install_active(root, record.backup, failpoint)
            committed = replace(record, committed_pair=CommittedPair.BASELINE)
            _publish_record(root, committed)
            _cleanup_old_transactions(root, record.transaction_id)
            return RecoveryResult("committed_corruption_restored_baseline", committed, True)
        if record.settings_commit_generation >= strict_json.U64_MAX:
            raise SettingsApplyError("settings commit generation exhausted during recovery")
        return _repair_defaults(
            root, defaults, record.transaction_id,
            record.settings_commit_generation + 1,
            "committed_corruption_defaults",
        )
