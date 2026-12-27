"""Canonical ADR 0028 v1 payload-artifact table and portable path rules."""

from __future__ import annotations

import re
import stat
import struct
from dataclasses import dataclass
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.rendition import tier_files_v1 as tier_files


MAX_ARTIFACTS = 262_144
MAX_ARTIFACT_NAME_BYTES = 240
MAX_LOOSE_ARTIFACT_BYTES = 16 * 1024 * 1024 * 1024
_PORTABLE_PATH = re.compile(r"[A-Za-z0-9._/-]+\Z")


class ArtifactError(ValueError):
    """An artifact row cannot enter the immutable v1 payload table."""


def normalized_relative_name(value: str) -> str:
    if not isinstance(value, str):
        raise ArtifactError("artifact name is not text")
    try:
        encoded = value.encode("ascii")
    except UnicodeEncodeError as exc:
        raise ArtifactError("artifact name is outside the portable ASCII subset") from exc
    if (not encoded or len(encoded) > MAX_ARTIFACT_NAME_BYTES or
            _PORTABLE_PATH.fullmatch(value) is None or value.startswith(("/", "\\")) or
            "\\" in value or ":" in value):
        raise ArtifactError("artifact name is absolute, excessive, or nonportable")
    segments = value.split("/")
    if any(not segment or segment in {".", ".."} or segment.endswith((".", " "))
           for segment in segments):
        raise ArtifactError("artifact name has an empty, traversal, or trailing-dot segment")
    return value


@dataclass(frozen=True)
class ArtifactEntry:
    relative_name: str
    bytes: int
    sha256: bytes

    def validate(self) -> None:
        normalized_relative_name(self.relative_name)
        if not isinstance(self.bytes, int) or isinstance(self.bytes, bool) or not 0 <= self.bytes <= 0xFFFFFFFFFFFFFFFF:
            raise ArtifactError("artifact byte length is outside uint64")
        if not isinstance(self.sha256, bytes) or len(self.sha256) != 32:
            raise ArtifactError("artifact SHA-256 must be 32 bytes")

    def canonical_bytes(self) -> bytes:
        self.validate()
        name = self.relative_name.encode("ascii")
        return struct.pack("<I", len(name)) + name + struct.pack("<Q", self.bytes) + self.sha256


@dataclass(frozen=True)
class ArtifactTable:
    role: catalog.PackRole
    containers: tuple[ArtifactEntry, ...] = ()
    loose: tuple[ArtifactEntry, ...] = ()

    def validate(self) -> None:
        if not isinstance(self.role, catalog.PackRole):
            raise ArtifactError("artifact table has an unknown role")
        if len(self.containers) + len(self.loose) > MAX_ARTIFACTS:
            raise ArtifactError("artifact count exceeds v1 bound")
        for entry in self.containers + self.loose:
            entry.validate()
        if self.role == catalog.PackRole.DEVELOPMENT:
            if self.containers:
                raise ArtifactError("Development artifact table cannot contain IoStore members")
        else:
            # Base requires the trio. A Local set is the trio (hybrid) or zero
            # containers (cookless, loose corpora only) -- no partial trio.
            is_base = self.role == catalog.PackRole.BASE
            allowed = (3,) if is_base else (0, 3)
            if len(self.containers) not in allowed:
                raise ArtifactError("Base and Local require exactly one IoStore trio")
            if self.containers:
                suffixes = (".pak", ".utoc", ".ucas")
                names = tuple(entry.relative_name for entry in self.containers)
                if any(not name.endswith(suffix) for name, suffix in zip(names, suffixes)):
                    raise ArtifactError("IoStore trio is not in pak/utoc/ucas order")
                stems = tuple(name.rsplit(".", 1)[0] for name in names)
                if len(set(stems)) != 1:
                    raise ArtifactError("IoStore trio does not share one stem")
                basename = stems[0].rsplit("/", 1)[-1].lower()
                if is_base:
                    valid_role_stem = basename == "mattekar-windows"
                else:
                    valid_role_stem = (
                        basename == "pakchunk1" or basename.startswith("pakchunk1-"))
                if not valid_role_stem:
                    raise ArtifactError("IoStore trio has the wrong role-specific chunk")
        loose_names = [entry.relative_name.encode("ascii") for entry in self.loose]
        if loose_names != sorted(set(loose_names)):
            raise ArtifactError("loose artifacts are duplicate or noncanonical")
        all_names = [entry.relative_name for entry in self.containers + self.loose]
        folded = [name.lower() for name in all_names]
        if len(folded) != len(set(folded)):
            raise ArtifactError("artifact names collide under Windows ordinal case folding")
        if sum(entry.bytes for entry in self.loose) > MAX_LOOSE_ARTIFACT_BYTES:
            raise ArtifactError("loose artifact bytes exceed v1 bound")

    def table_hash(self) -> bytes:
        self.validate()
        fields = [bytes((int(self.role),)), struct.pack("<I", len(self.containers))]
        fields.extend(entry.canonical_bytes() for entry in self.containers)
        fields.append(struct.pack("<I", len(self.loose)))
        fields.extend(entry.canonical_bytes() for entry in self.loose)
        return catalog.canonical_hash("MattekarArtifactTableV1", fields)


def validate_artifact_files(root: Path, table: ArtifactTable, *,
                            skip_hash_names: frozenset[str] = frozenset()) -> None:
    """Validate exact immutable files without following a reparse escape.

    Paths and sizes are checked first, in table order; the digests are then computed on a
    thread pool (a Local set is a few GiB, one file over a gigabyte) and compared in table
    order, so the first mismatching entry is the one reported.

    ``skip_hash_names`` names entries whose staged file identity, length, and immutability seal
    have already been verified by the caller against a previously validated post-seal digest;
    their paths, reparse checks, and byte lengths are still checked here."""
    table.validate()
    try:
        root = root.resolve(strict=True)
    except OSError as exc:
        raise ArtifactError("artifact root is unavailable") from exc
    entries = table.containers + table.loose
    to_hash: list[tuple[ArtifactEntry, Path]] = []
    for entry in entries:
        candidate = root
        for segment in entry.relative_name.split("/"):
            candidate = candidate / segment
            try:
                metadata = candidate.lstat()
            except OSError as exc:
                raise ArtifactError(f"artifact is unavailable: {entry.relative_name}") from exc
            attributes = getattr(metadata, "st_file_attributes", 0)
            reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
            if stat.S_ISLNK(metadata.st_mode) or attributes & reparse_flag:
                raise ArtifactError(f"artifact path crosses a symbolic/reparse point: {entry.relative_name}")
        try:
            resolved = candidate.resolve(strict=True)
        except OSError as exc:
            raise ArtifactError(f"artifact cannot be resolved: {entry.relative_name}") from exc
        if not resolved.is_relative_to(root) or not resolved.is_file():
            raise ArtifactError(f"artifact escapes its immutable root: {entry.relative_name}")
        if resolved.stat().st_size != entry.bytes:
            raise ArtifactError(f"artifact byte length mismatch: {entry.relative_name}")
        if entry.relative_name not in skip_hash_names:
            to_hash.append((entry, resolved))

    if not to_hash:
        return

    def digest(path: Path) -> bytes | None:
        try:
            return tier_files.sha256(path)
        except OSError:
            return None

    for (entry, _path), actual in zip(to_hash, tier_files.thread_map(digest, [p for _, p in to_hash])):
        if actual is None:
            raise ArtifactError(f"artifact cannot be hashed: {entry.relative_name}")
        if actual != entry.sha256:
            raise ArtifactError(f"artifact digest mismatch: {entry.relative_name}")
