"""Shared strict-bounded JSON primitives for the ADR 0028 v1 authority records.

Generalised from the frozen envelope reader (``tools/rendition/envelope_v1.py``).
That module is intentionally left byte-stable and does not import this one; the
duplicated helpers here exist so the authority/manifest/install/active records can
share one strict parser without reopening the frozen envelope contract.

See docs/rendition-authority-v1.md for the frozen JSON rules these enforce.
"""

from __future__ import annotations

import json
import math
import sys
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

MAX_RECORD_BYTES = 1024 * 1024
MAX_JSON_DEPTH = 16
MAX_JSON_OBJECT_MEMBERS = 65_536
MAX_JSON_ARRAY_ELEMENTS = 1_048_576
MAX_JSON_STRING_BYTES = 4096
U64_MAX = 0xFFFFFFFFFFFFFFFF


class StrictJsonError(ValueError):
    """A record's JSON is malformed, excessive, or noncanonical."""


def _duplicate_checked(pairs):
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise StrictJsonError(f"duplicate JSON member {key!r}")
        result[key] = value
    return result


def _reject_constant(value):
    raise StrictJsonError(f"non-finite JSON number {value}")


def _parse_uint_lexeme(value):
    if (not value or (len(value) > 1 and value[0] == "0") or
            any(character < "0" or character > "9" for character in value)):
        raise StrictJsonError("JSON number is not a canonical unsigned integer")
    return int(value)


def _parse_int_lexeme(value):
    digits = value[1:] if value.startswith("-") else value
    if (
        not digits or (len(digits) > 1 and digits[0] == "0")
        or any(character < "0" or character > "9" for character in digits)
        or value == "-0"
    ):
        raise StrictJsonError("JSON number is not a canonical integer")
    return int(value)


def _utf8_bytes(value, label):
    try:
        return value.encode("utf-8")
    except UnicodeEncodeError as exc:
        raise StrictJsonError(f"{label} contains an invalid Unicode scalar") from exc


def measure(value):
    """Reject nesting/member/string bounds before a record is trusted."""
    stack = [(value, 1)]
    while stack:
        current, depth = stack.pop()
        if depth > MAX_JSON_DEPTH:
            raise StrictJsonError("JSON nesting exceeds v1 bound")
        if isinstance(current, dict):
            if len(current) > MAX_JSON_OBJECT_MEMBERS:
                raise StrictJsonError("JSON object member count exceeds v1 bound")
            for key, child in current.items():
                if len(_utf8_bytes(key, "JSON member name")) > MAX_JSON_STRING_BYTES:
                    raise StrictJsonError("JSON member name exceeds v1 bound")
                stack.append((child, depth + 1))
        elif isinstance(current, list):
            if len(current) > MAX_JSON_ARRAY_ELEMENTS:
                raise StrictJsonError("JSON array count exceeds v1 bound")
            stack.extend((child, depth + 1) for child in current)
        elif isinstance(current, str):
            if len(_utf8_bytes(current, "JSON string")) > MAX_JSON_STRING_BYTES:
                raise StrictJsonError("JSON string exceeds v1 bound")
        elif isinstance(current, float) and not math.isfinite(current):
            raise StrictJsonError("JSON number is non-finite")


def _loads(data, parse_int, *, max_bytes):
    if not isinstance(data, (bytes, bytearray)):
        raise StrictJsonError("record bytes must be raw bytes")
    if not data or len(data) > max_bytes:
        raise StrictJsonError("record byte length is outside v1 bounds")
    try:
        text = bytes(data).decode("utf-8")
        value = json.loads(
            text,
            object_pairs_hook=_duplicate_checked,
            parse_constant=_reject_constant,
            parse_int=parse_int,
        )
    except (UnicodeError, ValueError) as exc:
        if isinstance(exc, StrictJsonError):
            raise
        raise StrictJsonError(f"record is not strict UTF-8 JSON: {exc}") from exc
    measure(value)
    return value


def loads(data, *, max_bytes=MAX_RECORD_BYTES):
    """Parse strict bounded UTF-8 JSON with unsigned integer lexemes."""
    return _loads(data, _parse_uint_lexeme, max_bytes=max_bytes)


def loads_signed(data, *, max_bytes=MAX_RECORD_BYTES):
    """Parse strict bounded UTF-8 JSON with canonical signed integer lexemes."""
    return _loads(data, _parse_int_lexeme, max_bytes=max_bytes)


def require_members(value, members, label):
    """Reject unknown or missing members of a closed-schema object."""
    if not isinstance(value, dict) or set(value) != set(members):
        raise StrictJsonError(f"{label} has unknown or missing members")
    return value


def hex32(value, label):
    if not isinstance(value, str) or len(value) != 64 or value.lower() != value:
        raise StrictJsonError(f"{label} is not lowercase SHA-256")
    try:
        result = bytes.fromhex(value)
    except ValueError as exc:
        raise StrictJsonError(f"{label} is not lowercase SHA-256") from exc
    if len(result) != 32:
        raise StrictJsonError(f"{label} is not SHA-256")
    return result


def uint(value, label, maximum=0xFFFFFFFF):
    if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= maximum:
        raise StrictJsonError(f"{label} is outside its unsigned range")
    return value


def enum_value(value, enum_type, label):
    uint(value, label, 0xFF)
    try:
        return enum_type(value)
    except ValueError as exc:
        raise StrictJsonError(f"{label} is not a known {enum_type.__name__}") from exc


def slug(value, label):
    if not isinstance(value, str):
        raise StrictJsonError(f"{label} is not text")
    try:
        catalog._bounded_ascii(
            value, label, catalog.MAX_PROJECT_SLUG_BYTES, catalog._PROJECT_SLUG
        )
    except catalog.CatalogError as exc:
        raise StrictJsonError(str(exc)) from exc
    return value


def _identity_from_json(value, label):
    if not isinstance(value, dict) or len(value) != 1:
        raise StrictJsonError(f"{label} identity must name exactly one variant")
    if "did32" in value:
        return catalog.AssetIdentity.did32(uint(value["did32"], f"{label} did32"))
    if "project_slug" in value:
        return catalog.AssetIdentity.project_slug(slug(value["project_slug"], f"{label} project slug"))
    if "composite_digest" in value:
        return catalog.AssetIdentity.composite_digest(
            hex32(value["composite_digest"], f"{label} composite digest")
        )
    raise StrictJsonError(f"{label} identity variant is unknown")


def _qualifiers_from_json(rows, label):
    # Only called when the member is present; an explicit null or empty array is
    # noncanonical (the contract omits `qualifiers` entirely when there are none).
    if not isinstance(rows, list) or not rows:
        raise StrictJsonError(f"{label} qualifiers must be a nonempty array when present")
    result = []
    for row in rows:
        if not isinstance(row, dict) or "tag" not in row:
            raise StrictJsonError(f"{label} qualifier is malformed")
        tag = enum_value(row["tag"], catalog.QualifierTag, f"{label} qualifier tag")
        expected = catalog._QUALIFIER_TYPES[tag]
        if expected == catalog.QualifierValueKind.UINT32:
            if set(row) != {"tag", "uint32"}:
                raise StrictJsonError(f"{label} uint32 qualifier has unknown or missing members")
            value = uint(row["uint32"], f"{label} qualifier value")
        elif expected == catalog.QualifierValueKind.ASCII_SLUG:
            if set(row) != {"tag", "slug"}:
                raise StrictJsonError(f"{label} slug qualifier has unknown or missing members")
            value = row["slug"]
            if not isinstance(value, str):
                raise StrictJsonError(f"{label} slug qualifier value is not text")
        else:
            raise StrictJsonError("v1 defines no key-valued qualifier")
        result.append(catalog.AssetQualifier(tag, value))
    return tuple(result)


def key_from_json(value, label="asset key"):
    """Rebuild a canonical ``catalog.AssetKey`` from its structural JSON object.

    Rejects any object whose reconstructed canonical bytes are noncanonical, so
    exactly one JSON form maps to one key.
    """
    if not isinstance(value, dict):
        raise StrictJsonError(f"{label} is not an object")
    namespace = enum_value(value.get("namespace"), catalog.Namespace, f"{label} namespace") \
        if "namespace" in value else None
    if namespace is None:
        raise StrictJsonError(f"{label} is missing its namespace")
    required = {"namespace", "kind", "identity"}
    optional = {"qualifiers"}
    if namespace == catalog.Namespace.AC_LANGUAGE:
        required = required | {"locale"}
    members = set(value)
    if not required <= members or not members <= (required | optional):
        raise StrictJsonError(f"{label} has unknown or missing members")
    kind = enum_value(value["kind"], catalog.AssetKind, f"{label} kind")
    locale = None
    if namespace == catalog.Namespace.AC_LANGUAGE:
        locale = value["locale"]
        if not isinstance(locale, str):
            raise StrictJsonError(f"{label} locale is not text")
    identity = _identity_from_json(value["identity"], label)
    qualifiers = _qualifiers_from_json(value["qualifiers"], label) if "qualifiers" in value else ()
    key = catalog.AssetKey(namespace, kind, identity, qualifiers, locale)
    try:
        key.canonical_bytes()
    except catalog.CatalogError as exc:
        raise StrictJsonError(f"{label} is not canonical: {exc}") from exc
    return key


def key_to_json(key):
    """Serialize a ``catalog.AssetKey`` to its canonical structural JSON object."""
    key.canonical_bytes()
    result = {"namespace": int(key.namespace), "kind": int(key.kind)}
    if key.namespace == catalog.Namespace.AC_LANGUAGE:
        result["locale"] = key.language_locale
    identity = key.identity
    if identity.kind == catalog.IdentityKind.DID32:
        result["identity"] = {"did32": int(identity.value)}
    elif identity.kind == catalog.IdentityKind.PROJECT_SLUG:
        result["identity"] = {"project_slug": identity.value}
    else:
        result["identity"] = {"composite_digest": bytes(identity.value).hex()}
    if key.qualifiers:
        rows = []
        for qualifier in key.qualifiers:
            if catalog._QUALIFIER_TYPES[qualifier.tag] == catalog.QualifierValueKind.UINT32:
                rows.append({"tag": int(qualifier.tag), "uint32": int(qualifier.value)})
            else:
                rows.append({"tag": int(qualifier.tag), "slug": qualifier.value})
        result["qualifiers"] = rows
    return result


def canonical_bytes(value, *, max_bytes=MAX_RECORD_BYTES, label="record"):
    """Serialize a record to its canonical bytes (sorted keys, ascii, trailing LF).

    Matches ``envelope_v1.PackEnvelope.canonical_json`` byte-for-byte so the
    atomic publisher and the in-memory checksum see identical bytes.
    """
    encoded = (json.dumps(
        value, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
    ) + "\n").encode("ascii")
    if len(encoded) > max_bytes:
        raise StrictJsonError(f"{label} exceeds v1 byte bound")
    return encoded


def publish(path, value, *, max_bytes=MAX_RECORD_BYTES, label="record"):
    """Atomically publish a record through the shared manifest writer.

    Reproduces ``canonical_bytes`` exactly: never ``Path.write_text`` or an
    in-place writer (ADR 0028 / docs/rendition-authority-v1.md publication rule).
    """
    canonical_bytes(value, max_bytes=max_bytes, label=label)
    tools_dir = str(Path(__file__).resolve().parents[2] / "ue" / "Tools")
    sys.path.insert(0, tools_dir)
    try:
        import manifest_io
    finally:
        sys.path.remove(tools_dir)
    manifest_io.write_json_atomic(
        str(path), value, indent=2, sort_keys=True, allow_nan=False,
        trailing_newline=True, newline="\n", encoding="ascii",
    )
