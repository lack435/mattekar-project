"""Canonical ADR 0028 v1 Local install record (`MattekarInstallRecordV1`).

The immutable record at `<Local>/Sets/<content-id>/install.json` describing exactly
which Local envelope, catalog, chunk1 IoStore trio, and loose payloads make up one
content-addressed Local set, plus any Base capabilities it explicitly dependency-pins.
See docs/rendition-authority-v1.md for the frozen wire contract.
"""

from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass
from enum import IntEnum

from tools.rendition import artifact_v1 as artifact
from tools.rendition import catalog_v1 as catalog
from tools.rendition import envelope_v1 as envelope
from tools.rendition import strict_json


SCHEMA = "mattekar.rendition-install.v1"
RECORD_NAME = "install.json"
ENVELOPE_NAME = "rendition_pack.json"
CATALOG_NAME = "rendition_catalog.bin"
CHECKSUM_DOMAIN = "MattekarInstallRecordV1"
RECORD_VERSION = 1
MAX_REQUIRED_CAPABILITIES = 262_144

# Case-folded names that can never be a Local payload (ADR 3(4):315-319).
_RESERVED_LOOSE = frozenset({
    RECORD_NAME, "active.json", "active.backup.json", ENVELOPE_NAME, CATALOG_NAME,
})

_FIELDS = {
    "schema", "record_version", "state", "accepted_contract_revision",
    "accepted_contract_min", "accepted_contract_max", "built_against_base_content_id",
    "required_capabilities", "local_pack_id", "local_content_id", "envelope",
    "catalog", "containers", "loose", "producer_id", "producer_version", "corpus_id",
    "commit_generation", "install_record_checksum",
}
_SLOT_FIELDS = {"name", "bytes", "sha256"}
_CAPABILITY_FIELDS = {"capability_key", "capability_id"}


class InstallError(ValueError):
    """A Local install record is malformed or does not bind its pack."""


class InstallState(IntEnum):
    INCOMPLETE = 0
    COMPLETE = 1


def _error(message):
    raise InstallError(message)


def _slot_from_json(value, label):
    strict_json.require_members(value, _SLOT_FIELDS, label)
    try:
        artifact.normalized_relative_name(value["name"])
    except artifact.ArtifactError as exc:
        raise InstallError(f"{label} name is not portable: {exc}") from exc
    size = strict_json.uint(value["bytes"], f"{label} bytes", strict_json.U64_MAX)
    digest = strict_json.hex32(value["sha256"], f"{label} sha256")
    return artifact.ArtifactEntry(value["name"], size, digest)


def _slot_to_json(entry):
    return {"name": entry.relative_name, "bytes": entry.bytes, "sha256": entry.sha256.hex()}


def _sorted_loose(loose):
    return tuple(sorted(loose, key=lambda entry: entry.relative_name.encode("ascii")))


@dataclass(frozen=True)
class RequiredCapability:
    capability_key: catalog.AssetKey
    capability_id: bytes

    def _key_bytes(self):
        return self.capability_key.canonical_bytes()

    def _sort_key(self):
        return (self._key_bytes(), self.capability_id)

    def _row_bytes(self):
        key = self._key_bytes()
        if len(self.capability_id) != 32:
            _error("BaseCapabilityIdV1 must be 32 bytes")
        return struct.pack("<I", len(key)) + key + self.capability_id

    def to_json(self):
        return {
            "capability_key": strict_json.key_to_json(self.capability_key),
            "capability_id": self.capability_id.hex(),
        }


def _validate_files(envelope_slot, catalog_slot, containers, loose):
    if envelope_slot.relative_name != ENVELOPE_NAME:
        _error("install envelope slot name is not rendition_pack.json")
    if catalog_slot.relative_name != CATALOG_NAME:
        _error("install catalog slot name is not rendition_catalog.bin")
    try:
        table = artifact.ArtifactTable(catalog.PackRole.LOCAL, tuple(containers), tuple(loose))
        table.validate()
    except artifact.ArtifactError as exc:
        raise InstallError(f"install payload table is invalid: {exc}") from exc
    for entry in loose:
        if entry.relative_name.lower() in _RESERVED_LOOSE:
            _error(f"install record reserves the sidecar name from payloads: {entry.relative_name}")
    folded = [entry.relative_name.lower()
              for entry in (envelope_slot, catalog_slot, *containers, *loose)]
    if len(folded) != len(set(folded)):
        _error("install slot names collide under Windows ordinal case folding")
    return table


def _capabilities_checked(capabilities):
    ordered = sorted(capabilities, key=RequiredCapability._sort_key)
    if len(ordered) > MAX_REQUIRED_CAPABILITIES:
        _error("required-capability count exceeds v1 bound")
    identities = [(row._key_bytes(), row.capability_id) for row in ordered]
    if len(identities) != len(set(identities)):
        _error("duplicate required capability")
    return ordered


def install_checksum(value, capabilities, envelope_slot, catalog_slot, containers, loose):
    ordered_caps = _capabilities_checked(capabilities)
    ordered_loose = _sorted_loose(loose)
    fields = [
        SCHEMA.encode("ascii"),
        struct.pack("<I", value["record_version"]),
        bytes((int(value["state"]),)),
        struct.pack("<III", value["accepted_contract_revision"],
                    value["accepted_contract_min"], value["accepted_contract_max"]),
        bytes.fromhex(value["built_against_base_content_id"]),
        struct.pack("<I", len(ordered_caps)),
    ]
    fields.extend(row._row_bytes() for row in ordered_caps)
    fields.append(value["local_pack_id"].encode("ascii"))
    fields.append(bytes.fromhex(value["local_content_id"]))
    fields.append(envelope_slot.canonical_bytes())
    fields.append(catalog_slot.canonical_bytes())
    fields.append(struct.pack("<I", len(containers)))
    fields.extend(entry.canonical_bytes() for entry in containers)
    fields.append(struct.pack("<I", len(ordered_loose)))
    fields.extend(entry.canonical_bytes() for entry in ordered_loose)
    fields.append(value["producer_id"].encode("ascii"))
    fields.append(value["producer_version"].encode("ascii"))
    fields.append(bytes.fromhex(value["corpus_id"]))
    fields.append(struct.pack("<Q", value["commit_generation"]))
    return catalog.canonical_hash(CHECKSUM_DOMAIN, fields)


@dataclass(frozen=True)
class InstallRecord:
    value: dict[str, object]
    state: InstallState
    capabilities: tuple[RequiredCapability, ...]
    envelope: artifact.ArtifactEntry
    catalog: artifact.ArtifactEntry
    containers: tuple[artifact.ArtifactEntry, ...]
    loose: tuple[artifact.ArtifactEntry, ...]

    @staticmethod
    def create(*, state, accepted_contract_revision, accepted_contract_min,
               accepted_contract_max, built_against_base_content_id, required_capabilities,
               local_pack_id, local_content_id, envelope, catalog_slot, containers, loose,
               producer_id, producer_version, corpus_id, commit_generation):
        if not isinstance(state, InstallState):
            _error("install state is not an InstallState")
        revision = strict_json.uint(accepted_contract_revision, "accepted contract revision")
        minimum = strict_json.uint(accepted_contract_min, "accepted contract minimum")
        maximum = strict_json.uint(accepted_contract_max, "accepted contract maximum")
        if not minimum <= revision <= maximum:
            _error("accepted contract revision is outside its range")
        capabilities = _capabilities_checked(required_capabilities)
        containers = tuple(containers)
        loose = _sorted_loose(loose)
        _validate_files(envelope, catalog_slot, containers, loose)
        value = {
            "schema": SCHEMA,
            "record_version": RECORD_VERSION,
            "state": int(state),
            "accepted_contract_revision": revision,
            "accepted_contract_min": minimum,
            "accepted_contract_max": maximum,
            "built_against_base_content_id": _hex32(built_against_base_content_id, "built-against base content id"),
            "required_capabilities": [row.to_json() for row in capabilities],
            "local_pack_id": strict_json.slug(local_pack_id, "local pack id"),
            "local_content_id": _hex32(local_content_id, "local content id"),
            "envelope": _slot_to_json(envelope),
            "catalog": _slot_to_json(catalog_slot),
            "containers": [_slot_to_json(entry) for entry in containers],
            "loose": [_slot_to_json(entry) for entry in loose],
            "producer_id": strict_json.slug(producer_id, "producer id"),
            "producer_version": strict_json.slug(producer_version, "producer version"),
            "corpus_id": _hex32(corpus_id, "corpus id"),
            "commit_generation": strict_json.uint(commit_generation, "commit generation", strict_json.U64_MAX),
        }
        value["install_record_checksum"] = install_checksum(
            value, capabilities, envelope, catalog_slot, containers, loose).hex()
        return InstallRecord(value, InstallState(state), tuple(capabilities),
                             envelope, catalog_slot, containers, loose)

    def canonical_json(self):
        return strict_json.canonical_bytes(self.value, label="install record")

    def publish(self, path):
        strict_json.publish(path, self.value, label="install record")

    def artifact_table(self):
        return artifact.ArtifactTable(catalog.PackRole.LOCAL, self.containers, self.loose)

    def with_state(self, state):
        """Return the same immutable identity with only its publication state changed."""
        return InstallRecord.create(
            state=state,
            accepted_contract_revision=self.value["accepted_contract_revision"],
            accepted_contract_min=self.value["accepted_contract_min"],
            accepted_contract_max=self.value["accepted_contract_max"],
            built_against_base_content_id=self.value["built_against_base_content_id"],
            required_capabilities=self.capabilities,
            local_pack_id=self.value["local_pack_id"],
            local_content_id=self.value["local_content_id"],
            envelope=self.envelope,
            catalog_slot=self.catalog,
            containers=self.containers,
            loose=self.loose,
            producer_id=self.value["producer_id"],
            producer_version=self.value["producer_version"],
            corpus_id=self.value["corpus_id"],
            commit_generation=self.value["commit_generation"],
        )

    def bind(self, envelope_bytes, catalog_bytes):
        """Prove the recorded identity describes the supplied Local pack bytes."""
        try:
            parsed = envelope.parse_envelope(
                envelope_bytes, catalog_bytes, expected_role=catalog.PackRole.LOCAL)
        except envelope.EnvelopeError as exc:
            _error(f"install envelope does not parse as Local: {exc}")
        env = parsed.value
        if env["pack_id"] != self.value["local_pack_id"]:
            _error("install pack id does not match the envelope")
        if (env["producer_id"] != self.value["producer_id"] or
                env["producer_version"] != self.value["producer_version"]):
            _error("install producer identity does not match the envelope")
        if (env["content_contract_min"] != self.value["accepted_contract_min"] or
                env["content_contract_max"] != self.value["accepted_contract_max"]):
            _error("install accepted contract range does not match the envelope")
        if bytes.fromhex(env["pack_content_id"]) != bytes.fromhex(self.value["local_content_id"]):
            _error("install content id does not match the envelope PackContentId")
        _bind_slot(self.envelope, envelope_bytes, "envelope")
        _bind_slot(self.catalog, catalog_bytes, "catalog")
        if bytes.fromhex(env["catalog_sha256"]) != self.catalog.sha256:
            _error("install catalog digest does not match the envelope")
        if self.artifact_table().table_hash() != bytes.fromhex(env["artifact_table_sha256"]):
            _error("install payload table hash does not match the envelope")
        return parsed


def _bind_slot(entry, data, label):
    if entry.bytes != len(data):
        _error(f"install {label} byte length does not match the supplied bytes")
    if entry.sha256 != hashlib.sha256(data).digest():
        _error(f"install {label} digest does not match the supplied bytes")


def _hex32(value, label):
    if isinstance(value, bytes):
        if len(value) != 32:
            _error(f"{label} must be 32 bytes")
        return value.hex()
    return strict_json.hex32(value, label).hex()


def _capability_from_json(value):
    strict_json.require_members(value, _CAPABILITY_FIELDS, "required capability")
    return RequiredCapability(
        capability_key=strict_json.key_from_json(value["capability_key"], "capability key"),
        capability_id=strict_json.hex32(value["capability_id"], "capability id"),
    )


def parse(data):
    try:
        value = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise InstallError(str(exc)) from exc
    try:
        strict_json.require_members(value, _FIELDS, "install record")
        if value["schema"] != SCHEMA:
            _error("install record schema is unsupported")
        if strict_json.uint(value["record_version"], "record version") != RECORD_VERSION:
            _error("install record version is unsupported")
        state = strict_json.enum_value(value["state"], InstallState, "install state")
        revision = strict_json.uint(value["accepted_contract_revision"], "accepted contract revision")
        minimum = strict_json.uint(value["accepted_contract_min"], "accepted contract minimum")
        maximum = strict_json.uint(value["accepted_contract_max"], "accepted contract maximum")
        strict_json.hex32(value["built_against_base_content_id"], "built-against base content id")
        if not isinstance(value["required_capabilities"], list):
            _error("required_capabilities is not an array")
        capabilities = tuple(_capability_from_json(row) for row in value["required_capabilities"])
        if list(capabilities) != sorted(capabilities, key=RequiredCapability._sort_key):
            _error("required capabilities are not in canonical order")
        strict_json.slug(value["local_pack_id"], "local pack id")
        strict_json.hex32(value["local_content_id"], "local content id")
        envelope_slot = _slot_from_json(value["envelope"], "install envelope slot")
        catalog_slot = _slot_from_json(value["catalog"], "install catalog slot")
        for field in ("containers", "loose"):
            if not isinstance(value[field], list):
                _error(f"install record {field} is not an array")
        if len(value["containers"]) not in (0, 3):
            _error("install record requires zero or three container slots")
        containers = tuple(_slot_from_json(row, "install container slot") for row in value["containers"])
        # File order must already be canonical; ArtifactTable rejects unsorted loose.
        loose = tuple(_slot_from_json(row, "install loose slot") for row in value["loose"])
        strict_json.slug(value["producer_id"], "producer id")
        strict_json.slug(value["producer_version"], "producer version")
        strict_json.hex32(value["corpus_id"], "corpus id")
        strict_json.uint(value["commit_generation"], "commit generation", strict_json.U64_MAX)
        declared = strict_json.hex32(value["install_record_checksum"], "install record checksum")
    except strict_json.StrictJsonError as exc:
        raise InstallError(str(exc)) from exc
    if not minimum <= revision <= maximum:
        _error("accepted contract revision is outside its range")
    capabilities = _capabilities_checked(capabilities)
    _validate_files(envelope_slot, catalog_slot, containers, loose)
    if install_checksum(value, capabilities, envelope_slot, catalog_slot, containers, loose) != declared:
        _error("install record checksum mismatch")
    return InstallRecord(value, InstallState(state), tuple(capabilities),
                         envelope_slot, catalog_slot, containers, loose)
