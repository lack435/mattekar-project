"""Strict ADR 0033 schema-v2 rendition-pack envelope."""

from __future__ import annotations

import hashlib
import json
import struct
from dataclasses import dataclass

from tools.rendition import catalog_v1 as catalog_v1
from tools.rendition import catalog_v2 as catalog
from tools.rendition import envelope_v1 as legacy


SCHEMA = "mattekar.rendition-pack.v2"
_FIELDS = legacy._FIELDS
_COUNT_FIELDS = tuple(kind.name.lower() for kind in catalog.SectionKind)
_PROVENANCE_FIELDS = legacy._PROVENANCE_FIELDS


class EnvelopeError(ValueError):
    """A schema-v2 envelope is malformed or identity-inconsistent."""


def _error_from_legacy(exc):
    if isinstance(exc, EnvelopeError):
        raise exc
    raise EnvelopeError(str(exc)) from exc


def _core_fields(value):
    fields = [
        value["schema"].encode("ascii"),
        value["pack_id"].encode("ascii"),
        struct.pack("<B", value["role"]),
        value["producer_id"].encode("ascii"),
        value["producer_version"].encode("ascii"),
        struct.pack("<IIIQ", value["catalog_schema"], value["content_contract_min"],
                    value["content_contract_max"], value["catalog_bytes"]),
        bytes.fromhex(value["catalog_sha256"]),
        bytes.fromhex(value["artifact_table_sha256"]),
    ]
    fields.extend(struct.pack("<I", value["counts"][name]) for name in _COUNT_FIELDS)
    fields.extend(struct.pack("<I", value["provenance"][name])
                  for name in _PROVENANCE_FIELDS)
    return fields


def envelope_core_hash(value):
    return catalog_v1.canonical_hash("MattekarEnvelopeCoreV2", _core_fields(value))


def pack_content_id(core_hash, catalog_hash, artifact_hash):
    return catalog_v1.canonical_hash(
        "MattekarPackContentV2", (core_hash, catalog_hash, artifact_hash))


def _catalog_provenance(parsed_catalog):
    names = {
        catalog_v1.ProvenanceKind.DIRECT_DAT: "direct_dat",
        catalog_v1.ProvenanceKind.DERIVED_DAT: "derived_dat",
        catalog_v1.ProvenanceKind.PROJECT_AUTHORED: "project_authored",
        catalog_v1.ProvenanceKind.CLEAN_ROOM: "clean_room",
    }
    result = {name: 0 for name in _PROVENANCE_FIELDS}
    section = parsed_catalog.base.sections[catalog_v1.SectionKind.RECORDS]
    for index in range(section.count):
        row = catalog_v1.RECORD_STRUCT.unpack_from(
            section.payload, index * catalog_v1.RECORD_STRUCT.size)
        try:
            provenance = catalog_v1.ProvenanceKind(row[6])
        except ValueError as exc:
            raise EnvelopeError("catalog record has unknown provenance") from exc
        result[names[provenance]] += 1
    return result


def catalog_provenance(catalog_bytes):
    """Return the canonical provenance summary for schema-v2 catalog bytes."""
    return _catalog_provenance(catalog.parse_mtrd(catalog_bytes))


@dataclass(frozen=True)
class PackEnvelope:
    value: dict[str, object]

    @staticmethod
    def create(
        *, pack_id: str, role: catalog_v1.PackRole, producer_id: str,
        producer_version: str, content_contract_min: int,
        content_contract_max: int, catalog_bytes: bytes,
        artifact_table_sha256: bytes, provenance: dict[str, int],
    ) -> "PackEnvelope":
        try:
            parsed = catalog.parse_mtrd(catalog_bytes)
            if len(artifact_table_sha256) != 32:
                raise EnvelopeError("artifact table hash must be 32 bytes")
            declared_provenance = {
                name: legacy._uint(provenance.get(name, 0), name)
                for name in _PROVENANCE_FIELDS
            }
            if set(provenance) - set(_PROVENANCE_FIELDS):
                raise EnvelopeError("provenance summary has unknown members")
            if declared_provenance != _catalog_provenance(parsed):
                raise EnvelopeError("provenance summary does not match catalog records")
            value = {
                "schema": SCHEMA,
                "pack_id": legacy._slug(pack_id, "pack id"),
                "role": int(role),
                "producer_id": legacy._slug(producer_id, "producer id"),
                "producer_version": legacy._slug(producer_version, "producer version"),
                "catalog_schema": catalog.CATALOG_SCHEMA_VERSION,
                "content_contract_min": legacy._uint(
                    content_contract_min, "content contract minimum"),
                "content_contract_max": legacy._uint(
                    content_contract_max, "content contract maximum"),
                "catalog_bytes": len(catalog_bytes),
                "catalog_sha256": hashlib.sha256(catalog_bytes).hexdigest(),
                "artifact_table_sha256": artifact_table_sha256.hex(),
                "counts": {
                    kind.name.lower(): parsed.sections[kind].count
                    for kind in catalog.SectionKind
                },
                "provenance": declared_provenance,
            }
            if value["content_contract_min"] > value["content_contract_max"]:
                raise EnvelopeError("content contract interval is reversed")
            core = envelope_core_hash(value)
            value["envelope_core_hash"] = core.hex()
            value["pack_content_id"] = pack_content_id(
                core, bytes.fromhex(value["catalog_sha256"]), artifact_table_sha256).hex()
            return PackEnvelope(value)
        except (legacy.EnvelopeError, catalog_v1.CatalogError) as exc:
            _error_from_legacy(exc)

    def canonical_json(self):
        encoded = (json.dumps(
            self.value, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
        ) + "\n").encode("ascii")
        if len(encoded) > legacy.MAX_ENVELOPE_BYTES:
            raise EnvelopeError("envelope exceeds v2 byte bound")
        return encoded


def parse_envelope(
    data: bytes,
    catalog_bytes: bytes,
    *,
    expected_role: catalog_v1.PackRole | None = None,
) -> PackEnvelope:
    if not data or len(data) > legacy.MAX_ENVELOPE_BYTES:
        raise EnvelopeError("envelope byte length is outside v2 bounds")
    try:
        text = data.decode("utf-8")
        value = json.loads(
            text,
            object_pairs_hook=legacy._duplicate_checked,
            parse_constant=legacy._reject_constant,
            parse_int=legacy._parse_uint_lexeme,
        )
        legacy._measure_json(value)
        if not isinstance(value, dict) or set(value) != _FIELDS:
            raise EnvelopeError("envelope has unknown or missing members")
        if value["schema"] != SCHEMA:
            raise EnvelopeError("envelope schema is unsupported")
        legacy._slug(value["pack_id"], "pack id")
        legacy._slug(value["producer_id"], "producer id")
        legacy._slug(value["producer_version"], "producer version")
        try:
            role = catalog_v1.PackRole(legacy._uint(value["role"], "pack role", 2))
        except ValueError as exc:
            raise EnvelopeError("unknown pack role") from exc
        if expected_role is not None and role != expected_role:
            raise EnvelopeError("pack role does not match the fixed discovery root")
        if legacy._uint(value["catalog_schema"], "catalog schema") != \
                catalog.CATALOG_SCHEMA_VERSION:
            raise EnvelopeError("catalog schema mismatch")
        minimum = legacy._uint(value["content_contract_min"], "content contract minimum")
        maximum = legacy._uint(value["content_contract_max"], "content contract maximum")
        if minimum > maximum:
            raise EnvelopeError("content contract interval is reversed")
        declared_bytes = legacy._uint(
            value["catalog_bytes"], "catalog bytes", catalog_v1.MAX_CATALOG_BYTES)
        if declared_bytes != len(catalog_bytes):
            raise EnvelopeError("catalog byte declaration mismatch")
        declared_catalog_hash = legacy._hex32(value["catalog_sha256"], "catalog hash")
        if declared_catalog_hash != hashlib.sha256(catalog_bytes).digest():
            raise EnvelopeError("catalog digest mismatch")
        artifact_hash = legacy._hex32(
            value["artifact_table_sha256"], "artifact table hash")
        parsed = catalog.parse_mtrd(catalog_bytes)
        if not isinstance(value["counts"], dict) or \
                set(value["counts"]) != set(_COUNT_FIELDS):
            raise EnvelopeError("envelope counts have unknown or missing members")
        for kind in catalog.SectionKind:
            if legacy._uint(value["counts"][kind.name.lower()], "section count") != \
                    parsed.sections[kind].count:
                raise EnvelopeError("envelope section count mismatch")
        if not isinstance(value["provenance"], dict) or \
                set(value["provenance"]) != set(_PROVENANCE_FIELDS):
            raise EnvelopeError("provenance summary has unknown or missing members")
        for name in _PROVENANCE_FIELDS:
            legacy._uint(value["provenance"][name], f"provenance {name}")
        if value["provenance"] != _catalog_provenance(parsed):
            raise EnvelopeError("provenance summary does not match catalog records")
        declared_core = legacy._hex32(value["envelope_core_hash"], "envelope core hash")
        actual_core = envelope_core_hash(value)
        if declared_core != actual_core:
            raise EnvelopeError("envelope core digest mismatch")
        declared_content = legacy._hex32(value["pack_content_id"], "pack content id")
        if declared_content != pack_content_id(
                actual_core, declared_catalog_hash, artifact_hash):
            raise EnvelopeError("pack content identity mismatch")
        return PackEnvelope(value)
    except EnvelopeError:
        raise
    except (UnicodeError, ValueError, legacy.EnvelopeError, catalog_v1.CatalogError) as exc:
        raise EnvelopeError(f"envelope is invalid: {exc}") from exc
