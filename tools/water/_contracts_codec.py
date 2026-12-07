"""ADR 0031 P0-B water contracts_v1 binary envelope codec.

Hashing and canonical-JSON primitives, artifact build/parse, the semantic key
table, id derivation, and the P5 classifier config identity. Operates on the
frozen layout declarations.
"""

from __future__ import annotations

import hashlib
import json
import struct
import sys
from pathlib import Path
from typing import Iterable, Sequence

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water._contracts_layout import *  # noqa: F401,F403


def _fail(message: str) -> None:
    raise ContractError(message)


def _align(value: int) -> int:
    return (value + ALIGNMENT - 1) & ~(ALIGNMENT - 1)


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def _canonical(value: object) -> bytes:
    return json.dumps(
        value, sort_keys=True, separators=(",", ":"), ensure_ascii=True,
        allow_nan=False,
    ).encode("ascii")


def _pretty(value: object) -> bytes:
    return (json.dumps(
        value, sort_keys=True, indent=2, ensure_ascii=True, allow_nan=False,
    ) + "\n").encode("ascii")


def _config_hash(domain: str, value: object) -> bytes:
    return _sha(domain.encode("ascii") + b"\0" + _canonical(value))


def _domain_preimage(domain: str, *parts: bytes) -> bytes:
    output = bytearray(domain.encode("ascii") + b"\0")
    for part in parts:
        output.extend(struct.pack("<I", len(part)))
        output.extend(part)
    return bytes(output)


def _domain_hash(domain: str, *parts: bytes) -> bytes:
    return _sha(_domain_preimage(domain, *parts))


# ADR 0031 P5A whole-world geometric classifier. These frozen thresholds drive
# reconstruction_v1.classify_component and -- via P5_CLASSIFIER_CONFIG_SHA256 -- are threaded into
# the production classifier identity (f8), so any threshold change re-keys body/region ids and
# forces a fresh generation (f11). Extents are inclusive vertex spans (max - min + 1); the elevation
# gradient and near-level tests are in centimeters (the frozen source quantization). Ratios and the
# wetland fill fraction are stored as integer numerator/denominator pairs to stay exact and
# deterministic (no float comparisons). The thresholds are engineering aids tuned to the 21-body P0
# census and pinned per component by the reconstruction unit tests (AGENTS.md proportionality).
P5_CLASSIFIER_THRESHOLDS = {
    "revision": 1,
    "minimum_component_samples": 3,
    "river_side_ratio_numerator": 2,
    "river_side_ratio_denominator": 1,
    "river_gradient_centimeters": 500,
    "wetland_maximum_samples": 500,
    "wetland_fill_numerator": 3,
    "wetland_fill_denominator": 10,
    "pond_maximum_samples": 500,
    "pond_level_centimeters": 100,
}
P5_CLASSIFIER_CONFIG_SHA256 = _config_hash(
    "MattekarWaterClassifierP5ConfigV1", P5_CLASSIFIER_THRESHOLDS,
)


def _i32(value: int, label: str) -> int:
    if not -(1 << 31) <= value < (1 << 31):
        _fail(f"{label} is outside i32")
    return value


def _validate_section(section: Section) -> None:
    if not 0 < section.kind <= 0xFFFF:
        _fail("section kind is outside u16 or zero")
    if section.flags != SECTION_REQUIRED:
        _fail("v1 fixtures permit only required sections")
    if not 0 <= section.count <= MAX_SECTION_RECORDS:
        _fail("section record count exceeds v1 cap")
    if section.record_bytes:
        if len(section.payload) != section.count * section.record_bytes:
            _fail("fixed-width section span does not match count")
    elif section.count and not section.payload:
        _fail("variable-width section is empty despite nonzero count")
    elif len(section.payload) > section.count * (MAX_SEMANTIC_KEY_BYTES + 2):
        _fail("variable-width semantic key section exceeds its record cap")


def build_artifact(name: str, identities: Identities,
                   sections: Iterable[Section]) -> bytes:
    if name not in MAGICS:
        _fail("unknown water artifact magic")
    ordered = sorted(sections, key=lambda section: section.kind)
    if not ordered or len(ordered) > MAX_SECTION_COUNT:
        _fail("artifact section count is outside v1 bounds")
    if len({section.kind for section in ordered}) != len(ordered):
        _fail("artifact contains a duplicate section kind")
    expected = SECTION_LAYOUTS[name]
    if {section.kind for section in ordered} != set(expected):
        _fail(f"{name} required section set is incomplete")
    for section in ordered:
        _validate_section(section)
        if section.record_bytes != expected[section.kind][1]:
            _fail(f"{name} section {section.kind} has the wrong record width")

    directory_offset = HEADER_BYTES
    cursor = _align(directory_offset + len(ordered) * DIRECTORY_BYTES)
    rows = []
    for section in ordered:
        cursor = _align(cursor)
        rows.append((section, cursor, _sha(section.payload)))
        cursor += len(section.payload)
    file_bytes = cursor
    if file_bytes > MAX_FILE_BYTES:
        _fail("artifact exceeds v1 file cap")

    header = HEADER.pack(
        MAGICS[name], MAJOR, MINOR, HEADER_BYTES, 0, file_bytes,
        len(ordered), DIRECTORY_BYTES, SCHEMA_REVISION, directory_offset,
        identities.source, identities.registry, identities.classifier,
        identities.mesher, identities.recipe, 0,
    )
    prefix = bytearray(header)
    for section, offset, digest in rows:
        prefix.extend(DIRECTORY.pack(
            section.kind, section.flags, section.count, offset,
            len(section.payload), section.record_bytes, 0, digest,
        ))
    prefix.extend(bytes(_align(len(prefix)) - len(prefix)))
    parts = [bytes(prefix)]
    current = len(prefix)
    for section, offset, _ in rows:
        parts.append(bytes(offset - current))
        parts.append(section.payload)
        current = offset + len(section.payload)
    if current != file_bytes:
        _fail("internal artifact length mismatch")
    return b"".join(parts)


def parse_artifact(data: bytes, expected_name: str) -> ParsedArtifact:
    if expected_name not in MAGICS:
        _fail("unknown expected artifact magic")
    if not isinstance(data, bytes) or not HEADER_BYTES <= len(data) <= MAX_FILE_BYTES:
        _fail("artifact byte length is outside v1 bounds")
    fields = HEADER.unpack_from(data)
    (magic, major, minor, header_bytes, flags, file_bytes, section_count,
     directory_bytes, schema_revision, directory_offset, source_hash,
     registry_hash, classifier_hash, mesher_hash, recipe_hash, reserved) = fields
    if magic != MAGICS[expected_name] or major != MAJOR or minor != MINOR:
        _fail("artifact magic or version mismatch")
    if (header_bytes != HEADER_BYTES or file_bytes != len(data) or flags != 0 or
            directory_bytes != DIRECTORY_BYTES or
            directory_offset != HEADER_BYTES or schema_revision != SCHEMA_REVISION or
            reserved != 0):
        _fail("artifact header is not canonical v1")
    if not 0 < section_count <= MAX_SECTION_COUNT:
        _fail("artifact section count is outside v1 bounds")
    directory_end = directory_offset + section_count * DIRECTORY_BYTES
    if directory_end > len(data):
        _fail("artifact directory exceeds file bounds")
    expected = SECTION_LAYOUTS[expected_name]
    sections = []
    previous_kind = 0
    previous_end = _align(directory_end)
    if any(data[directory_end:previous_end]):
        _fail("artifact directory padding is nonzero")
    for index in range(section_count):
        row = DIRECTORY.unpack_from(data, directory_offset + index * DIRECTORY_BYTES)
        (kind, section_flags, count, offset, byte_count, record_bytes,
         directory_reserved, digest) = row
        if kind <= previous_kind or kind not in expected:
            _fail("artifact section kinds are unknown, duplicated, or unsorted")
        if (section_flags != SECTION_REQUIRED or
                record_bytes != expected[kind][1] or directory_reserved != 0):
            _fail("artifact section flags or record width are invalid")
        if count > MAX_SECTION_RECORDS or offset % ALIGNMENT:
            _fail("artifact section count or alignment is invalid")
        end = offset + byte_count
        expected_offset = _align(previous_end)
        if offset != expected_offset or end < offset or end > len(data):
            _fail("artifact section spans overlap or exceed file bounds")
        if any(data[previous_end:offset]):
            _fail("artifact inter-section padding is nonzero")
        if record_bytes and byte_count != count * record_bytes:
            _fail("artifact fixed section span does not match count")
        if (not record_bytes and
                byte_count > count * (MAX_SEMANTIC_KEY_BYTES + 2)):
            _fail("artifact variable section exceeds its record cap")
        payload = data[offset:end]
        if _sha(payload) != digest:
            _fail("artifact section hash mismatch")
        sections.append(ParsedSection(
            kind, section_flags, offset, byte_count, count, record_bytes,
            digest, payload,
        ))
        previous_kind = kind
        previous_end = end
    if set(section.kind for section in sections) != set(expected):
        _fail("artifact required section set is incomplete")
    if previous_end != len(data):
        _fail("artifact has trailing bytes")
    return ParsedArtifact(
        expected_name, flags,
        Identities(source_hash, registry_hash, classifier_hash, mesher_hash,
                   recipe_hash),
        tuple(sections), data,
    )


def _key_table(keys: Sequence[str]) -> tuple[bytes, dict[str, int]]:
    encoded = []
    for key in keys:
        try:
            raw = key.encode("ascii")
        except UnicodeEncodeError as exc:
            raise ContractError("semantic key must be ASCII") from exc
        if (not raw or len(raw) > MAX_SEMANTIC_KEY_BYTES or
                raw.decode("ascii") != key.lower()):
            _fail("semantic key must be nonempty lowercase ASCII within its cap")
        encoded.append((raw, key))
    encoded.sort()
    if len({raw for raw, _ in encoded}) != len(encoded):
        _fail("semantic key is duplicated")
    payload = bytearray()
    indices = {}
    for index, (raw, key) in enumerate(encoded):
        payload.extend(struct.pack("<H", len(raw)))
        payload.extend(raw)
        indices[key] = index
    return bytes(payload), indices


def _parse_key_table(payload: bytes, count: int) -> list[bytes]:
    cursor = 0
    rows = []
    for _ in range(count):
        if cursor + 2 > len(payload):
            _fail("semantic key length exceeds section")
        length = struct.unpack_from("<H", payload, cursor)[0]
        cursor += 2
        if (not 0 < length <= MAX_SEMANTIC_KEY_BYTES or
                cursor + length > len(payload)):
            _fail("semantic key length is outside v1 bounds")
        raw = payload[cursor:cursor + length]
        cursor += length
        try:
            text = raw.decode("ascii")
        except UnicodeDecodeError as exc:
            raise ContractError("semantic key is not ASCII") from exc
        if text != text.lower():
            _fail("semantic key is not canonical lowercase")
        rows.append(raw)
    if cursor != len(payload) or rows != sorted(rows) or len(rows) != len(set(rows)):
        _fail("semantic key table is not canonical")
    return rows


def _body_id(identities: Identities, seed: bytes, component: bytes) -> bytes:
    return _domain_hash(
        "MattekarWaterBodyV1", identities.source, identities.registry,
        identities.classifier, seed, component,
    )


def _region_id(identities: Identities, body_id: bytes, x: int, y: int) -> bytes:
    return _domain_hash(
        "MattekarWaterRegionV1", body_id, struct.pack("<ii", x, y),
        identities.mesher, identities.recipe,
    )


def _tile_id(identities: Identities, region_id: bytes, x: int, y: int) -> bytes:
    return _domain_hash(
        "MattekarWaterTileV1", region_id, struct.pack("<ii", x, y),
        identities.mesher, identities.recipe,
    )
