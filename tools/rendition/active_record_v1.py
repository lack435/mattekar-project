"""Canonical ADR 0028 v1 Local active pointer (`MattekarActivePackV1`).

The small record at `<Local>/active.json` (and its `active.backup.json` sibling)
that names the currently mounted Local set and its ancestry. See
docs/rendition-authority-v1.md for the frozen wire contract. Acceptance requires an
injected `AncestryResolver`; the physical `Sets/`-walking resolver and the
`install.lock` compare-and-swap belong to the P4 activation protocol.
"""

from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass
from enum import IntEnum

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import install_record_v1 as install
from tools.rendition import strict_json


SCHEMA = "mattekar.rendition-active.v1"
CHECKSUM_DOMAIN = "MattekarActivePackV1"
RECORD_VERSION = 1
INSTALL_RECORD_NAME = install.RECORD_NAME
MAX_ANCESTRY_DEPTH = 64

_FIELDS = {
    "schema", "record_version", "commit_generation", "set_relative_path", "pack_id",
    "content_id", "install_record_path", "install_record_sha256", "previous_content_id",
    "previous_generation", "active_checksum",
}


class ActiveError(ValueError):
    """A Local active pointer is malformed or its ancestry is inconsistent."""


class AncestryOutcome(IntEnum):
    RESOLVED = 0
    RETIRED = 1
    MISSING_OR_CORRUPT = 2


def _error(message):
    raise ActiveError(message)


def _set_path(content_id_hex):
    return f"Sets/{content_id_hex}"


def _install_path(content_id_hex):
    return f"{_set_path(content_id_hex)}/{INSTALL_RECORD_NAME}"


def _hex32(value, label):
    if isinstance(value, bytes):
        if len(value) != 32:
            _error(f"{label} must be 32 bytes")
        return value.hex()
    return strict_json.hex32(value, label).hex()


def active_checksum(value):
    has_previous = value["previous_content_id"] is not None
    previous_id = bytes.fromhex(value["previous_content_id"]) if has_previous else b"\0" * 32
    previous_generation = value["previous_generation"] if has_previous else 0
    set_path = value["set_relative_path"].encode("ascii")
    install_path = value["install_record_path"].encode("ascii")
    fields = [
        SCHEMA.encode("ascii"),
        struct.pack("<I", value["record_version"]),
        struct.pack("<Q", value["commit_generation"]),
        struct.pack("<I", len(set_path)) + set_path,
        value["pack_id"].encode("ascii"),
        bytes.fromhex(value["content_id"]),
        struct.pack("<I", len(install_path)) + install_path,
        bytes.fromhex(value["install_record_sha256"]),
        bytes((1 if has_previous else 0,)) + previous_id + struct.pack("<Q", previous_generation),
    ]
    return catalog.canonical_hash(CHECKSUM_DOMAIN, fields)


def _validate_paths(value):
    content_id_hex = value["content_id"]
    if value["set_relative_path"] != _set_path(content_id_hex):
        _error("set-relative path must equal Sets/<content-id> byte-for-byte")
    if value["install_record_path"] != _install_path(content_id_hex):
        _error("install-record path must equal Sets/<content-id>/install.json byte-for-byte")
    for field in ("set_relative_path", "install_record_path"):
        try:
            artifact.normalized_relative_name(value[field])
        except artifact.ArtifactError as exc:
            raise ActiveError(f"{field} is not a portable relative path: {exc}") from exc


def _validate_previous(value):
    has_id = value["previous_content_id"] is not None
    has_gen = value["previous_generation"] is not None
    if has_id != has_gen:
        _error("previous content id and generation must both be present or both absent")
    if has_id:
        if value["previous_generation"] >= value["commit_generation"]:
            _error("previous generation must be below the commit generation")
        if value["previous_content_id"] == value["content_id"]:
            _error("previous content id must differ from the current content id")


@dataclass(frozen=True)
class ActivePackRecord:
    value: dict[str, object]

    @property
    def content_id(self):
        return self.value["content_id"]

    @property
    def commit_generation(self):
        return self.value["commit_generation"]

    @property
    def previous_content_id(self):
        return self.value["previous_content_id"]

    @property
    def previous_generation(self):
        return self.value["previous_generation"]

    @staticmethod
    def create(*, commit_generation, pack_id, content_id, install_record_sha256,
               previous_content_id=None, previous_generation=None):
        content_id_hex = _hex32(content_id, "content id")
        has_previous = previous_content_id is not None or previous_generation is not None
        value = {
            "schema": SCHEMA,
            "record_version": RECORD_VERSION,
            "commit_generation": strict_json.uint(commit_generation, "commit generation", strict_json.U64_MAX),
            "set_relative_path": _set_path(content_id_hex),
            "pack_id": strict_json.slug(pack_id, "pack id"),
            "content_id": content_id_hex,
            "install_record_path": _install_path(content_id_hex),
            "install_record_sha256": _hex32(install_record_sha256, "install record sha256"),
            "previous_content_id": _hex32(previous_content_id, "previous content id") if has_previous and previous_content_id is not None else None,
            "previous_generation": (strict_json.uint(previous_generation, "previous generation", strict_json.U64_MAX)
                                    if has_previous and previous_generation is not None else None),
        }
        _validate_paths(value)
        _validate_previous(value)
        value["active_checksum"] = active_checksum(value).hex()
        return ActivePackRecord(value)

    def canonical_json(self):
        return strict_json.canonical_bytes(self.value, label="active record")

    def publish(self, path):
        strict_json.publish(path, self.value, label="active record")

    def validate(self, install_bytes):
        """Bind this record to its own Complete install record bytes; return it."""
        record = install.parse(install_bytes)
        if record.state != install.InstallState.COMPLETE:
            _error("active record references an install record that is not Complete")
        if record.value["local_content_id"] != self.value["content_id"]:
            _error("active content id does not match its install record")
        if record.value["commit_generation"] != self.value["commit_generation"]:
            _error("active commit generation does not match its install record")
        if record.value["local_pack_id"] != self.value["pack_id"]:
            _error("active pack id does not match its install record")
        if hashlib.sha256(install_bytes).digest() != bytes.fromhex(self.value["install_record_sha256"]):
            _error("active install-record sha256 does not match the install bytes")
        return record

    def validate_pair(self, install_bytes, backup, backup_install_bytes):
        """Validate this active record and its backup last-known-good pointer."""
        self.validate(install_bytes)
        backup.validate(backup_install_bytes)
        if backup.commit_generation >= self.commit_generation:
            _error("backup generation must be below the active generation")
        if self.previous_content_id is not None:
            if (self.previous_content_id != backup.content_id or
                    self.previous_generation != backup.commit_generation):
                _error("active previous link does not name the backup identity")

    def validate_ancestry(self, install_bytes, resolver):
        """Walk the previous chain through a resolver; reject unresolved gaps."""
        self.validate(install_bytes)
        seen = {self.content_id}
        node = self
        depth = 1
        while node.previous_content_id is not None:
            if depth >= MAX_ANCESTRY_DEPTH:
                _error("resolved ancestry depth exceeds v1 bound")
            # Reject a content-id cycle before resolving the edge, so a cycle cannot
            # slip through a Retired terminal (e.g. A -> B -> A reported retired).
            if node.previous_content_id in seen:
                _error("active ancestry contains a content-id cycle")
            outcome, active_bytes, prev_install_bytes = _resolve(
                resolver, node.previous_content_id, node.previous_generation)
            if outcome == AncestryOutcome.RETIRED:
                break
            if outcome != AncestryOutcome.RESOLVED:
                _error("active ancestry references a missing or corrupt set")
            previous = parse(active_bytes)
            if (previous.content_id != node.previous_content_id or
                    previous.commit_generation != node.previous_generation):
                _error("resolved ancestor identity does not match the previous link")
            previous.validate(prev_install_bytes)
            if previous.commit_generation >= node.commit_generation:
                _error("resolved ancestry generation is not strictly decreasing")
            seen.add(previous.content_id)
            node = previous
            depth += 1


def _resolve(resolver, content_id_hex, generation):
    outcome, active_bytes, install_bytes = resolver(content_id_hex, generation)
    if not isinstance(outcome, AncestryOutcome):
        _error("ancestry resolver returned an unknown outcome")
    return outcome, active_bytes, install_bytes


@dataclass(frozen=True)
class MappingResolver:
    """In-memory `AncestryResolver` for the reference/tests.

    `entries` maps `(content_id_hex, generation)` to `(active_bytes, install_bytes)`;
    `retired` is the set of `(content_id_hex, generation)` authoritatively retired.
    Anything else is `MissingOrCorrupt`.
    """
    entries: dict
    retired: frozenset = frozenset()

    def __call__(self, content_id_hex, generation):
        key = (content_id_hex, generation)
        if key in self.entries:
            active_bytes, install_bytes = self.entries[key]
            return AncestryOutcome.RESOLVED, active_bytes, install_bytes
        if key in self.retired:
            return AncestryOutcome.RETIRED, None, None
        return AncestryOutcome.MISSING_OR_CORRUPT, None, None


def parse(data):
    try:
        value = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise ActiveError(str(exc)) from exc
    try:
        strict_json.require_members(value, _FIELDS, "active record")
        if value["schema"] != SCHEMA:
            _error("active record schema is unsupported")
        if strict_json.uint(value["record_version"], "record version") != RECORD_VERSION:
            _error("active record version is unsupported")
        strict_json.uint(value["commit_generation"], "commit generation", strict_json.U64_MAX)
        if not isinstance(value["set_relative_path"], str) or not isinstance(value["install_record_path"], str):
            _error("active record paths are not text")
        strict_json.slug(value["pack_id"], "pack id")
        strict_json.hex32(value["content_id"], "content id")
        strict_json.hex32(value["install_record_sha256"], "install record sha256")
        if value["previous_content_id"] is not None:
            strict_json.hex32(value["previous_content_id"], "previous content id")
        if value["previous_generation"] is not None:
            strict_json.uint(value["previous_generation"], "previous generation", strict_json.U64_MAX)
        declared = strict_json.hex32(value["active_checksum"], "active checksum")
    except strict_json.StrictJsonError as exc:
        raise ActiveError(str(exc)) from exc
    _validate_paths(value)
    _validate_previous(value)
    if active_checksum(value) != declared:
        _error("active record checksum mismatch")
    return ActivePackRecord(value)
