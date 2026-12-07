"""Canonical ADR 0028 v1 Base pack manifest (`MattekarBasePackManifestV1`).

A Base-only manifest (`rendition_manifest.json`) that binds the atomically
installed Base release unit: envelope, catalog, the chunk0 IoStore trio, and the
loose sidecars (including the authority and revision-8 representation policies).
See docs/rendition-authority-v1.md
for the frozen wire contract. It has no serialized role field; the parser is
invoked with a fixed expected role of Base.
"""

from __future__ import annotations

import hashlib
import struct
from dataclasses import dataclass

from tools.rendition import artifact_v1 as artifact
from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog
from tools.rendition import envelope_v1 as envelope
from tools.rendition import envelope_v2
from tools.rendition import representation_plan_v1 as representation
from tools.rendition import strict_json


SCHEMA = "mattekar.rendition-manifest.v1"
MANIFEST_NAME = "rendition_manifest.json"
ENVELOPE_NAME = "rendition_pack.json"
CATALOG_NAME = "rendition_catalog.bin"
CHECKSUM_DOMAIN = "MattekarBasePackManifestV1"

# Sidecar names that must never reappear as a Base payload (ADR 3(4):315-319),
# compared under Windows ordinal case folding.
_RESERVED_LOOSE = frozenset({ENVELOPE_NAME, CATALOG_NAME, MANIFEST_NAME})

_FIELDS = {
    "schema", "content_contract_revision", "content_contract_min",
    "content_contract_max", "base_pack_id", "base_content_id", "envelope",
    "catalog", "containers", "loose", "manifest_checksum",
}
_SLOT_FIELDS = {"name", "bytes", "sha256"}


class ManifestError(ValueError):
    """A Base pack manifest is malformed or does not bind its pack."""


def _error(message):
    raise ManifestError(message)


def _slot_from_json(value, label):
    strict_json.require_members(value, _SLOT_FIELDS, label)
    try:
        artifact.normalized_relative_name(value["name"])
    except artifact.ArtifactError as exc:
        raise ManifestError(f"{label} name is not portable: {exc}") from exc
    size = strict_json.uint(value["bytes"], f"{label} bytes", strict_json.U64_MAX)
    digest = strict_json.hex32(value["sha256"], f"{label} sha256")
    return artifact.ArtifactEntry(value["name"], size, digest)


def _slot_to_json(entry):
    return {"name": entry.relative_name, "bytes": entry.bytes, "sha256": entry.sha256.hex()}


def _sorted_loose(loose):
    return tuple(sorted(loose, key=lambda entry: entry.relative_name.encode("ascii")))


def _manifest_checksum(value, envelope_slot, catalog_slot, containers, loose):
    ordered_loose = sorted(loose, key=lambda entry: entry.relative_name.encode("ascii"))
    fields = [
        SCHEMA.encode("ascii"),
        _contract_bytes(value),
        value["base_pack_id"].encode("ascii"),
        envelope_slot.canonical_bytes(),
        catalog_slot.canonical_bytes(),
    ]
    fields.append(_u32(len(containers)))
    fields.extend(entry.canonical_bytes() for entry in containers)
    fields.append(_u32(len(ordered_loose)))
    fields.extend(entry.canonical_bytes() for entry in ordered_loose)
    return catalog.canonical_hash(CHECKSUM_DOMAIN, fields)


def _contract_bytes(value):
    return struct.pack("<III", value["content_contract_revision"],
                       value["content_contract_min"], value["content_contract_max"])


def _u32(value):
    return struct.pack("<I", value)


def _validate_files(envelope_slot, catalog_slot, containers, loose, revision):
    if envelope_slot.relative_name != ENVELOPE_NAME:
        _error("Base manifest envelope slot name is not rendition_pack.json")
    if catalog_slot.relative_name != CATALOG_NAME:
        _error("Base manifest catalog slot name is not rendition_catalog.bin")
    # Reuse the frozen artifact-table rules for the chunk0 trio + loose payloads.
    try:
        table = artifact.ArtifactTable(catalog.PackRole.BASE, tuple(containers), tuple(loose))
        table.validate()
    except artifact.ArtifactError as exc:
        raise ManifestError(f"Base manifest payload table is invalid: {exc}") from exc
    loose_names = {entry.relative_name for entry in loose}
    if authority.SIDECAR_NAME not in loose_names:
        _error("Base manifest loose table must include the authority policy sidecar")
    if revision == representation.CONTENT_CONTRACT_REVISION and \
            representation.SIDECAR_NAME not in loose_names:
        _error("revision-8 Base manifest must include the representation policy sidecar")
    for entry in loose:
        if entry.relative_name.lower() in _RESERVED_LOOSE:
            _error(f"Base manifest reserves the sidecar name from payloads: {entry.relative_name}")
    folded = [entry.relative_name.lower()
              for entry in (envelope_slot, catalog_slot, *containers, *loose)]
    if len(folded) != len(set(folded)):
        _error("Base manifest slot names collide under Windows ordinal case folding")
    return table


@dataclass(frozen=True)
class BasePackManifest:
    value: dict[str, object]
    envelope: artifact.ArtifactEntry
    catalog: artifact.ArtifactEntry
    containers: tuple[artifact.ArtifactEntry, ...]
    loose: tuple[artifact.ArtifactEntry, ...]

    @staticmethod
    def create(*, content_contract_revision, content_contract_min, content_contract_max,
               base_pack_id, base_content_id, envelope, catalog_slot, containers, loose):
        revision = strict_json.uint(content_contract_revision, "content contract revision")
        minimum = strict_json.uint(content_contract_min, "content contract minimum")
        maximum = strict_json.uint(content_contract_max, "content contract maximum")
        if not minimum <= revision <= maximum:
            _error("content contract revision is outside its range")
        pack_id = strict_json.slug(base_pack_id, "base pack id")
        content_id = _content_id_bytes(base_content_id)
        containers = tuple(containers)
        loose = _sorted_loose(loose)
        _validate_files(envelope, catalog_slot, containers, loose, revision)
        value = {
            "schema": SCHEMA,
            "content_contract_revision": revision,
            "content_contract_min": minimum,
            "content_contract_max": maximum,
            "base_pack_id": pack_id,
            "base_content_id": content_id.hex(),
            "envelope": _slot_to_json(envelope),
            "catalog": _slot_to_json(catalog_slot),
            "containers": [_slot_to_json(entry) for entry in containers],
            "loose": [_slot_to_json(entry) for entry in loose],
        }
        value["manifest_checksum"] = _manifest_checksum(
            value, envelope, catalog_slot, containers, loose).hex()
        return BasePackManifest(value, envelope, catalog_slot, containers, loose)

    def canonical_json(self):
        return strict_json.canonical_bytes(self.value, label="base manifest")

    def publish(self, path):
        strict_json.publish(path, self.value, label="base manifest")

    def artifact_table(self):
        return artifact.ArtifactTable(catalog.PackRole.BASE, self.containers, self.loose)

    def bind(self, envelope_bytes, catalog_bytes, policy_bytes,
             representation_policy_bytes=None):
        """Prove the recorded identity describes the supplied Base pack bytes."""
        try:
            if self.value["content_contract_revision"] == representation.CONTENT_CONTRACT_REVISION:
                parsed = envelope_v2.parse_envelope(
                    envelope_bytes, catalog_bytes, expected_role=catalog.PackRole.BASE)
            else:
                parsed = envelope.parse_envelope(
                    envelope_bytes, catalog_bytes, expected_role=catalog.PackRole.BASE)
        except (envelope.EnvelopeError, envelope_v2.EnvelopeError) as exc:
            _error(f"Base manifest envelope does not parse as Base: {exc}")
        env = parsed.value
        if env["pack_id"] != self.value["base_pack_id"]:
            _error("Base manifest pack id does not match the envelope")
        if (env["content_contract_min"] != self.value["content_contract_min"] or
                env["content_contract_max"] != self.value["content_contract_max"]):
            _error("Base manifest contract range does not match the envelope")
        if bytes.fromhex(env["pack_content_id"]) != _content_id_bytes(self.value["base_content_id"]):
            _error("Base manifest content id does not match the envelope PackContentId")
        _bind_slot(self.envelope, envelope_bytes, "envelope")
        _bind_slot(self.catalog, catalog_bytes, "catalog")
        if bytes.fromhex(env["catalog_sha256"]) != self.catalog.sha256:
            _error("Base manifest catalog digest does not match the envelope")
        if self.artifact_table().table_hash() != bytes.fromhex(env["artifact_table_sha256"]):
            _error("Base manifest payload table hash does not match the envelope")
        policy_entry = next(entry for entry in self.loose
                            if entry.relative_name == authority.SIDECAR_NAME)
        _bind_slot(policy_entry, policy_bytes, "authority policy")
        try:
            policy = authority.parse(policy_bytes)
        except authority.AuthorityError as exc:
            _error(f"Base manifest authority policy does not parse: {exc}")
        if policy.value["content_contract_revision"] != self.value["content_contract_revision"]:
            _error("Base authority policy revision does not match the manifest")
        if self.value["content_contract_revision"] == representation.CONTENT_CONTRACT_REVISION:
            if representation_policy_bytes is None:
                _error("Base representation policy bytes are required at revision 8")
            representation_entry = next(
                entry for entry in self.loose
                if entry.relative_name == representation.SIDECAR_NAME)
            _bind_slot(representation_entry, representation_policy_bytes,
                       "representation policy")
            try:
                representation_policy = representation.parse_policy(
                    representation_policy_bytes)
            except representation.RepresentationPlanError as exc:
                _error(f"Base representation policy does not parse: {exc}")
            if representation_policy.content_contract_revision != \
                    self.value["content_contract_revision"]:
                _error("Base representation policy revision does not match the manifest")
        return parsed


def _bind_slot(entry, data, label):
    if entry.bytes != len(data):
        _error(f"Base manifest {label} byte length does not match the supplied bytes")
    if entry.sha256 != hashlib.sha256(data).digest():
        _error(f"Base manifest {label} digest does not match the supplied bytes")


def _content_id_bytes(value):
    if isinstance(value, bytes):
        if len(value) != 32:
            _error("base content id must be 32 bytes")
        return value
    return strict_json.hex32(value, "base content id")


def parse(data):
    try:
        value = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise ManifestError(str(exc)) from exc
    try:
        strict_json.require_members(value, _FIELDS, "base manifest")
        if value["schema"] != SCHEMA:
            _error("base manifest schema is unsupported")
        revision = strict_json.uint(value["content_contract_revision"], "content contract revision")
        minimum = strict_json.uint(value["content_contract_min"], "content contract minimum")
        maximum = strict_json.uint(value["content_contract_max"], "content contract maximum")
        pack_id = strict_json.slug(value["base_pack_id"], "base pack id")
        content_id = strict_json.hex32(value["base_content_id"], "base content id")
        envelope_slot = _slot_from_json(value["envelope"], "base manifest envelope slot")
        catalog_slot = _slot_from_json(value["catalog"], "base manifest catalog slot")
        for field in ("containers", "loose"):
            if not isinstance(value[field], list):
                _error(f"base manifest {field} is not an array")
        if len(value["containers"]) != 3:
            _error("base manifest requires exactly three container slots")
        containers = tuple(_slot_from_json(row, "base manifest container slot")
                           for row in value["containers"])
        # File order must already be canonical; ArtifactTable rejects unsorted loose.
        loose = tuple(_slot_from_json(row, "base manifest loose slot")
                      for row in value["loose"])
        declared = strict_json.hex32(value["manifest_checksum"], "manifest checksum")
    except strict_json.StrictJsonError as exc:
        raise ManifestError(str(exc)) from exc
    if not minimum <= revision <= maximum:
        _error("content contract revision is outside its range")
    _validate_files(envelope_slot, catalog_slot, containers, loose, revision)
    normalized = {
        "content_contract_revision": revision,
        "content_contract_min": minimum,
        "content_contract_max": maximum,
        "base_pack_id": pack_id,
    }
    if _manifest_checksum(normalized, envelope_slot, catalog_slot, containers, loose) != declared:
        _error("base manifest checksum mismatch")
    del content_id  # validated as canonical 64-hex above; bound to the pack in bind()
    return BasePackManifest(value, envelope_slot, catalog_slot, containers, loose)
