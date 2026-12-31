"""Runtime archives of further game data folders without the records the default folder's archives hold
(ADR 0033 section 5, archive format 1.2, #10448).

datpipe writes every archive in full. After a further folder's export this rewrites an archive that repeats
much of the default folder's: its index stays complete, and an entry with flag 1 says that its bytes are in
the base archive, at the offset it gives there. The base is the default folder's file, hard-linked into this
folder as AcAssets/shared/<id>.accontent, so the folder stays complete by itself: a changed or removed
default folder only takes away its own name of that file. The id is from the base's header digest, which
covers its index and data digests, so an older and a newer base can stand side by side.

The export cache's entry of a step with such an output has its fingerprint prefixed: a Setup that does not
know this format takes it for a miss and exports the step in full. The entry keeps the full archive's header,
which is all that is needed to make its bytes again (full_chunks)."""

from __future__ import annotations

import contextlib
import hashlib
import os
import struct
from pathlib import Path

from tools.rendition.activation_v1 import is_sealed, remove_name, replace_name

SHARED_DIRECTORY = "shared"
FINGERPRINT_PREFIX = "shared:"
SUFFIX = ".accontent"
TEMPORARY_SUFFIX = ".sharing"
PRIOR_SUFFIX = ".shared-prior"

_MAGIC = b"ACARCH01"
_SHARED_MINOR = 2
_CONTRACT = (b"mattekar.runtime-content-archive.v1.2;header=256;entry=96;alignment=64;codec=none|lz4-block;"
             b"digest=stored;flags=none|in-base;base=shared")
_IN_BASE = 1
_HEADER_BYTES = 256
_ALIGNMENT = 64
_ENTRY = struct.Struct("<HHIIIQQQII32s16s")
_FLAGS, _OFFSET, _STORED, _RAW, _DIGEST = 1, 5, 6, 7, 10
_CODEC = 4
_CHUNK = 1024 * 1024

# An archive is only worth a second file if that saves this much, and half of it or more.
MINIMUM_SAVING_BYTES = 8 * 1024 * 1024


class SharedArchiveError(ValueError):
    """An archive or its base is damaged or not what its header says."""


def _align(value: int) -> int:
    return (value + _ALIGNMENT - 1) // _ALIGNMENT * _ALIGNMENT


def _read(file, offset: int, count: int) -> bytes:
    file.seek(offset)
    value = file.read(count)
    if len(value) != count:
        raise SharedArchiveError(f"{file.name} ends too early")
    return value


def _hash_range(file, offset: int, count: int) -> bytes:
    digest = hashlib.sha256()
    file.seek(offset)
    while count:
        block = file.read(min(_CHUNK, count))
        if not block:
            raise SharedArchiveError(f"{file.name} ends too early")
        digest.update(block)
        count -= len(block)
    return digest.digest()


def _read_header(file) -> bytes:
    header = _read(file, 0, _HEADER_BYTES)
    if (header[:8] != _MAGIC or struct.unpack_from("<H", header, 8)[0] != 1
            or struct.unpack_from("<II", header, 12) != (_HEADER_BYTES, _ENTRY.size)
            or hashlib.sha256(header[:200]).digest() != header[200:232]
            or struct.unpack_from("<Q", header, 24)[0] != os.fstat(file.fileno()).st_size):
        raise SharedArchiveError(f"{file.name} is not an intact runtime archive")
    return header


def _minor(header: bytes) -> int:
    return struct.unpack_from("<H", header, 10)[0]


def _base_name(base_id: bytes) -> str:
    return f"{SHARED_DIRECTORY}/{base_id[:8].hex()}{SUFFIX}"


def is_shared(path: Path) -> bool:
    """Whether the file says that some of its records are in a base."""
    if SUFFIX not in path.name:
        return False
    with path.open("rb") as file:
        start = file.read(12)
    return start[:8] == _MAGIC and _minor(start) == _SHARED_MINOR


def shared_names(loose_root: Path) -> tuple[str, ...]:
    """The base archives linked into a loose root, by their names relative to it."""
    try:
        return tuple(sorted(f"{SHARED_DIRECTORY}/{path.name}"
                            for path in (Path(loose_root) / SHARED_DIRECTORY).iterdir()
                            if path.suffix == SUFFIX and path.is_file()))
    except (FileNotFoundError, NotADirectoryError):
        return ()


def _index(file, header: bytes) -> list[list]:
    count = struct.unpack_from("<Q", header, 64)[0]
    index = _read(file, _HEADER_BYTES, count * _ENTRY.size)
    if hashlib.sha256(index).digest() != header[136:168]:
        raise SharedArchiveError(f"the index of {file.name} is damaged")
    return [list(fields) for fields in _ENTRY.iter_unpack(index)]


class _Archive:
    """An open archive, with its base when it has one. entries keep the offset to read from."""

    def __init__(self, path: Path, stack: contextlib.ExitStack):
        self.path = Path(path)
        self.file = stack.enter_context(self.path.open("rb"))
        self.header = _read_header(self.file)
        self.base = None
        self.base_name = None
        if _minor(self.header) == _SHARED_MINOR:
            self.base_name = _base_name(self.header[232:256])
            self.base = stack.enter_context((self.path.parent / self.base_name).open("rb"))
            if _read_header(self.base)[200:224] != self.header[232:256]:
                raise SharedArchiveError(f"{self.path.name} belongs to another base")
        elif _minor(self.header) > _SHARED_MINOR:
            raise SharedArchiveError(f"{self.path.name} has a newer format")
        self.entries = _index(self.file, self.header)

    def record(self, entry) -> bytes:
        stored = _read(self.base if entry[_FLAGS] & _IN_BASE else self.file, entry[_OFFSET], entry[_STORED])
        if hashlib.sha256(stored).digest() != entry[_DIGEST]:
            raise SharedArchiveError(f"a record of {self.path.name} is damaged")
        return stored


def _data_offset(count: int) -> int:
    return _align(_HEADER_BYTES + count * _ENTRY.size)


def _full_index(entries) -> tuple[bytes, int]:
    """The index of the archive with every record in it, and its size."""
    end = _data_offset(len(entries))
    index = bytearray()
    for entry in entries:
        offset = _align(end)
        index += _ENTRY.pack(entry[0], 0, *entry[2:_OFFSET], offset, *entry[_OFFSET + 1:])
        end = offset + entry[_STORED]
    return bytes(index), end


def full_bytes(record: dict) -> int:
    """The size of the full archive a cache entry's record describes."""
    return struct.unpack_from("<Q", bytes.fromhex(record["header"]), 24)[0]


def full_chunks(path: Path, record: dict):
    """The bytes datpipe wrote, made again from the rewritten archive and its base."""
    header = bytes.fromhex(record["header"])
    with contextlib.ExitStack() as stack:
        archive = _Archive(path, stack)
        index, end = _full_index(archive.entries)
        if (hashlib.sha256(index).digest() != header[136:168]
                or end != struct.unpack_from("<Q", header, 24)[0]):
            raise SharedArchiveError(f"{path} is not the archive its cache entry describes")
        yield header
        yield index
        position = _HEADER_BYTES + len(index)
        yield bytes(_data_offset(len(archive.entries)) - position)
        position = _data_offset(len(archive.entries))
        for entry in archive.entries:
            yield bytes(_align(position) - position)
            yield archive.record(entry)
            position = _align(position) + entry[_STORED]


def full_sha256(path: Path, record: dict) -> bytes:
    digest = hashlib.sha256()
    for chunk in full_chunks(path, record):
        digest.update(chunk)
    return digest.digest()


def is_intact(path: Path, record: dict, *, verify: bool = False) -> bool:
    """Whether a rewritten archive and its base can be used. Both are read whole when `verify` says so, or
    when one is not sealed; otherwise their headers and sizes do."""
    path = Path(path)
    try:
        with path.open("rb") as file, (path.parent / record["base"]).open("rb") as base:
            headers = _read_header(file), _read_header(base)
            if (_minor(headers[0]) != _SHARED_MINOR or headers[0][200:232].hex() != record["shared"]
                    or _base_name(headers[0][232:256]) != record["base"]
                    or headers[0][232:256] != headers[1][200:224]):
                return False
            for opened, header in zip((file, base), headers):
                if verify or not is_sealed(Path(opened.name)):
                    _index(opened, header)
                    if _hash_range(opened, *struct.unpack_from("<QQ", header, 48)) != header[168:200]:
                        return False
        return True
    except (OSError, ValueError, KeyError, TypeError):
        return False


def bases_usable(loose_root: Path) -> bool:
    """Whether every archive here that shares records has its base. Only headers and sizes are read."""
    try:
        for path in Path(loose_root).glob(f"*{SUFFIX}"):
            if is_shared(path):
                with path.open("rb") as file:
                    base_id = _read_header(file)[232:256]
                with (path.parent / _base_name(base_id)).open("rb") as base:
                    if _read_header(base)[200:224] != base_id:
                        return False
        return True
    except (OSError, ValueError):
        return False


def _link_base(source: Path, target: Path) -> None:
    if target.is_file():
        if os.path.samefile(source, target):
            return
        remove_name(target)
    target.parent.mkdir(exist_ok=True)
    # Under its own name at once: a scanner that opens a new name can refuse to have it renamed.
    os.link(source, target)


def same_bytes(first: Path, second: Path) -> bool:
    """Whether two files hold identical bytes: sizes first, then a chunked compare."""
    if first.stat().st_size != second.stat().st_size:
        return False
    with first.open("rb") as left, second.open("rb") as right:
        while block := left.read(_CHUNK):
            if block != right.read(_CHUNK):
                return False
    return True


def share_archive(path: Path, base: Path, record: dict | None, *, verify: bool = False) -> dict | None:
    """Rewrite one archive against the default folder's. Returns its new cache record, or None when it stays
    as it is: the base is not a full archive, is the one it has already, or holds too little of it."""
    with contextlib.ExitStack() as stack:
        base_archive = _Archive(base, stack)
        base_id = base_archive.header[200:224]
        base_name = _base_name(base_id)
        if base_archive.base is not None:
            return None
        if record is not None and record["base"] == base_name:
            # The default folder may hold the same bytes in another file now: one copy is enough.
            _link_base(base, path.parent / base_name)
            return None
        archive = _Archive(path, stack)
        full_header = bytes.fromhex(record["header"]) if record is not None else archive.header
        held = {(entry[_CODEC], entry[_STORED], entry[_RAW], entry[_DIGEST]): entry[_OFFSET]
                for entry in base_archive.entries}
        total = shared = 0
        end = _data_offset(len(archive.entries))
        index = bytearray()
        own = []
        for entry in archive.entries:
            total += _align(entry[_STORED])
            offset = held.get((entry[_CODEC], entry[_STORED], entry[_RAW], entry[_DIGEST]))
            if offset is not None:
                shared += _align(entry[_STORED])
            else:
                offset = _align(end)
                own.append((entry, offset))
                end = offset + entry[_STORED]
            index += _ENTRY.pack(entry[0], 0 if own and own[-1][0] is entry else _IN_BASE,
                                 *entry[2:_OFFSET], offset, *entry[_OFFSET + 1:])
        if shared < MINIMUM_SAVING_BYTES or shared * 2 < total:
            return None
        region = struct.unpack_from("<QQ", base_archive.header, 48)
        if verify and _hash_range(base_archive.file, *region) != base_archive.header[168:200]:
            raise SharedArchiveError(f"{base} is damaged")
        _link_base(base, path.parent / base_name)

        temporary = path.with_name(path.name + TEMPORARY_SUFFIX)
        remove_name(temporary, missing_ok=True)
        data_offset = _data_offset(len(archive.entries))
        with temporary.open("xb") as out:
            out.write(bytes(_HEADER_BYTES) + index)
            out.write(bytes(data_offset - _HEADER_BYTES - len(index)))
            data = hashlib.sha256()
            position = data_offset
            for entry, offset in own:
                block = bytes(offset - position) + archive.record(entry)
                data.update(block)
                out.write(block)
                position = offset + entry[_STORED]
            header = bytearray(full_header)
            struct.pack_into("<H", header, 10, _SHARED_MINOR)
            struct.pack_into("<Q", header, 24, position)
            struct.pack_into("<Q", header, 56, position - data_offset)
            header[104:136] = hashlib.sha256(_CONTRACT).digest()
            header[136:168] = hashlib.sha256(index).digest()
            header[168:200] = data.digest()
            header[200:232] = hashlib.sha256(header[:200]).digest()
            header[232:256] = base_id
            out.seek(0)
            out.write(header)
            out.flush()
            os.fsync(out.fileno())
    # An installed version that links the same bytes already goes on sharing them with the cache.
    prior = path.with_name(path.name + PRIOR_SUFFIX)
    if prior.is_file() and same_bytes(prior, temporary):
        remove_name(temporary)
        temporary = prior
    replace_name(temporary, path)
    return {"base": base_name, "header": full_header.hex(), "shared": header[200:232].hex()}


def share_outputs(entries: dict, loose_root: Path, default_loose_root: Path, save, *,
                  verify: bool = False) -> int:
    """Rewrite what the export cache's `entries` hold against the default folder's archives. `save` stores the
    entries after each one, so a stopped run keeps what it did. An archive that cannot be rewritten stays full.
    Returns how many were rewritten."""
    loose_root = Path(loose_root)
    done = 0
    for entry in entries.values():
        for row in entry["outputs"]:
            path = Path(row["path"])
            base = Path(default_loose_root) / path.name
            if path.suffix != SUFFIX or path.parent != loose_root or not base.is_file():
                continue
            try:
                before = path.stat().st_size
                made = share_archive(path, base, entry.get("shared", {}).get(str(path)), verify=verify)
                if made is None:
                    continue
                status = path.stat()
            except (OSError, ValueError) as error:
                print(f"[cookless] {path.name} is not shared with the default folder: "
                      f"{type(error).__name__}: {error}", flush=True)
                continue
            row.update(bytes=status.st_size, mtime_ns=status.st_mtime_ns)
            entry["shared"] = {**entry.get("shared", {}), str(path): made}
            if not entry["fingerprint"].startswith(FINGERPRINT_PREFIX):
                entry["fingerprint"] = FINGERPRINT_PREFIX + entry["fingerprint"]
            save()
            done += 1
            print(f"[cookless] {path.name} shares the default folder's records: "
                  f"{before / 1e6:.0f} -> {status.st_size / 1e6:.0f} MB", flush=True)
    return done


def entry_fingerprint(entry: dict, fingerprint: str) -> str:
    """What a cache entry of a step with this fingerprint says, by whether its outputs share records."""
    return (FINGERPRINT_PREFIX if entry.get("shared") else "") + fingerprint


def shared_records(entries: dict) -> dict[Path, dict]:
    """The cache records of every rewritten archive, by path."""
    return {Path(path): record for entry in entries.values() if isinstance(entry, dict)
            for path, record in (entry.get("shared") or {}).items()}


def remove_unused(entries: dict, loose_root: Path) -> None:
    """Take away the bases no archive names any more, and what a stopped run left."""
    loose_root = Path(loose_root)
    used = {record["base"] for record in shared_records(entries).values()}
    leftovers = [loose_root / name for name in shared_names(loose_root) if name not in used]
    leftovers += [path for suffix in (TEMPORARY_SUFFIX, PRIOR_SUFFIX) for path in loose_root.glob(f"*{SUFFIX}{suffix}")]
    for path in leftovers:
        try:
            remove_name(path)
        except OSError as error:
            print(f"[cookless] {path} stays for now ({error})", flush=True)
