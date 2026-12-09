"""Source, profile, terrain-control, and water readers (see production_v1)."""
from __future__ import annotations

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401


def read_scenery_footprints(
    path: Path,
    *,
    required_targets: tuple[int, ...] = PROOF_CENTERS,
) -> SceneryFootprints:
    """Read the ACBF footprint masks for `required_targets`.

    Every requested target must be present in the artifact. A target the producer failed
    closed is returned in `failed_words` without masks; its block then bakes as
    ExclusionIncomplete / empty rather than failing the whole run.
    """
    try:
        return scenery_footprints.read(path, required_targets=tuple(required_targets))
    except scenery_footprints.FootprintError as error:
        raise ProductionError(f"SceneryGen footprint artifact: {error}") from error
    except OSError as error:
        raise ProductionError(f"SceneryGen footprint artifact: {error}") from error


def read_terrain_control(path: Path) -> TerrainControl:
    data = _read_limited(path, MAX_TERRAIN_CONTROL_BYTES)
    if len(data) < 14:
        _fail("ACTC terrain-control input is truncated")
    magic, version, resolution, count = struct.unpack_from("<4sIHI", data)
    if (
        magic != b"ACTC" or version != 3
        or resolution != TEMPERATE_COVERAGE_GRID_SIDE
        or count <= 0 or count > 255 * 255
    ):
        _fail("ACTC terrain-control header is invalid or unsupported")
    index_end = 14 + count * TERRAIN_CONTROL_ENTRY.size
    if index_end > len(data):
        _fail("ACTC terrain-control index is truncated")
    entries: dict[int, TerrainControlEntry] = {}
    payload_cursor = index_end
    previous_word = -1
    for index in range(count):
        offset = 14 + index * TERRAIN_CONTROL_ENTRY.size
        word, kind, reserved, uniform, compressed_length, payload_offset = (
            TERRAIN_CONTROL_ENTRY.unpack_from(data, offset)
        )
        if reserved or word <= previous_word or word > 0xFEFE:
            _fail("ACTC terrain-control index order or key is invalid")
        previous_word = word
        if kind == 0:
            if compressed_length or payload_offset:
                _fail(f"ACTC uniform entry 0x{word:04X} owns a payload")
        elif kind == 1:
            if (
                uniform != b"\0\0\0\0" or compressed_length <= 0
                or payload_offset != payload_cursor
                or payload_offset + compressed_length > len(data)
            ):
                _fail(f"ACTC compressed entry 0x{word:04X} is invalid")
            payload_cursor += compressed_length
        else:
            _fail(f"ACTC entry 0x{word:04X} has an unknown encoding")
        entries[word] = TerrainControlEntry(
            kind, uniform, compressed_length, payload_offset,
        )
    if payload_cursor != len(data):
        _fail("ACTC terrain-control payload is noncanonical or has trailing bytes")
    return TerrainControl(data, resolution, entries, _sha(data))


_DEFAULT_EXPECTED_SOURCE_STREAM = object()


def read_source(
    path: Path,
    *,
    expected_stream: bytes | None | object = _DEFAULT_EXPECTED_SOURCE_STREAM,
    required_centers: tuple[int, ...] = PROOF_CENTERS,
) -> SourceDocument:
    # Read the two test-patchable expectations off the facade at call time so
    # a mock.patch on production_v1 stays observed after the module split.
    from tools.biome import production_v1 as _facade
    if expected_stream is _DEFAULT_EXPECTED_SOURCE_STREAM:
        expected_stream = _facade.EXPECTED_SOURCE_STREAM
    data = _read_limited(path, MAX_SOURCE_BYTES)
    if len(data) < HEADER.size:
        _fail("ACBS source is truncated")
    values = HEADER.unpack_from(data)
    (
        magic, major, minor, header_bytes, file_bytes, block_count,
        block_record_bytes, bound_count, bound_record_bytes, source_identity,
        source_report, retail_scenery, static_placements, payload_hash,
        extractor_hash, mesh_catalog_hash, projection_revision, reserved0,
        reserved1, reserved2, reserved3,
    ) = values
    if (
        magic, major, minor, header_bytes, file_bytes, block_record_bytes,
        bound_record_bytes, projection_revision, reserved0, reserved1,
        reserved2, reserved3,
    ) != (
        MAGIC, 1, 0, HEADER.size, len(data), BLOCK_RECORD_BYTES,
        BOUND_RECORD_BYTES, 1, 0, 0, 0, 0,
    ):
        _fail("ACBS header is invalid")
    if (
        source_identity != EXPECTED_SOURCE
        or source_report != EXPECTED_SOURCE_REPORT
        or retail_scenery != EXPECTED_RETAIL_SCENERY
        or static_placements != EXPECTED_STATIC_PLACEMENTS
    ):
        _fail("ACBS does not carry the frozen ADR 0030 source identities")
    expected_bytes = HEADER.size + block_count * BLOCK_RECORD_BYTES + bound_count * BOUND_RECORD_BYTES
    if expected_bytes != len(data) or _sha(data[HEADER.size:]) != payload_hash:
        _fail("ACBS payload length or hash is invalid")

    blocks: dict[int, SourceBlock] = {}
    offset = HEADER.size
    for _ in range(block_count):
        start = offset
        word, flags = BLOCK_PREFIX.unpack_from(data, offset)
        offset += BLOCK_PREFIX.size
        terrain: list[int] = []
        heights: list[int] = []
        for _vertex in range(81):
            encoded, height, reserved = VERTEX.unpack_from(data, offset)
            offset += VERTEX.size
            if reserved:
                _fail("ACBS vertex reserved field is nonzero")
            terrain.append(encoded)
            heights.append(height)
        road, raw_water, static, building, digest, reserved = BLOCK_SUFFIX.unpack_from(data, offset)
        offset += BLOCK_SUFFIX.size
        if reserved or offset - start != BLOCK_RECORD_BYTES:
            _fail("ACBS block layout or reserved field is invalid")
        if digest != _sha(data[start:start + BLOCK_RECORD_BYTES - 40]):
            _fail(f"ACBS block 0x{word:04X} digest is invalid")
        if word in blocks or word > 0xFEFE:
            _fail("ACBS block keys are duplicate or outside the retail world")
        blocks[word] = SourceBlock(
            word, flags, tuple(terrain), tuple(heights), road, raw_water,
            static, building, digest,
        )
    if list(blocks) != sorted(blocks):
        _fail("ACBS blocks are not sorted")

    bounds: list[BoundRow] = []
    seen_models: set[int] = set()
    bound_payload_start = offset
    for _ in range(bound_count):
        row = BOUND.unpack_from(data, offset)
        offset += BOUND.size
        model_id, flags = row[:2]
        geometry = tuple(row[2:13])
        source_hash = row[13]
        reserved = row[14]
        if flags or reserved or model_id in seen_models or source_hash == contracts.ZERO_HASH:
            _fail("ACBS model-bound record is invalid")
        if geometry[9] <= 0 or geometry[10] != contracts.BoundShape.CIRCLE:
            _fail("ACBS model-bound geometry is invalid")
        seen_models.add(model_id)
        bounds.append(BoundRow(model_id, geometry, source_hash))
    if offset != len(data) or [row.model_id for row in bounds] != sorted(seen_models):
        _fail("ACBS model-bound ordering or trailing bytes are invalid")
    if _sha(data[bound_payload_start:]) != mesh_catalog_hash:
        _fail("ACBS mesh catalog identity is invalid")
    if set(required_centers) - set(blocks):
        _fail("ACBS omits a reviewed proof center")
    for center in required_centers:
        for neighbor in contracts._neighbor_landblocks(center):
            if neighbor != contracts.WORLD_BOUNDARY_LANDBLOCK and neighbor not in blocks:
                _fail(f"ACBS proof center 0x{center:04X} lacks its Moore ring")
    data_hash = _sha(data)
    if (expected_stream is not None and data_hash != expected_stream) or extractor_hash != _facade.EXPECTED_EXTRACTOR:
        _fail(
            "ACBS source stream or extractor revision is not the accepted P1A input: "
            f"observed_stream={data_hash.hex()} expected_stream="
            f"{expected_stream.hex() if expected_stream is not None else 'regional-any'} "
            f"observed_extractor={extractor_hash.hex()} "
            f"expected_extractor={_facade.EXPECTED_EXTRACTOR.hex()}"
        )
    return SourceDocument(
        data_hash, extractor_hash, mesh_catalog_hash, projection_revision,
        blocks, tuple(bounds),
    )


def load_profiles(path: Path) -> tuple[dict[int, str], dict[str, dict[str, Any]], bytes]:
    document = _load_object(path)
    if set(document) != {
        "profiles", "review_evidence", "revision", "schema", "system_profiles",
        "unknown_terrain_types",
    } or document.get("schema") != "mattekar.biome-production-profiles.v1":
        _fail("biome profile document schema or members are invalid")
    if document["revision"] != PROFILE_REVISION or document["system_profiles"] != [
        "profile/settlement", "profile/unknown",
    ]:
        _fail("biome profile revision or system profiles changed")
    profiles: dict[str, dict[str, Any]] = {}
    terrain_map: dict[int, str] = {}
    for row in document["profiles"]:
        if not isinstance(row, dict) or set(row) != {
            "key", "meso_species", "micro_species", "required_restraint",
            "supported", "terrain_types",
        }:
            _fail("biome profile row is invalid")
        key = row["key"]
        if (
            not isinstance(key, str) or not key.isascii() or key in profiles
            or row["supported"] is not True
        ):
            _fail("biome profile key or support disposition is invalid")
        profiles[key] = row
        for terrain_type in row["terrain_types"]:
            if not isinstance(terrain_type, int) or terrain_type < 0 or terrain_type > 31:
                _fail("biome profile terrain type is invalid")
            if terrain_type in terrain_map:
                _fail("biome terrain type belongs to multiple profiles")
            terrain_map[terrain_type] = key
    unknown = document["unknown_terrain_types"]
    if sorted(set(terrain_map) | set(unknown)) != list(range(32)):
        _fail("biome profiles do not classify every terrain identity exactly once")
    unsafe = sorted(set(terrain_map) & ADR0031_UNKNOWN_FLUID_OR_RESERVED_TERRAIN)
    if unsafe:
        _fail(
            "supported biome profiles claim ADR 0031 Unknown fluid/reserved terrain: "
            + ", ".join(str(value) for value in unsafe)
        )
    return terrain_map, profiles, _sha(_canonical(document))


def read_water_cells(
    path: Path, *, allow_custom_source: bool = False,
) -> tuple[WaterCells, bytes]:
    from tools.water import contracts_v1 as water_contracts

    data = _read_limited(path, water_contracts.MAX_FILE_BYTES)
    digest = _sha(data)
    try:
        parsed = water_contracts.parse_artifact(data, "ACWM")
    except water_contracts.ContractError as error:
        raise ProductionError(f"ADR 0031 ACWM is invalid: {error}") from error
    if (not allow_custom_source and
            parsed.identities.source != bytes.fromhex(water_contracts.EXPECTED_SOURCE_IDENTITY)):
        _fail("ADR 0031 ACWM belongs to another source corpus")
    metadata = next(section for section in parsed.sections if section.kind == 1)
    samples = next(section for section in parsed.sections if section.kind == 2)
    rows = [
        water_contracts.MASK_META_RECORD.unpack_from(metadata.payload, offset)
        for offset in range(0, len(metadata.payload), water_contracts.MASK_META_RECORD.size)
    ]
    result = WaterCells()
    sample_cursor = 0
    seen_words: set[int] = set()
    previous_identity: tuple[bytes, bytes] | None = None
    body_indices: dict[bytes, int] = {}
    body_ids_by_index: dict[int, bytes] = {}
    previous_body_index: int | None = None
    for region_index, meta in enumerate(rows):
        region_id, body_id, tile_id = meta[:3]
        word = meta[3]
        first = meta[6]
        count = meta[11]
        grid_side = meta[4]
        bank_band_cm = meta[14]
        block_x, block_y = word >> 8, word & 0xFF
        identity_key = (body_id, region_id)
        if (
            word > 0xFFFF or block_x > 0xFE or block_y > 0xFE
            or grid_side != 128 or meta[5] != 1
            or count != grid_side * grid_side
            or first != sample_cursor or first + count > samples.count
            or bank_band_cm <= 0 or word in seen_words
            or meta[7] != block_x * GRID_SIDE * CELL_CENTIMETERS
            or meta[8] != block_y * GRID_SIDE * CELL_CENTIMETERS
            or meta[9] != meta[7] + GRID_SIDE * CELL_CENTIMETERS
            or meta[10] != meta[8] + GRID_SIDE * CELL_CENTIMETERS
            or meta[12:14] != (128, 255)
            or region_id != water_contracts._region_id(
                parsed.identities, body_id, block_x, block_y,
            )
            or tile_id != water_contracts._tile_id(
                parsed.identities, region_id, 0, 0,
            )
            or previous_identity is not None and identity_key <= previous_identity
        ):
            _fail("ACWM metadata identity or bounds are invalid")
        previous_identity = identity_key
        seen_words.add(word)
        coordinates: set[tuple[int, int]] = set()
        packed_rows: list[bytes] = []
        previous_sample_key: int | None = None
        for index in range(first, first + count):
            offset = index * water_contracts.MASK_SAMPLE_RECORD.size
            sample = water_contracts.MASK_SAMPLE_RECORD.unpack_from(samples.payload, offset)
            packed_rows.append(samples.payload[offset:offset + water_contracts.MASK_SAMPLE_RECORD.size])
            coordinate = (sample[1], sample[2])
            if (
                sample[1] >= grid_side or sample[2] >= grid_side
                or coordinate in coordinates or sample[3] not in (0, 1)
                or sample[6] not in (0, 1) or sample[13] or sample[14]
                or sample[0] != int.from_bytes(_sha(struct.pack(
                    "<32sHH", region_id, sample[1], sample[2],
                ))[:8], "little")
                or previous_sample_key is not None and sample[0] <= previous_sample_key
                or sample[9] != region_index or sample[10] != region_index
            ):
                _fail("ACWM sample identity, coordinates, or validity are invalid")
            if body_id not in body_indices:
                if (
                    sample[8] >= MAX_WATER_BODY_COUNT
                    or previous_body_index is not None and sample[8] <= previous_body_index
                ):
                    _fail("ACWM sample body indices are outside the canonical bounded order")
                previous_body_index = sample[8]
            known_body_index = body_indices.setdefault(body_id, sample[8])
            known_body_id = body_ids_by_index.setdefault(sample[8], body_id)
            if sample[8] != known_body_index or body_id != known_body_id:
                _fail("ACWM sample body index disagrees with its metadata body")
            previous_sample_key = sample[0]
            coordinates.add(coordinate)
            if not sample[3]:
                if (
                    sample[4] or sample[5] or sample[6]
                    or sample[11] != water_contracts.CoverageDisposition.UNKNOWN
                ):
                    _fail("invalid ACWM sample is not fail-closed")
                result.invalid_words.add(word)
                continue
            if (
                sample[5] != int(0 <= sample[7] <= bank_band_cm)
                or sample[11] != water_contracts.CoverageDisposition.MANAGED_EXTERIOR
            ):
                _fail("ACWM wet-bank sample disagrees with its signed shore distance")
            key = (
                word,
                min(7, sample[1] * 8 // grid_side),
                min(7, sample[2] * 8 // grid_side),
            )
            coverage, bank = result.get(key, (0, False))
            result[key] = (max(coverage, sample[4]), bank or bool(sample[5]))
        if len(coordinates) != count:
            _fail("ACWM sample coordinates do not cover the square mask")
        if _sha(b"".join(packed_rows)) != meta[15]:
            _fail("ACWM metadata does not bind its exact sample span")
        sample_cursor += count
    if sample_cursor != samples.count:
        _fail("ACWM metadata does not cover the complete sample section")
    return result, digest
