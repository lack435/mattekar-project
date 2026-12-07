"""ADR 0030 P0-B biome contracts_v1 binary codec and deterministic primitives.

Hashing / canonical helpers, the common-envelope build/parse, semantic key
tables, record views, geometry and placement primitives, the ACBO bounds codec,
and landblock topology + zone-id derivation. Operates on the frozen layout.
"""

from __future__ import annotations

import hashlib
import json
import math
import struct
import sys
from pathlib import Path
from typing import Any, Iterable, Sequence

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import strict_json

from tools.biome._contracts_layout import *  # noqa: F401,F403


def _fail(message: str) -> None:
    raise ContractError(message)


def _align(value: int) -> int:
    return (value + ALIGNMENT - 1) & ~(ALIGNMENT - 1)


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def _canonical(value: object) -> bytes:
    return strict_json.canonical_bytes(value, label="biome contract value")


def _pretty(value: object) -> bytes:
    return (json.dumps(
        value, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False
    ) + "\n").encode("ascii")


def _domain_hash(domain: str, *parts: bytes) -> bytes:
    encoded = bytearray(domain.encode("ascii") + b"\0")
    for part in parts:
        encoded.extend(struct.pack("<I", len(part)))
        encoded.extend(part)
    return _sha(bytes(encoded))


def _config_hash(domain: str, value: object) -> bytes:
    return _domain_hash(domain, _canonical(value))


def _validate_section(name: str, section: Section) -> None:
    expected = SECTION_LAYOUTS[name].get(section.kind)
    if expected is None:
        _fail(f"{name} section kind {section.kind} is unknown")
    if section.flags != SECTION_REQUIRED:
        _fail(f"{name} section {section.kind} flags are invalid")
    if section.count < 0 or section.count > MAX_SECTION_RECORDS:
        _fail(f"{name} section {section.kind} count is invalid")
    if section.record_bytes != expected[1]:
        _fail(f"{name} section {section.kind} record width is invalid")
    if section.record_bytes and len(section.payload) != section.count * section.record_bytes:
        _fail(f"{name} section {section.kind} byte/count span is invalid")


def build_artifact(name: str, identities: Identities, sections: Sequence[Section]) -> bytes:
    if name not in MAGICS:
        _fail(f"unknown artifact {name}")
    ordered = sorted(sections, key=lambda section: section.kind)
    expected_kinds = set(SECTION_LAYOUTS[name])
    if {section.kind for section in ordered} != expected_kinds:
        _fail(f"{name} required section set is incomplete")
    if len(ordered) > MAX_SECTION_COUNT:
        _fail(f"{name} has too many sections")
    for section in ordered:
        _validate_section(name, section)
    directory_offset = COMMON_HEADER_BYTES
    cursor = _align(COMMON_HEADER_BYTES + len(ordered) * DIRECTORY_BYTES)
    directories: list[bytes] = []
    payloads: list[tuple[int, bytes]] = []
    for section in ordered:
        offset = cursor
        directories.append(DIRECTORY.pack(
            section.kind, section.flags, section.count, offset, len(section.payload),
            section.record_bytes, 0, _sha(section.payload),
        ))
        payloads.append((offset, section.payload))
        cursor = _align(offset + len(section.payload))
    file_bytes = cursor
    if file_bytes > MAX_FILE_BYTES:
        _fail(f"{name} exceeds the file cap")
    header = COMMON_HEADER.pack(
        MAGICS[name], MAJOR, MINOR, COMMON_HEADER_BYTES, 0, file_bytes,
        len(ordered), DIRECTORY_BYTES, SCHEMA_REVISION, directory_offset,
        identities.source, identities.input, identities.registry, identities.bounds,
        identities.water, identities.exclusion, identities.classifier, identities.recipe,
        identities.producer, 0,
    )
    output = bytearray(file_bytes)
    output[:COMMON_HEADER_BYTES] = header
    directory_bytes = b"".join(directories)
    output[directory_offset:directory_offset + len(directory_bytes)] = directory_bytes
    for offset, payload in payloads:
        output[offset:offset + len(payload)] = payload
    return bytes(output)


def parse_artifact(data: bytes, expected_name: str) -> ParsedArtifact:
    if expected_name not in MAGICS or len(data) < COMMON_HEADER_BYTES:
        _fail(f"{expected_name} is truncated")
    values = COMMON_HEADER.unpack_from(data)
    (
        magic, major, minor, header_bytes, flags, file_bytes, section_count,
        directory_bytes, schema_revision, directory_offset, *tail,
    ) = values
    identities = Identities(*tail[:9])
    reserved = tail[9]
    if (magic, major, minor, header_bytes, flags, schema_revision, reserved) != (
        MAGICS[expected_name], MAJOR, MINOR, COMMON_HEADER_BYTES, 0, SCHEMA_REVISION, 0
    ):
        _fail(f"{expected_name} magic, version, or header is invalid")
    if file_bytes != len(data) or file_bytes > MAX_FILE_BYTES:
        _fail(f"{expected_name} file length is invalid")
    if directory_bytes != DIRECTORY_BYTES or directory_offset != COMMON_HEADER_BYTES:
        _fail(f"{expected_name} directory shape is invalid")
    if section_count != len(SECTION_LAYOUTS[expected_name]) or section_count > MAX_SECTION_COUNT:
        _fail(f"{expected_name} section count is invalid")
    directory_end = directory_offset + section_count * DIRECTORY_BYTES
    first_payload = _align(directory_end)
    if directory_end > len(data) or any(data[directory_end:first_payload]):
        _fail(f"{expected_name} directory padding is not canonical")
    sections: list[ParsedSection] = []
    expected_cursor = first_payload
    prior_kind = 0
    for index in range(section_count):
        offset = directory_offset + index * DIRECTORY_BYTES
        kind, section_flags, count, payload_offset, byte_count, record_bytes, zero, digest = (
            DIRECTORY.unpack_from(data, offset)
        )
        if zero != 0 or kind <= prior_kind or kind not in SECTION_LAYOUTS[expected_name]:
            _fail(f"{expected_name} section directory is duplicated, unsorted, or unknown")
        if payload_offset != expected_cursor or payload_offset % ALIGNMENT:
            _fail(f"{expected_name} section layout has a gap, overlap, or alignment error")
        end = payload_offset + byte_count
        if end > len(data):
            _fail(f"{expected_name} section exceeds the file")
        padded_end = _align(end)
        if padded_end > len(data) or any(data[end:padded_end]):
            _fail(f"{expected_name} section padding is not canonical")
        payload = data[payload_offset:end]
        section = Section(kind, payload, count, record_bytes, section_flags)
        _validate_section(expected_name, section)
        if _sha(payload) != digest:
            _fail(f"{expected_name} section hash mismatch")
        sections.append(ParsedSection(
            kind, section_flags, count, payload_offset, byte_count, record_bytes,
            digest, payload,
        ))
        prior_kind = kind
        expected_cursor = padded_end
    if expected_cursor != len(data):
        _fail(f"{expected_name} has trailing bytes")
    return ParsedArtifact(expected_name, identities, tuple(sections))


def _key_table(keys: Iterable[str]) -> tuple[bytes, dict[str, int]]:
    ordered = sorted(keys, key=lambda value: value.encode("ascii"))
    if len(ordered) != len(set(ordered)):
        _fail("semantic keys must be unique")
    output = bytearray()
    indices: dict[str, int] = {}
    for index, key in enumerate(ordered):
        try:
            raw = key.encode("ascii")
        except UnicodeError as error:
            raise ContractError("semantic keys must be ASCII") from error
        if not raw or len(raw) > MAX_KEY_BYTES or key != key.lower():
            _fail("semantic keys must be bounded lowercase ASCII")
        output.extend(struct.pack("<H", len(raw)))
        output.extend(raw)
        output.extend(_sha(raw))
        indices[key] = index
    return bytes(output), indices


def _parse_key_table(payload: bytes, count: int) -> list[bytes]:
    keys: list[bytes] = []
    offset = 0
    for _index in range(count):
        if len(payload) - offset < 2:
            _fail("semantic key table is truncated")
        length = struct.unpack_from("<H", payload, offset)[0]
        offset += 2
        end = offset + length
        digest_end = end + 32
        if not length or length > MAX_KEY_BYTES or digest_end > len(payload):
            _fail("semantic key table has an invalid entry")
        raw = payload[offset:end]
        digest = payload[end:digest_end]
        try:
            text = raw.decode("ascii")
        except UnicodeError as error:
            raise ContractError("semantic key table is not ASCII") from error
        if text != text.lower() or _sha(raw) != digest:
            _fail("semantic key digest or canonical form is invalid")
        keys.append(raw)
        offset = digest_end
    if offset != len(payload) or keys != sorted(keys) or len(keys) != len(set(keys)):
        _fail("semantic key table has trailing, unsorted, or duplicate entries")
    return keys


def _records(parsed: ParsedArtifact, kind: int, layout: struct.Struct) -> list[list[Any]]:
    section = next(section for section in parsed.sections if section.kind == kind)
    return [list(layout.unpack_from(section.payload, offset))
            for offset in range(0, len(section.payload), layout.size)]


def _strict_convex_ccw(points: Sequence[Sequence[int]]) -> bool:
    if not 3 <= len(points) <= MAX_CLEARANCE_POLYGON_POINTS:
        return False
    for edge_index, first in enumerate(points):
        second_index = (edge_index + 1) % len(points)
        second = points[second_index]
        edge_x = second[0] - first[0]
        edge_y = second[1] - first[1]
        for point_index, point in enumerate(points):
            if point_index in (edge_index, second_index):
                continue
            if edge_x * (point[1] - first[1]) - edge_y * (point[0] - first[0]) <= 0:
                return False
    return True


def _pack(rows: Sequence[Sequence[Any]], layout: struct.Struct) -> bytes:
    return b"".join(layout.pack(*row) for row in rows)


def _round_half_away(value: float, scale: int = 1) -> int:
    if not math.isfinite(value):
        _fail("numeric input must be finite")
    scaled = value * scale
    if scaled >= 0:
        return int(math.floor(scaled + 0.5))
    return int(math.ceil(scaled - 0.5))


def _q16_16(value: float) -> int:
    maximum = 65535 + 65535 / 65536
    if not math.isfinite(value) or value < 0 or value > maximum:
        _fail("scale is outside unsigned Q16.16 range")
    return _round_half_away(value, 65536)


def _turn_i16(value: float) -> int:
    if not math.isfinite(value):
        _fail("turn input must be finite")
    wrapped = ((value + 0.5) % 1.0) - 0.5
    result = _round_half_away(wrapped, 32768)
    return -16384 if result == 16384 else result


def _quality_rank(placement_key: bytes) -> bytes:
    return _sha(b"MattekarBiomeQualityRankV1\0" + placement_key)


def _placement_sort_key(
    placement: Sequence[Any], keys: Sequence[bytes]
) -> tuple[bytes, int, bytes, bytes]:
    return placement[1], placement[3], keys[placement[10]], placement[24]


def _placement_preimage(
    source: bytes, zone: bytes, landblock: int, layer: int, candidate_x: int,
    candidate_y: int, stratum: int, salt: int, profile: bytes, species: bytes,
    x_cm: int, y_cm: int, z_cm: int, scale: int, yaw: int, pitch: int, roll: int,
    profile_revision: int, recipe_id: int, recipe_revision: int,
    source_producer_revision: int, schema_revision: int,
) -> bytes:
    output = bytearray()
    output.extend(source)
    output.extend(zone)
    output.extend(struct.pack(
        "<IIIIHQ", landblock, layer, candidate_x, candidate_y, stratum, salt
    ))
    for key in (profile, species):
        output.extend(struct.pack("<H", len(key)))
        output.extend(key)
    output.extend(struct.pack(
        "<iiiIhhhIIIII", x_cm, y_cm, z_cm, scale, yaw, pitch, roll,
        profile_revision, recipe_id, recipe_revision, source_producer_revision,
        schema_revision,
    ))
    return bytes(output)


def _placement_key(preimage: bytes) -> bytes:
    return _sha(b"MattekarBiomePlacementV1\0" + preimage)


def _bound_id(
    key: bytes, source_mesh: bytes, producer_revision: int, review_revision: int,
    geometry: bytes,
) -> bytes:
    return _sha(
        b"MattekarBiomeDynamicBoundV1\0" + key + source_mesh
        + struct.pack("<II", producer_revision, review_revision) + geometry
    )


def build_acbo(
    source_hash: bytes, mesh_catalog_hash: bytes,
    records: Sequence[tuple[str, tuple[int, ...], bytes, int, int]],
    producer_revision: int,
) -> bytes:
    key_payload, indices = _key_table(row[0] for row in records)
    packed_rows = []
    for key, geometry, source_mesh, row_producer, review_revision in sorted(
        records, key=lambda row: row[0].encode("ascii")
    ):
        if len(geometry) != 11:
            _fail("ACBO geometry tuple is invalid")
        geometry_bytes = struct.pack("<iiiiiiiiiII", *geometry)
        raw_key = key.encode("ascii")
        bound = _bound_id(
            raw_key, source_mesh, row_producer, review_revision, geometry_bytes
        )
        packed_rows.append(ACBO_RECORD.pack(
            indices[key], _sha(raw_key), bound, *geometry, source_mesh,
            row_producer, review_revision,
        ))
    record_payload = b"".join(packed_rows)
    key_offset = _align(ACBO_HEADER.size + len(record_payload))
    file_bytes = key_offset + len(key_payload)
    if file_bytes > MAX_FILE_BYTES:
        _fail("ACBO exceeds the file cap")
    header = ACBO_HEADER.pack(
        ACBO_MAGIC, MAJOR, MINOR, ACBO_HEADER.size, file_bytes, len(packed_rows),
        ACBO_RECORD.size, len(packed_rows), key_offset, len(key_payload), source_hash,
        mesh_catalog_hash, producer_revision, _sha(record_payload), _sha(key_payload), 0, 0,
    )
    output = bytearray(file_bytes)
    output[:len(header)] = header
    output[len(header):len(header) + len(record_payload)] = record_payload
    output[key_offset:key_offset + len(key_payload)] = key_payload
    return bytes(output)


def parse_acbo(data: bytes) -> tuple[list[bytes], list[list[Any]], dict[str, Any]]:
    if len(data) < ACBO_HEADER.size:
        _fail("ACBO is truncated")
    values = ACBO_HEADER.unpack_from(data)
    (
        magic, major, minor, header_bytes, file_bytes, record_count, record_bytes,
        key_count, key_offset, key_bytes, source_hash, mesh_catalog_hash,
        producer_revision, records_hash, keys_hash, reserved0, reserved1,
    ) = values
    if (magic, major, minor, header_bytes, file_bytes, record_bytes, reserved0, reserved1) != (
        ACBO_MAGIC, MAJOR, MINOR, ACBO_HEADER.size, len(data), ACBO_RECORD.size, 0, 0
    ):
        _fail("ACBO header is invalid")
    if record_count != key_count or record_count > MAX_SECTION_RECORDS:
        _fail("ACBO record/key count is invalid")
    record_end = ACBO_HEADER.size + record_count * ACBO_RECORD.size
    if key_offset != _align(record_end) or key_offset + key_bytes != len(data):
        _fail("ACBO spans or trailing bytes are invalid")
    if any(data[record_end:key_offset]):
        _fail("ACBO padding is not canonical")
    record_payload = data[ACBO_HEADER.size:record_end]
    key_payload = data[key_offset:]
    if _sha(record_payload) != records_hash or _sha(key_payload) != keys_hash:
        _fail("ACBO payload hash mismatch")
    keys = _parse_key_table(key_payload, key_count)
    records = [list(ACBO_RECORD.unpack_from(record_payload, offset))
               for offset in range(0, len(record_payload), ACBO_RECORD.size)]
    seen: set[int] = set()
    for record in records:
        index = record[0]
        if index >= len(keys) or index in seen or record[1] != _sha(keys[index]):
            _fail("ACBO key references are not one-to-one")
        seen.add(index)
        geometry = tuple(record[3:14])
        if record[12] <= 0 or record[10] > record[11]:
            _fail("ACBO geometry extents are invalid")
        if record[13] not in (BoundShape.CIRCLE, BoundShape.CAPSULE):
            _fail("ACBO shape is invalid")
        geometry_bytes = struct.pack("<iiiiiiiiiII", *geometry)
        expected_bound = _bound_id(
            keys[index], record[14], record[15], record[16], geometry_bytes
        )
        if record[2] != expected_bound:
            _fail("ACBO BoundId does not reproduce")
    return keys, records, {
        "source_sha256": source_hash.hex(),
        "mesh_catalog_sha256": mesh_catalog_hash.hex(),
        "producer_revision": producer_revision,
    }


def _neighbor_landblocks(center: int) -> list[int]:
    x = center >> 8
    y = center & 0xFF
    if center > 0xFEFE or x > 0xFE or y > 0xFE:
        _fail("landblock is outside the 255x255 exterior grid")
    output = []
    for dx, dy in (
        (-1, -1), (-1, 0), (-1, 1), (0, -1),
        (0, 1), (1, -1), (1, 0), (1, 1),
    ):
        neighbor_x = x + dx
        neighbor_y = y + dy
        output.append(
            WORLD_BOUNDARY_LANDBLOCK
            if neighbor_x < 0 or neighbor_x > 0xFE or neighbor_y < 0 or neighbor_y > 0xFE
            else (neighbor_x << 8) | neighbor_y
        )
    return output


def _zone_id(
    source: bytes,
    classifier: bytes,
    landblock: int,
    profile: bytes,
    profile_revision: int,
    cells: Sequence[Sequence[Any]],
) -> bytes:
    if profile_revision <= 0 or not cells:
        _fail("zone profile revision and member cells are required")
    ordered = sorted(cells, key=lambda row: (row[2], row[1]))
    if list(cells) != ordered:
        _fail("zone member cells are not in canonical y/x order")
    if any(row[0] != landblock for row in cells):
        _fail("zone member cell landblock mismatch")
    lowest = struct.pack("<IHH", landblock, ordered[0][1], ordered[0][2])
    cell_digest = _sha(b"".join(EXCLUSION_CELL.pack(*row) for row in ordered))
    return _domain_hash(
        "MattekarBiomeZoneV1",
        source,
        classifier,
        struct.pack("<I", profile_revision),
        struct.pack("<I", landblock),
        lowest,
        profile,
        cell_digest,
    )
