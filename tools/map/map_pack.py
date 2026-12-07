#!/usr/bin/env python3
"""Build and validate the ADR 0026 compact map pack.

The pack contains the four deterministic map exports without outer
compression. Its small embedded manifest describes the payloads and safety
bounds; a separate identity document binds release/download metadata to the
complete pack bytes.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import tempfile
from typing import BinaryIO
import uuid
import zlib


PACK_MAGIC = b"ACMP"
PACK_FORMAT = 2
PACK_HEADER = struct.Struct("<4sIIIIIQ32s")
PACK_HEADER_BYTES = PACK_HEADER.size
MANIFEST_SCHEMA = "mattekar.map-pack-manifest.v1"
IDENTITY_SCHEMA = "mattekar.map-pack-identity.v1"
SOURCE_SCHEMA = "mattekar.map-source-identity.v1"
GENERATOR_VERSION = 1
INVALID_ARTIFACT_EXIT_CODE = 20
TRANSIENT_IO_EXIT_CODE = 21

MAX_PACK_BYTES = 1536 * 1024 * 1024
TARGET_PACK_BYTES = 750 * 1024 * 1024
MAX_MANIFEST_BYTES = 1024 * 1024
MAX_IDENTITY_BYTES = 4 * 1024 * 1024
MAX_COMPONENTS = 16
MAX_LANDBLOCKS = 255 * 255
MAX_PLACEMENTS = 5_000_000
MAX_FOOTPRINT_MODELS = 65535
MIN_FOOTPRINT_VERTICES = 3
MAX_FOOTPRINT_VERTICES = 32
COPY_BYTES = 1024 * 1024

COMPONENTS = (
    ("terrain_world", "terrain_world.bin", b"ACTW", 1),
    ("terrain_control", "terrain_control.bin", b"ACTC", 3),
    ("landblock_objects", "landblock_objects.bin", b"ACPL", 2),
    ("building_footprints", "building_footprints.bin", b"ACMF", 1),
)


class MapPackError(ValueError):
    """A bounded map pack or source validation failure."""


def _canonical_json(value: object, label: str = "JSON") -> bytes:
    # Python 3.15's json.loads accepts nesting its encoder cannot re-encode: a decoded
    # untrusted document can still overflow here, so fail as a validation error (#5278).
    try:
        return (json.dumps(value, ensure_ascii=True, separators=(",", ":"),
                           sort_keys=True) + "\n").encode("ascii")
    except RecursionError as exc:
        raise MapPackError(f"{label}: nested too deeply to canonicalize") from exc


def _sha256_file(path: Path, offset: int = 0, length: int | None = None) -> str:
    digest = hashlib.sha256()
    remaining = length
    with path.open("rb") as stream:
        stream.seek(offset)
        while remaining is None or remaining > 0:
            request = COPY_BYTES if remaining is None else min(COPY_BYTES, remaining)
            chunk = stream.read(request)
            if not chunk:
                break
            digest.update(chunk)
            if remaining is not None:
                remaining -= len(chunk)
    if remaining not in (None, 0):
        raise MapPackError(f"short read while hashing {path}")
    return digest.hexdigest()


def _read_exact(stream: BinaryIO, count: int, label: str) -> bytes:
    payload = stream.read(count)
    if len(payload) != count:
        raise MapPackError(f"{label}: truncated; wanted {count} bytes, got {len(payload)}")
    return payload


def _require_int(value: object, label: str, minimum: int, maximum: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise MapPackError(f"{label}: expected integer")
    if value < minimum or value > maximum:
        raise MapPackError(f"{label}: {value} outside [{minimum}, {maximum}]")
    return value


def _require_sha256(value: object, label: str) -> str:
    if not isinstance(value, str) or len(value) != 64:
        raise MapPackError(f"{label}: expected lowercase SHA-256")
    if value != value.lower() or any(c not in "0123456789abcdef" for c in value):
        raise MapPackError(f"{label}: expected lowercase SHA-256")
    return value


def _load_json(path: Path, label: str) -> dict[str, object]:
    try:
        size = path.stat().st_size
        if size > MAX_IDENTITY_BYTES:
            raise MapPackError(
                f"{label}: {size} bytes exceeds {MAX_IDENTITY_BYTES}-byte limit")
        with path.open("rb") as stream:
            payload = stream.read(MAX_IDENTITY_BYTES + 1)
        if len(payload) > MAX_IDENTITY_BYTES:
            raise MapPackError(
                f"{label}: content exceeds {MAX_IDENTITY_BYTES}-byte limit")
        value = json.loads(payload.decode("ascii"))
    except MapPackError:
        raise
    except (OSError, UnicodeError, json.JSONDecodeError, RecursionError,
            ValueError, MemoryError) as exc:
        raise MapPackError(f"{label}: cannot read {path}: {exc}") from exc
    if not isinstance(value, dict):
        raise MapPackError(f"{label}: root must be an object")
    return value


def _actw_info(path: Path) -> dict[str, object]:
    size = path.stat().st_size
    with path.open("rb") as stream:
        header = _read_exact(stream, 22, "ACTW header")
        magic, version, vertex_dim, cell_size, count, height_count = struct.unpack(
            "<4sIHfII", header)
        if magic != b"ACTW" or version != 1:
            raise MapPackError("terrain_world: expected ACTW v1")
        if (vertex_dim != 9 or height_count != 256 or not math.isfinite(cell_size)
                or cell_size != 24.0):
            raise MapPackError("terrain_world: invalid dimensions or cell size")
        _require_int(count, "terrain_world.landblock_count", 1, MAX_LANDBLOCKS)
        height_bytes = _read_exact(stream, height_count * 4, "ACTW height table")
        heights = struct.unpack(f"<{height_count}f", height_bytes)
        if not all(math.isfinite(value) for value in heights):
            raise MapPackError("terrain_world: non-finite height table value")
        record_bytes = 2 + vertex_dim * vertex_dim * 3
        expected = 22 + len(height_bytes) + count * record_bytes
        if size != expected:
            raise MapPackError(f"terrain_world: length {size} != {expected}")
        words: list[int] = []
        source_digest = hashlib.sha256(b"ACTW-NORMALIZED-RECORDS-V1\0")
        source_digest.update(struct.pack("<I", 0x13000000))
        source_digest.update(struct.pack("<I", len(height_bytes)))
        source_digest.update(height_bytes)
        previous = -1
        for index in range(count):
            record = _read_exact(stream, record_bytes, f"ACTW record {index}")
            x, y = record[0], record[1]
            if x > 254 or y > 254:
                raise MapPackError(f"terrain_world: block ({x},{y}) outside 0..254")
            word = (x << 8) | y
            if word <= previous:
                raise MapPackError("terrain_world: landblock words must be unique and sorted")
            previous = word
            words.append(word)
            source_digest.update(struct.pack("<II", (word << 16) | 0xFFFF, len(record) - 2))
            source_digest.update(record[2:])
    return {
        "magic": "ACTW", "version": version, "bytes": size,
        "vertex_dim": vertex_dim, "cell_size_m": cell_size,
        "landblock_count": count, "words": words,
        "normalized_record_sha256": source_digest.hexdigest(),
    }


def _inflate_exact(payload: bytes, expected: int, word: int) -> None:
    decoder = zlib.decompressobj()
    try:
        raw = decoder.decompress(payload, expected + 1)
    except zlib.error as exc:
        raise MapPackError(f"terrain_control: 0x{word:04X} zlib failure: {exc}") from exc
    if (len(raw) != expected or not decoder.eof or decoder.unused_data
            or decoder.unconsumed_tail):
        raise MapPackError(
            f"terrain_control: 0x{word:04X} decoded {len(raw)} bytes, expected {expected}")


def _actc_info(path: Path, deep: bool) -> dict[str, object]:
    size = path.stat().st_size
    with path.open("rb") as stream:
        magic, version, resolution, count = struct.unpack(
            "<4sIHI", _read_exact(stream, 14, "ACTC header"))
        if magic != b"ACTC" or version != 3:
            raise MapPackError("terrain_control: expected ACTC v3")
        _require_int(
            resolution, "terrain_control.resolution", 128, 128)
        _require_int(count, "terrain_control.landblock_count", 1, MAX_LANDBLOCKS)
        index_end = 14 + count * 20
        if index_end > size:
            raise MapPackError("terrain_control: index exceeds component")
        index = _read_exact(stream, count * 20, "ACTC index")
        words: list[int] = []
        ranges: list[tuple[int, int, int]] = []
        expected_payload = index_end
        source_digest = hashlib.sha256(b"ACTC-NORMALIZED-RECORDS-V1\0")
        previous = -1
        for position in range(count):
            entry = position * 20
            word, kind, pad = struct.unpack_from("<HBB", index, entry)
            uniform = index[entry + 4:entry + 8]
            comp_len, offset = struct.unpack_from("<IQ", index, entry + 8)
            if word <= previous or (word >> 8) > 254 or (word & 0xFF) > 254:
                raise MapPackError("terrain_control: landblock words must be in range, unique, and sorted")
            if pad != 0:
                raise MapPackError(f"terrain_control: 0x{word:04X} nonzero reserved byte")
            previous = word
            words.append(word)
            source_digest.update(struct.pack("<H", word))
            source_digest.update(bytes((kind,)))
            if kind == 0:
                if comp_len != 0 or offset != 0:
                    raise MapPackError(f"terrain_control: 0x{word:04X} invalid uniform entry")
                source_digest.update(uniform)
            elif kind == 1:
                if (comp_len == 0 or offset != expected_payload
                        or offset + comp_len > size):
                    raise MapPackError(f"terrain_control: 0x{word:04X} payload outside component")
                ranges.append((offset, offset + comp_len, word))
                expected_payload += comp_len
                stream_position = stream.tell()
                stream.seek(offset)
                payload = _read_exact(stream, comp_len, f"ACTC payload 0x{word:04X}")
                stream.seek(stream_position)
                source_digest.update(struct.pack("<I", len(payload)))
                source_digest.update(payload)
                if deep:
                    _inflate_exact(payload, resolution * resolution * 4, word)
            else:
                raise MapPackError(f"terrain_control: 0x{word:04X} unknown kind {kind}")
        ordered = sorted(ranges)
        for left, right in zip(ordered, ordered[1:]):
            if left[1] > right[0]:
                raise MapPackError(
                    f"terrain_control: overlapping payloads 0x{left[2]:04X}/0x{right[2]:04X}")
        if expected_payload != size:
            raise MapPackError("terrain_control: payload has trailing bytes")
    return {
        "magic": "ACTC", "version": version, "bytes": size,
        "resolution": resolution, "landblock_count": count, "words": words,
        "normalized_record_sha256": source_digest.hexdigest(),
    }


def _acpl_info(path: Path) -> dict[str, object]:
    size = path.stat().st_size
    with path.open("rb") as stream:
        magic, version, count = struct.unpack("<4sII", _read_exact(stream, 12, "ACPL header"))
        if magic != b"ACPL" or version != 2:
            raise MapPackError("landblock_objects: expected ACPL v2")
        _require_int(count, "landblock_objects.landblock_count", 0, MAX_LANDBLOCKS)
        table_end = 12 + count * 14
        if table_end > size:
            raise MapPackError("landblock_objects: table exceeds component")
        table = _read_exact(stream, count * 14, "ACPL table")
        words: list[int] = []
        ranges: list[tuple[int, int, int]] = []
        total_placements = 0
        expected_payload = table_end
        previous = -1
        source_digest = hashlib.sha256(b"ACPL-NORMALIZED-RECORDS-V1\0")
        for position in range(count):
            word, item_count, offset = struct.unpack_from("<HIQ", table, position * 14)
            if word <= previous or (word >> 8) > 254 or (word & 0xFF) > 254:
                raise MapPackError("landblock_objects: landblock words must be in range, unique, and sorted")
            previous = word
            words.append(word)
            total_placements += item_count
            if total_placements > MAX_PLACEMENTS:
                raise MapPackError("landblock_objects: placement count exceeds safety bound")
            payload_bytes = item_count * 40
            if offset != expected_payload or offset + payload_bytes > size:
                raise MapPackError(f"landblock_objects: 0x{word:04X} payload outside component")
            expected_payload += payload_bytes
            ranges.append((offset, offset + payload_bytes, word))
            stream_position = stream.tell()
            stream.seek(offset)
            payload = _read_exact(stream, payload_bytes, f"ACPL payload 0x{word:04X}")
            stream.seek(stream_position)
            source_digest.update(struct.pack("<II", (word << 16) | 0xFFFE, payload_bytes))
            source_digest.update(payload)
            for item in range(item_count):
                record = payload[item * 40:(item + 1) * 40]
                _placement_id, model_id = struct.unpack_from("<II", record)
                values = struct.unpack_from("<8f", record, 8)
                if model_id >> 24 not in (0x01, 0x02) or not all(math.isfinite(v) for v in values):
                    raise MapPackError(
                        f"landblock_objects: 0x{word:04X} record {item} invalid model/float")
                if values[7] <= 0 or values[7] > 100:
                    raise MapPackError(
                        f"landblock_objects: 0x{word:04X} record {item} invalid scale")
        ordered = sorted(ranges)
        for left, right in zip(ordered, ordered[1:]):
            if left[1] > right[0]:
                raise MapPackError(
                    f"landblock_objects: overlapping payloads 0x{left[2]:04X}/0x{right[2]:04X}")
        if expected_payload != size:
            raise MapPackError("landblock_objects: payload has trailing bytes")
    return {
        "magic": "ACPL", "version": version, "bytes": size,
        "landblock_count": count, "placement_count": total_placements, "words": words,
        "normalized_record_sha256": source_digest.hexdigest(),
    }


def _acmf_info(path: Path) -> dict[str, object]:
    size = path.stat().st_size
    with path.open("rb") as stream:
        magic, version, count = struct.unpack("<4sII", _read_exact(stream, 12, "ACMF header"))
        if magic != b"ACMF" or version != 1:
            raise MapPackError("building_footprints: expected ACMF v1")
        _require_int(count, "building_footprints.model_count", 0, MAX_FOOTPRINT_MODELS)
        source_digest = hashlib.sha256(b"ACMF-NORMALIZED-RECORDS-V1\0")
        consumed = 12
        previous = -1
        for position in range(count):
            model_id, vertex_count = struct.unpack(
                "<IH", _read_exact(stream, 6, f"ACMF record {position}"))
            if model_id >> 24 not in (0x01, 0x02):
                raise MapPackError(
                    f"building_footprints: record {position} model 0x{model_id:08X} "
                    "is neither a GfxObj nor a Setup")
            if model_id <= previous:
                raise MapPackError("building_footprints: model ids must be unique and sorted")
            previous = model_id
            if vertex_count < MIN_FOOTPRINT_VERTICES or vertex_count > MAX_FOOTPRINT_VERTICES:
                raise MapPackError(
                    f"building_footprints: model 0x{model_id:08X} vertex count {vertex_count} "
                    f"outside [{MIN_FOOTPRINT_VERTICES}, {MAX_FOOTPRINT_VERTICES}]")
            vertices = _read_exact(stream, vertex_count * 4, f"ACMF vertices 0x{model_id:08X}")
            payload = struct.pack("<H", vertex_count) + vertices
            source_digest.update(struct.pack("<II", model_id, len(payload)))
            source_digest.update(payload)
            consumed += 6 + len(vertices)
        if consumed != size:
            raise MapPackError("building_footprints: payload has trailing bytes")
    return {
        "magic": "ACMF", "version": version, "bytes": size, "model_count": count,
        "normalized_record_sha256": source_digest.hexdigest(),
    }


def inspect_sources(source_dir: Path, deep: bool = True) -> dict[str, object]:
    paths = {component_id: source_dir / filename
             for component_id, filename, _magic, _version in COMPONENTS}
    missing = [str(path) for path in paths.values() if not path.is_file()]
    if missing:
        raise MapPackError("missing map source file(s): " + ", ".join(missing))
    world = _actw_info(paths["terrain_world"])
    control = _actc_info(paths["terrain_control"], deep)
    placements = _acpl_info(paths["landblock_objects"])
    footprints = _acmf_info(paths["building_footprints"])
    if world["words"] != control["words"]:
        raise MapPackError("terrain_world and terrain_control landblock sets differ")
    if not set(placements["words"]).issubset(set(world["words"])):
        raise MapPackError("landblock_objects contains a block absent from terrain_world")

    component_identities = []
    for component_id, filename, _magic, _version in COMPONENTS:
        path = paths[component_id]
        component_identities.append({
            "id": component_id,
            "filename": filename,
            "bytes": path.stat().st_size,
            "sha256": _sha256_file(path),
        })
    source_record_sets = [
        {"domain": "portal-region-and-cell-terrain", "record_count": world["landblock_count"] + 1,
         "sha256": world["normalized_record_sha256"]},
        {"domain": "derived-control-records", "record_count": control["landblock_count"],
         "sha256": control["normalized_record_sha256"]},
        {"domain": "cell-static-placement-records", "record_count": placements["landblock_count"],
         "sha256": placements["normalized_record_sha256"]},
        {"domain": "building-model-footprints", "record_count": footprints["model_count"],
         "sha256": footprints["normalized_record_sha256"]},
    ]
    identity_basis = {
        "schema": SOURCE_SCHEMA,
        "normalization": "little-endian consumed record ids and normalized payloads, version 1",
        "record_sets": source_record_sets,
    }
    result = {
        "schema": SOURCE_SCHEMA,
        "sha256": hashlib.sha256(_canonical_json(identity_basis)).hexdigest(),
        "basis": identity_basis,
        "exports": component_identities,
        "world": {
            "landblock_min": 0,
            "landblock_max": 254,
            "landblock_count": world["landblock_count"],
            "vertex_dim": world["vertex_dim"],
            "cell_size_m": world["cell_size_m"],
            "control_resolution": control["resolution"],
            "placement_count": placements["placement_count"],
        },
    }
    _validate_source_identity(result, "observed map source identity")
    return result


def _validate_source_identity(value: object, label: str) -> dict[str, object]:
    if not isinstance(value, dict) or value.get("schema") != SOURCE_SCHEMA:
        raise MapPackError(f"{label}: unsupported schema")
    basis = value.get("basis")
    if not isinstance(basis, dict) or basis.get("schema") != SOURCE_SCHEMA:
        raise MapPackError(f"{label}: invalid basis")
    if basis.get("normalization") != "little-endian consumed record ids and normalized payloads, version 1":
        raise MapPackError(f"{label}: unsupported normalization")
    record_sets = basis.get("record_sets")
    expected_domains = (
        "portal-region-and-cell-terrain",
        "derived-control-records",
        "cell-static-placement-records",
        "building-model-footprints",
    )
    if not isinstance(record_sets, list) or len(record_sets) != len(expected_domains):
        raise MapPackError(f"{label}: invalid record sets")
    for position, domain in enumerate(expected_domains):
        record = record_sets[position]
        if not isinstance(record, dict) or record.get("domain") != domain:
            raise MapPackError(f"{label}: record set {position} mismatch")
        _require_int(record.get("record_count"), f"{label}.record_count", 0, MAX_PLACEMENTS)
        _require_sha256(record.get("sha256"), f"{label}.record_set_sha256")
    expected_digest = hashlib.sha256(_canonical_json(basis, f"{label}: invalid basis")).hexdigest()
    if value.get("sha256") != expected_digest:
        raise MapPackError(f"{label}: basis SHA-256 mismatch")
    exports = value.get("exports")
    if not isinstance(exports, list) or len(exports) != len(COMPONENTS):
        raise MapPackError(f"{label}: invalid exports")
    for position, (component_id, filename, _magic, _version) in enumerate(COMPONENTS):
        item = exports[position]
        if (not isinstance(item, dict) or item.get("id") != component_id
                or item.get("filename") != filename):
            raise MapPackError(f"{label}: export {position} mismatch")
        _require_int(item.get("bytes"), f"{label}.{component_id}.bytes", 1, MAX_PACK_BYTES)
        _require_sha256(item.get("sha256"), f"{label}.{component_id}.sha256")
    world = value.get("world")
    if not isinstance(world, dict):
        raise MapPackError(f"{label}: missing world")
    for key, expected in {
            "landblock_min": 0, "landblock_max": 254, "vertex_dim": 9,
            "cell_size_m": 24.0, "control_resolution": 128}.items():
        if world.get(key) != expected or isinstance(world.get(key), bool):
            raise MapPackError(f"{label}: unsupported world.{key}")
    _require_int(world.get("landblock_count"), f"{label}.landblock_count", 1, MAX_LANDBLOCKS)
    _require_int(world.get("placement_count"), f"{label}.placement_count", 0, MAX_PLACEMENTS)
    return value


def _verify_expected_source(actual: dict[str, object], expected_path: Path) -> None:
    _validate_source_identity(actual, "observed map source identity")
    expected = _validate_source_identity(
        _load_json(expected_path, "expected production source"),
        "expected production source")
    if expected != actual:
        raise MapPackError(
            "map source identity mismatch: expected "
            f"{expected.get('sha256')}, observed {actual.get('sha256')}")


def _publish_pair(staged_pack: Path, output: Path,
                  staged_identity: Path, identity_output: Path) -> None:
    if output.resolve() == identity_output.resolve():
        raise MapPackError("pack and identity outputs must be different paths")
    nonce = uuid.uuid4().hex
    pack_backup = output.with_name(f".{output.name}.{nonce}.previous")
    identity_backup = identity_output.with_name(f".{identity_output.name}.{nonce}.previous")
    pack_was_present = output.exists()
    identity_was_present = identity_output.exists()
    pack_published = False
    identity_published = False
    try:
        if pack_was_present:
            os.replace(output, pack_backup)
        if identity_was_present:
            os.replace(identity_output, identity_backup)
        os.replace(staged_pack, output)
        pack_published = True
        os.replace(staged_identity, identity_output)
        identity_published = True
    except OSError as exc:
        rollback_errors = []
        for published, path in ((identity_published, identity_output),
                                (pack_published, output)):
            if published:
                try:
                    path.unlink(missing_ok=True)
                except OSError as rollback_exc:
                    rollback_errors.append(str(rollback_exc))
        for was_present, backup, path in (
                (identity_was_present, identity_backup, identity_output),
                (pack_was_present, pack_backup, output)):
            if was_present and backup.exists():
                try:
                    os.replace(backup, path)
                except OSError as rollback_exc:
                    rollback_errors.append(str(rollback_exc))
        detail = f"; rollback errors: {'; '.join(rollback_errors)}" if rollback_errors else ""
        raise MapPackError(f"cannot publish map pack and identity pair: {exc}{detail}") from exc
    else:
        try:
            identity_backup.unlink(missing_ok=True)
            pack_backup.unlink(missing_ok=True)
        except OSError:
            # Publication succeeded. A stranded prior copy is recoverable debris,
            # not grounds to report that the active pair failed.
            pass


def _pack_manifest(source: dict[str, object]) -> dict[str, object]:
    relative_offset = 0
    components = []
    for item in source["exports"]:  # type: ignore[index]
        component = dict(item)
        component.pop("filename", None)
        component["relative_offset"] = relative_offset
        relative_offset += int(component["bytes"])
        components.append(component)
    world = source["world"]  # type: ignore[index]
    return {
        "schema": MANIFEST_SCHEMA,
        "pack_format": PACK_FORMAT,
        "generator": {"name": "tools/map/map_pack.py", "version": GENERATOR_VERSION},
        "style": {
            "id": "mattekar-cartographic-v1",
            "pixels_per_landblock": 128,
            "meters_per_pixel": 1.5,
            "north_up": True,
            "retail_texture_pixels_consumed": False,
        },
        "world": {
            **world,
            "grid_origin": 1024,
            "coordinate_step": 0.1,
            "coordinate_bias": 0.5,
            "coordinate_min": -101.9,
            "coordinate_max": 102.0,
        },
        "runtime": {"minimum_map_format": PACK_FORMAT, "maximum_map_format": PACK_FORMAT},
        "safety": {
            "maximum_pack_bytes": MAX_PACK_BYTES,
            "target_pack_bytes": TARGET_PACK_BYTES,
            "maximum_manifest_bytes": MAX_MANIFEST_BYTES,
            "maximum_components": MAX_COMPONENTS,
            "cache_target_blocks": 256,
            "decoded_control_bytes_per_block": int(world["control_resolution"]) ** 2 * 4,
            "render_upload_bytes_per_block_rgb": 128 * 128 * 3,
        },
        "source_identity": {"schema": SOURCE_SCHEMA, "sha256": source["sha256"]},
        "components": components,
    }


def build_pack(source_dir: Path, output: Path, identity_output: Path,
               expected_source: Path | None = None, deep: bool = True) -> dict[str, object]:
    source = inspect_sources(source_dir, deep=deep)
    if expected_source is not None:
        _verify_expected_source(source, expected_source)
    manifest = _pack_manifest(source)
    manifest_bytes = _canonical_json(manifest)
    if len(manifest_bytes) > MAX_MANIFEST_BYTES:
        raise MapPackError("embedded manifest exceeds safety bound")
    payload_bytes = sum(int(item["bytes"]) for item in source["exports"])  # type: ignore[index]
    total_bytes = PACK_HEADER_BYTES + len(manifest_bytes) + payload_bytes
    if total_bytes > MAX_PACK_BYTES:
        raise MapPackError(f"pack size {total_bytes} exceeds {MAX_PACK_BYTES}")
    output.parent.mkdir(parents=True, exist_ok=True)
    identity_output.parent.mkdir(parents=True, exist_ok=True)
    temp_name = ""
    identity_temp_name = ""
    try:
        with tempfile.NamedTemporaryFile("wb", dir=output.parent, prefix=output.name + ".",
                                         suffix=".tmp", delete=False) as target:
            temp_name = target.name
            target.write(PACK_HEADER.pack(
                PACK_MAGIC, PACK_FORMAT, PACK_HEADER_BYTES, len(manifest_bytes),
                len(COMPONENTS), 0, total_bytes, hashlib.sha256(manifest_bytes).digest()))
            target.write(manifest_bytes)
            for _component_id, filename, _magic, _version in COMPONENTS:
                with (source_dir / filename).open("rb") as component:
                    while chunk := component.read(COPY_BYTES):
                        target.write(chunk)
            target.flush()
            os.fsync(target.fileno())
        temp_path = Path(temp_name)
        if temp_path.stat().st_size != total_bytes:
            raise MapPackError("pack assembly length changed unexpectedly")
        pack_sha256 = _sha256_file(temp_path)
        identity = {
            "schema": IDENTITY_SCHEMA,
            "pack": {
                "filename": output.name,
                "format": PACK_FORMAT,
                "bytes": total_bytes,
                "sha256": pack_sha256,
                "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest(),
            },
            "runtime": manifest["runtime"],
            "source_identity": source,
        }
        identity_bytes = _canonical_json(identity)
        with tempfile.NamedTemporaryFile("wb", dir=identity_output.parent,
                                         prefix=identity_output.name + ".", suffix=".tmp",
                                         delete=False) as identity_temp:
            identity_temp_name = identity_temp.name
            identity_temp.write(identity_bytes)
            identity_temp.flush()
            os.fsync(identity_temp.fileno())
        validate_pack(temp_path, Path(identity_temp_name), deep=True)
        _publish_pair(temp_path, output, Path(identity_temp_name), identity_output)
        temp_name = ""
        identity_temp_name = ""
        return identity
    finally:
        if temp_name:
            Path(temp_name).unlink(missing_ok=True)
        if identity_temp_name:
            Path(identity_temp_name).unlink(missing_ok=True)


def _validate_manifest(manifest: object, component_count: int, payload_bytes: int) -> list[dict[str, object]]:
    if not isinstance(manifest, dict) or manifest.get("schema") != MANIFEST_SCHEMA:
        raise MapPackError("pack manifest: unsupported schema")
    _require_int(manifest.get("pack_format"), "pack manifest format", PACK_FORMAT, PACK_FORMAT)
    generator = manifest.get("generator")
    if (not isinstance(generator, dict)
            or generator.get("name") != "tools/map/map_pack.py"
            or generator.get("version") != GENERATOR_VERSION):
        raise MapPackError("pack manifest: unsupported generator")
    style = manifest.get("style")
    expected_style = {
        "id": "mattekar-cartographic-v1",
        "pixels_per_landblock": 128,
        "meters_per_pixel": 1.5,
        "north_up": True,
        "retail_texture_pixels_consumed": False,
    }
    if style != expected_style:
        raise MapPackError("pack manifest: unsupported cartographic style")
    runtime = manifest.get("runtime")
    if not isinstance(runtime, dict):
        raise MapPackError("pack manifest: missing runtime range")
    minimum_format = _require_int(
        runtime.get("minimum_map_format"), "runtime.minimum_map_format", PACK_FORMAT, PACK_FORMAT)
    maximum_format = _require_int(
        runtime.get("maximum_map_format"), "runtime.maximum_map_format", PACK_FORMAT, PACK_FORMAT)
    if minimum_format > maximum_format:
        raise MapPackError("pack manifest: inverted runtime range")
    source_identity = manifest.get("source_identity")
    if not isinstance(source_identity, dict) or source_identity.get("schema") != SOURCE_SCHEMA:
        raise MapPackError("pack manifest: unsupported source identity")
    _require_sha256(source_identity.get("sha256"), "source_identity.sha256")
    safety = manifest.get("safety")
    expected_safety = {
        "maximum_pack_bytes": MAX_PACK_BYTES,
        "target_pack_bytes": TARGET_PACK_BYTES,
        "maximum_manifest_bytes": MAX_MANIFEST_BYTES,
        "maximum_components": MAX_COMPONENTS,
        "cache_target_blocks": 256,
        "decoded_control_bytes_per_block": 128 * 128 * 4,
        "render_upload_bytes_per_block_rgb": 128 * 128 * 3,
    }
    if safety != expected_safety:
        raise MapPackError("pack manifest: unsupported safety bounds")
    world = manifest.get("world")
    if not isinstance(world, dict):
        raise MapPackError("pack manifest: missing world contract")
    for key, expected in {
            "landblock_min": 0, "landblock_max": 254, "vertex_dim": 9,
            "cell_size_m": 24.0, "control_resolution": 128,
            "grid_origin": 1024, "coordinate_step": 0.1,
            "coordinate_bias": 0.5, "coordinate_min": -101.9,
            "coordinate_max": 102.0}.items():
        if world.get(key) != expected or isinstance(world.get(key), bool):
            raise MapPackError(f"pack manifest: unsupported world.{key}")
    _require_int(world.get("landblock_count"), "world.landblock_count", 1, MAX_LANDBLOCKS)
    _require_int(world.get("placement_count"), "world.placement_count", 0, MAX_PLACEMENTS)
    components = manifest.get("components")
    if not isinstance(components, list) or len(components) != component_count:
        raise MapPackError("pack manifest: component count mismatch")
    if component_count != len(COMPONENTS):
        raise MapPackError("pack manifest: unsupported component set")
    expected_offset = 0
    validated: list[dict[str, object]] = []
    for position, (expected_id, _filename, expected_magic, expected_version) in enumerate(COMPONENTS):
        item = components[position]
        if not isinstance(item, dict) or item.get("id") != expected_id:
            raise MapPackError(f"pack manifest: component {position} id/order mismatch")
        offset = _require_int(item.get("relative_offset"), f"{expected_id}.relative_offset", 0, payload_bytes)
        length = _require_int(item.get("bytes"), f"{expected_id}.bytes", 1, payload_bytes)
        digest = _require_sha256(item.get("sha256"), f"{expected_id}.sha256")
        if offset != expected_offset or offset + length > payload_bytes:
            raise MapPackError(f"pack manifest: {expected_id} has a gap, overlap, or overflow")
        expected_offset += length
        validated.append({
            "id": expected_id, "relative_offset": offset, "bytes": length,
            "sha256": digest, "magic": expected_magic, "version": expected_version,
        })
    if expected_offset != payload_bytes:
        raise MapPackError("pack manifest: payload bytes are not fully described")
    return validated


def validate_pack(pack: Path, identity_path: Path | None = None,
                  deep: bool = True) -> dict[str, object]:
    size = pack.stat().st_size
    if size < PACK_HEADER_BYTES or size > MAX_PACK_BYTES:
        raise MapPackError(f"pack length {size} outside safety bounds")
    with pack.open("rb") as stream:
        values = PACK_HEADER.unpack(_read_exact(stream, PACK_HEADER_BYTES, "pack header"))
        magic, version, header_bytes, manifest_size, component_count, flags, total_bytes, manifest_hash = values
        if magic != PACK_MAGIC or version != PACK_FORMAT or header_bytes != PACK_HEADER_BYTES or flags != 0:
            raise MapPackError("pack header: unsupported magic/version/header/flags")
        _require_int(manifest_size, "pack manifest bytes", 2, MAX_MANIFEST_BYTES)
        _require_int(component_count, "pack component count", 1, MAX_COMPONENTS)
        if total_bytes != size:
            raise MapPackError(f"pack header length {total_bytes} != actual {size}")
        manifest_bytes = _read_exact(stream, manifest_size, "pack manifest")
        if hashlib.sha256(manifest_bytes).digest() != manifest_hash:
            raise MapPackError("pack manifest SHA-256 mismatch")
        try:
            manifest = json.loads(manifest_bytes.decode("ascii"))
        except (UnicodeError, json.JSONDecodeError, RecursionError,
                ValueError, MemoryError) as exc:
            raise MapPackError(f"pack manifest JSON invalid: {exc}") from exc
        if _canonical_json(manifest, "pack manifest JSON invalid") != manifest_bytes:
            raise MapPackError("pack manifest is not canonical JSON")
        payload_start = PACK_HEADER_BYTES + manifest_size
        components = _validate_manifest(manifest, component_count, size - payload_start)
        for item in components:
            absolute = payload_start + int(item["relative_offset"])
            stream.seek(absolute)
            prefix = _read_exact(stream, 8, f"{item['id']} prefix")
            magic_value, version_value = struct.unpack("<4sI", prefix)
            if magic_value != item["magic"] or version_value != item["version"]:
                raise MapPackError(f"{item['id']}: embedded format mismatch")
            observed = _sha256_file(pack, absolute, int(item["bytes"]))
            if observed != item["sha256"]:
                raise MapPackError(f"{item['id']}: SHA-256 mismatch")

    if identity_path is not None:
        identity = _load_json(identity_path, "map pack identity")
        if identity.get("schema") != IDENTITY_SCHEMA or not isinstance(identity.get("pack"), dict):
            raise MapPackError("map pack identity: unsupported schema")
        pack_identity = identity["pack"]
        if pack_identity.get("format") != version:
            raise MapPackError("map pack identity: format mismatch")
        if pack_identity.get("bytes") != size or pack_identity.get("sha256") != _sha256_file(pack):
            raise MapPackError("map pack identity: pack length or SHA-256 mismatch")
        if pack_identity.get("manifest_sha256") != hashlib.sha256(manifest_bytes).hexdigest():
            raise MapPackError("map pack identity: manifest SHA-256 mismatch")
        if identity.get("runtime") != manifest.get("runtime"):
            raise MapPackError("map pack identity: runtime range mismatch")
        identity_source = identity.get("source_identity")
        manifest_source = manifest.get("source_identity")
        if (not isinstance(identity_source, dict) or not isinstance(manifest_source, dict)
                or identity_source.get("schema") != SOURCE_SCHEMA
                or identity_source.get("sha256") != manifest_source.get("sha256")):
            raise MapPackError("map pack identity: source identity mismatch")

    if deep:
        with tempfile.TemporaryDirectory(prefix="mattekar-map-validate-") as temp_dir:
            extracted = Path(temp_dir)
            with pack.open("rb") as stream:
                for item, (_component_id, filename, _magic, _version) in zip(components, COMPONENTS):
                    stream.seek(payload_start + int(item["relative_offset"]))
                    with (extracted / filename).open("wb") as target:
                        remaining = int(item["bytes"])
                        while remaining:
                            chunk = _read_exact(stream, min(COPY_BYTES, remaining), str(item["id"]))
                            target.write(chunk)
                            remaining -= len(chunk)
            inspected = inspect_sources(extracted, deep=True)
            source_identity = manifest.get("source_identity")
            if not isinstance(source_identity, dict) or source_identity.get("sha256") != inspected["sha256"]:
                raise MapPackError("pack manifest source identity does not match embedded records")
            if identity_path is not None and identity.get("source_identity") != inspected:
                raise MapPackError("map pack identity source record does not match embedded records")
    return {
        "pack": str(pack), "bytes": size, "sha256": _sha256_file(pack),
        "manifest": manifest, "deep_validation": deep,
    }


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build", help="build and validate a deterministic map pack")
    build.add_argument("--source", type=Path, required=True)
    build.add_argument("--output", type=Path, required=True)
    build.add_argument("--identity", type=Path, required=True)
    build.add_argument("--expected-source", type=Path)
    validate = sub.add_parser("validate", help="validate an existing map pack")
    validate.add_argument("pack", type=Path)
    validate.add_argument("--identity", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "build":
            result = build_pack(args.source, args.output, args.identity, args.expected_source)
            validate_pack(args.output, args.identity)
        else:
            result = validate_pack(args.pack, args.identity)
        print(json.dumps(result, indent=2, sort_keys=True))
        return 0
    except MapPackError as exc:
        parser.exit(INVALID_ARTIFACT_EXIT_CODE, f"map pack error: {exc}\n")
    except OSError as exc:
        parser.exit(TRANSIENT_IO_EXIT_CODE, f"map pack I/O error: {exc}\n")


if __name__ == "__main__":
    raise SystemExit(_main())
