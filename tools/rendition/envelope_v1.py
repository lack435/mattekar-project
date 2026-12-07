"""Strict ADR 0028 v1 rendition-pack JSON envelope."""

from __future__ import annotations

import hashlib
import json
import math
import struct
from dataclasses import dataclass

from tools.rendition import catalog_v1 as catalog


SCHEMA = "mattekar.rendition-pack.v1"
MAX_ENVELOPE_BYTES = 1024 * 1024
MAX_JSON_DEPTH = 16
MAX_JSON_OBJECT_MEMBERS = 65_536
MAX_JSON_ARRAY_ELEMENTS = 1_048_576
MAX_JSON_STRING_BYTES = 4096

_FIELDS = {
    "artifact_table_sha256",
    "catalog_bytes",
    "catalog_schema",
    "catalog_sha256",
    "content_contract_max",
    "content_contract_min",
    "counts",
    "envelope_core_hash",
    "pack_content_id",
    "pack_id",
    "producer_id",
    "producer_version",
    "provenance",
    "role",
    "schema",
}
_COUNT_FIELDS = tuple(kind.name.lower() for kind in catalog.SectionKind)
_PROVENANCE_FIELDS = ("clean_room", "derived_dat", "direct_dat", "project_authored")


class EnvelopeError(ValueError):
    """An envelope is malformed, excessive, or identity-inconsistent."""


def _duplicate_checked(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise EnvelopeError(f"duplicate JSON member {key!r}")
        result[key] = value
    return result


def _reject_constant(value):
    raise EnvelopeError(f"non-finite JSON number {value}")


def _parse_uint_lexeme(value):
    if (not value or (len(value) > 1 and value[0] == "0") or
            any(character < "0" or character > "9" for character in value)):
        raise EnvelopeError("JSON number is not a canonical unsigned integer")
    return int(value)


def _utf8_bytes(value, label):
    try:
        return value.encode("utf-8")
    except UnicodeEncodeError as exc:
        raise EnvelopeError(f"{label} contains an invalid Unicode scalar") from exc


def _measure_json(value):
    stack = [(value, 1)]
    while stack:
        current, depth = stack.pop()
        if depth > MAX_JSON_DEPTH:
            raise EnvelopeError("JSON nesting exceeds v1 bound")
        if isinstance(current, dict):
            if len(current) > MAX_JSON_OBJECT_MEMBERS:
                raise EnvelopeError("JSON object member count exceeds v1 bound")
            for key, child in current.items():
                if len(_utf8_bytes(key, "JSON member name")) > MAX_JSON_STRING_BYTES:
                    raise EnvelopeError("JSON member name exceeds v1 bound")
                stack.append((child, depth + 1))
        elif isinstance(current, list):
            if len(current) > MAX_JSON_ARRAY_ELEMENTS:
                raise EnvelopeError("JSON array count exceeds v1 bound")
            stack.extend((child, depth + 1) for child in current)
        elif isinstance(current, str):
            if len(_utf8_bytes(current, "JSON string")) > MAX_JSON_STRING_BYTES:
                raise EnvelopeError("JSON string exceeds v1 bound")
        elif isinstance(current, float) and not math.isfinite(current):
            raise EnvelopeError("JSON number is non-finite")


def _hex32(value, label):
    if not isinstance(value, str) or len(value) != 64 or value.lower() != value:
        raise EnvelopeError(f"{label} is not lowercase SHA-256")
    try:
        result = bytes.fromhex(value)
    except ValueError as exc:
        raise EnvelopeError(f"{label} is not lowercase SHA-256") from exc
    if len(result) != 32:
        raise EnvelopeError(f"{label} is not SHA-256")
    return result


def _uint(value, label, maximum=0xFFFFFFFF):
    if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= maximum:
        raise EnvelopeError(f"{label} is outside its unsigned range")
    return value


def _slug(value, label):
    if not isinstance(value, str):
        raise EnvelopeError(f"{label} is not text")
    catalog._bounded_ascii(value, label, catalog.MAX_PROJECT_SLUG_BYTES, catalog._PROJECT_SLUG)
    return value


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
    for name in _COUNT_FIELDS:
        fields.append(struct.pack("<I", value["counts"][name]))
    for name in _PROVENANCE_FIELDS:
        fields.append(struct.pack("<I", value["provenance"][name]))
    return fields


def envelope_core_hash(value):
    return catalog.canonical_hash("MattekarEnvelopeCoreV1", _core_fields(value))


def pack_content_id(core_hash, catalog_hash, artifact_hash):
    return catalog.canonical_hash(
        "MattekarPackContentV1", [core_hash, catalog_hash, artifact_hash]
    )


def _catalog_provenance(parsed_catalog):
    names = {
        catalog.ProvenanceKind.DIRECT_DAT: "direct_dat",
        catalog.ProvenanceKind.DERIVED_DAT: "derived_dat",
        catalog.ProvenanceKind.PROJECT_AUTHORED: "project_authored",
        catalog.ProvenanceKind.CLEAN_ROOM: "clean_room",
    }
    result = {name: 0 for name in _PROVENANCE_FIELDS}
    section = parsed_catalog.sections[catalog.SectionKind.RECORDS]
    for index in range(section.count):
        row = catalog.RECORD_STRUCT.unpack_from(
            section.payload, index * catalog.RECORD_STRUCT.size
        )
        try:
            provenance = catalog.ProvenanceKind(row[6])
        except ValueError as exc:
            raise EnvelopeError("catalog record has unknown provenance") from exc
        result[names[provenance]] += 1
    return result


def catalog_provenance(catalog_bytes):
    """Return the canonical provenance summary for already-built catalog bytes."""
    return _catalog_provenance(catalog.parse_mtrd(catalog_bytes))


@dataclass(frozen=True)
class PackEnvelope:
    value: dict[str, object]

    @staticmethod
    def create(
        *, pack_id: str, role: catalog.PackRole, producer_id: str,
        producer_version: str, content_contract_min: int,
        content_contract_max: int, catalog_bytes: bytes,
        artifact_table_sha256: bytes, provenance: dict[str, int],
    ) -> "PackEnvelope":
        parsed = catalog.parse_mtrd(catalog_bytes)
        if len(artifact_table_sha256) != 32:
            raise EnvelopeError("artifact table hash must be 32 bytes")
        declared_provenance = {
            name: _uint(provenance.get(name, 0), name) for name in _PROVENANCE_FIELDS
        }
        if set(provenance) - set(_PROVENANCE_FIELDS):
            raise EnvelopeError("provenance summary has unknown members")
        if declared_provenance != _catalog_provenance(parsed):
            raise EnvelopeError("provenance summary does not match catalog records")
        value = {
            "schema": SCHEMA,
            "pack_id": _slug(pack_id, "pack id"),
            "role": int(role),
            "producer_id": _slug(producer_id, "producer id"),
            "producer_version": _slug(producer_version, "producer version"),
            "catalog_schema": catalog.CATALOG_SCHEMA_VERSION,
            "content_contract_min": _uint(content_contract_min, "content contract minimum"),
            "content_contract_max": _uint(content_contract_max, "content contract maximum"),
            "catalog_bytes": len(catalog_bytes),
            "catalog_sha256": hashlib.sha256(catalog_bytes).hexdigest(),
            "artifact_table_sha256": artifact_table_sha256.hex(),
            "counts": {
                kind.name.lower(): parsed.sections[kind].count for kind in catalog.SectionKind
            },
            "provenance": declared_provenance,
        }
        if value["content_contract_min"] > value["content_contract_max"]:
            raise EnvelopeError("content contract interval is reversed")
        core = envelope_core_hash(value)
        value["envelope_core_hash"] = core.hex()
        value["pack_content_id"] = pack_content_id(
            core, bytes.fromhex(value["catalog_sha256"]), artifact_table_sha256
        ).hex()
        return PackEnvelope(value)

    def canonical_json(self):
        encoded = (json.dumps(
            self.value, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
        ) + "\n").encode("ascii")
        if len(encoded) > MAX_ENVELOPE_BYTES:
            raise EnvelopeError("envelope exceeds v1 byte bound")
        return encoded


def parse_envelope(
    data: bytes,
    catalog_bytes: bytes,
    *,
    expected_role: catalog.PackRole | None = None,
) -> PackEnvelope:
    if not data or len(data) > MAX_ENVELOPE_BYTES:
        raise EnvelopeError("envelope byte length is outside v1 bounds")
    try:
        text = data.decode("utf-8")
        value = json.loads(
            text,
            object_pairs_hook=_duplicate_checked,
            parse_constant=_reject_constant,
            parse_int=_parse_uint_lexeme,
        )
    except (UnicodeError, ValueError) as exc:
        if isinstance(exc, EnvelopeError):
            raise
        raise EnvelopeError(f"envelope is not strict UTF-8 JSON: {exc}") from exc
    _measure_json(value)
    if not isinstance(value, dict) or set(value) != _FIELDS:
        raise EnvelopeError("envelope has unknown or missing members")
    if value["schema"] != SCHEMA:
        raise EnvelopeError("envelope schema is unsupported")
    _slug(value["pack_id"], "pack id")
    _slug(value["producer_id"], "producer id")
    _slug(value["producer_version"], "producer version")
    try:
        role = catalog.PackRole(_uint(value["role"], "pack role", 2))
    except ValueError as exc:
        raise EnvelopeError("unknown pack role") from exc
    if expected_role is not None and role != expected_role:
        raise EnvelopeError("pack role does not match the fixed discovery root")
    if _uint(value["catalog_schema"], "catalog schema") != catalog.CATALOG_SCHEMA_VERSION:
        raise EnvelopeError("catalog schema mismatch")
    minimum = _uint(value["content_contract_min"], "content contract minimum")
    maximum = _uint(value["content_contract_max"], "content contract maximum")
    if minimum > maximum:
        raise EnvelopeError("content contract interval is reversed")
    declared_bytes = _uint(value["catalog_bytes"], "catalog bytes", catalog.MAX_CATALOG_BYTES)
    if declared_bytes != len(catalog_bytes):
        raise EnvelopeError("catalog byte declaration mismatch")
    declared_catalog_hash = _hex32(value["catalog_sha256"], "catalog hash")
    if declared_catalog_hash != hashlib.sha256(catalog_bytes).digest():
        raise EnvelopeError("catalog digest mismatch")
    artifact_hash = _hex32(value["artifact_table_sha256"], "artifact table hash")
    parsed_catalog = catalog.parse_mtrd(catalog_bytes)
    if not isinstance(value["counts"], dict) or set(value["counts"]) != set(_COUNT_FIELDS):
        raise EnvelopeError("envelope counts have unknown or missing members")
    for kind in catalog.SectionKind:
        if _uint(value["counts"][kind.name.lower()], "section count") != parsed_catalog.sections[kind].count:
            raise EnvelopeError("envelope section count mismatch")
    if not isinstance(value["provenance"], dict) or set(value["provenance"]) != set(_PROVENANCE_FIELDS):
        raise EnvelopeError("provenance summary has unknown or missing members")
    for name in _PROVENANCE_FIELDS:
        _uint(value["provenance"][name], f"provenance {name}")
    if value["provenance"] != _catalog_provenance(parsed_catalog):
        raise EnvelopeError("provenance summary does not match catalog records")
    declared_core = _hex32(value["envelope_core_hash"], "envelope core hash")
    actual_core = envelope_core_hash(value)
    if declared_core != actual_core:
        raise EnvelopeError("envelope core digest mismatch")
    declared_content = _hex32(value["pack_content_id"], "pack content id")
    if declared_content != pack_content_id(actual_core, declared_catalog_hash, artifact_hash):
        raise EnvelopeError("pack content identity mismatch")
    return PackEnvelope(value)
