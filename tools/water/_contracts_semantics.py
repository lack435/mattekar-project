"""ADR 0031 P0-B water contracts_v1 semantic validation.

Record views and the full cross-artifact closure check: registry, bodies,
regions, tiles, meshes, masks, coverage, adjacency, plus the octahedral-normal
and identity-history proofs.
"""

from __future__ import annotations

import math
import struct
import sys
from array import array
from bisect import bisect_left
from pathlib import Path
from typing import Iterable, Mapping, Sequence

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water._contracts_layout import *  # noqa: F401,F403
from tools.water._contracts_codec import *  # noqa: F401,F403
from tools.water._contracts_codec import (
    _domain_preimage,
    _fail,
    _parse_key_table,
    _sha,
)
from tools.water._contracts_source import _source_registry_expectations


class _RecordView(Sequence[tuple[object, ...]]):
    def __init__(self, payload: bytes, layout: struct.Struct):
        self._payload = payload
        self._layout = layout

    def __len__(self) -> int:
        return len(self._payload) // self._layout.size

    def __getitem__(self, index):
        if isinstance(index, slice):
            start, stop, step = index.indices(len(self))
            if step == 1:
                # One unpack pass over the span, not a call per row (issue #8044).
                return list(self._layout.iter_unpack(self.raw(start, stop)))
            return [self[row] for row in range(start, stop, step)]
        if index < 0:
            index += len(self)
        if index < 0 or index >= len(self):
            raise IndexError(index)
        return self._layout.unpack_from(self._payload, index * self._layout.size)

    def raw(self, start: int, stop: int) -> memoryview:
        """Rows start..stop (clipped like a slice) as their packed bytes: the same bytes as
        packing each row again, since every layout here round-trips exactly."""
        start, stop, _ = slice(start, stop).indices(len(self))
        size = self._layout.size
        return memoryview(self._payload)[start * size:max(start, stop) * size]

    def __iter__(self):
        # Sequence's default iterates through __getitem__ one row at a time; a whole-world mask
        # section has millions of rows (issue #8044).
        whole_rows = memoryview(self._payload)[:len(self) * self._layout.size]
        return self._layout.iter_unpack(whole_rows)


def _records(parsed: ParsedArtifact, kind: int,
               layout: struct.Struct) -> Sequence[tuple[object, ...]]:
    section = next((row for row in parsed.sections if row.kind == kind), None)
    if section is None or section.record_bytes != layout.size:
        _fail(f"{parsed.name} section {kind} layout is unavailable")
    return _RecordView(section.payload, layout)


_SAMPLE_VALID_OFFSET = struct.calcsize("<QHH")   # the valid byte of a MASK_SAMPLE_RECORD row


def _validity_counts(samples: _RecordView, first: int, count: int) -> tuple[int, int]:
    """How many of a span's mask samples are not valid, and how many are."""
    valid = samples.raw(first, first + count)[_SAMPLE_VALID_OFFSET::MASK_SAMPLE_RECORD.size].tobytes()
    missing = valid.count(0)
    return missing, len(valid) - missing


def _samples_are_plain(columns: Sequence[tuple[int, ...]], body_index: int, region_index: int,
                       tile_index: int, band: int) -> bool:
    """Whether a region's samples, as columns, are all valid ones that pass every per-sample rule."""
    (_, _, _, valid, water, bank, _, distance, bodies, regions, tiles, dispositions,
     _, reserved0, reserved1) = columns
    return (all(valid) and set(bodies) == {body_index} and set(regions) == {region_index} and
            set(tiles) == {tile_index} and set(dispositions) == {CoverageDisposition.MANAGED_EXTERIOR} and
            not any(reserved0) and not any(reserved1) and max(water) <= 255 and
            list(bank) == [0 <= value <= band for value in distance])


_COVERAGE_DISPOSITIONS = frozenset(int(value) for value in CoverageDisposition)


def _enum(enum_type: type[IntEnum], value: int, label: str) -> IntEnum:
    try:
        return enum_type(value)
    except ValueError as exc:
        raise ContractError(f"{label} enum value is invalid") from exc


def validate_registry_against_source(
        keys: Sequence[bytes], entries: Sequence[tuple[object, ...]]) -> None:
    expected = _source_registry_expectations()
    by_key = {key.decode("ascii"): entry for key, entry in zip(keys, entries)}
    source_authority = bytes.fromhex(EXPECTED_SOURCE_REPORT_IDENTITY)
    for key, (disposition, special, route, source_id) in expected.items():
        entry = by_key.get(key)
        if entry is None:
            _fail("ACWR omits a P0-A source registry key")
        expected_kind = (KeyKind.EXTERIOR_TERRAIN if key.startswith("terrain/")
                         else KeyKind.ENVCELL_SURFACE)
        if (entry[2] != expected_kind or entry[3] != disposition or
                entry[4] != special or entry[5] != route or
                entry[6] != source_id or entry[7] != source_authority):
            _fail("ACWR source disposition or authority disagrees with P0-A")


def _claim_identity(claims: dict[bytes, bytes], digest: bytes,
                    preimage: bytes, label: str) -> None:
    prior = claims.get(digest)
    if prior is not None and prior != preimage:
        _fail(f"{label} identity collision has different preimages")
    claims[digest] = preimage


def _require_exact_partition(spans: Iterable[tuple[int, int]], total: int,
                             label: str) -> None:
    cursor = 0
    for first, count in sorted((first, count) for first, count in spans if count):
        if first != cursor or count < 0 or first + count > total:
            _fail(f"{label} spans do not form an exact contiguous partition")
        cursor += count
    if cursor != total:
        _fail(f"{label} spans leave orphan records")


def _round_half_away_from_zero(value: float, scale: int = 1) -> int:
    scaled = value * scale
    if not math.isfinite(scaled):
        _fail("fixed-point input is not finite")
    magnitude = math.floor(abs(scaled) + 0.5)
    return -magnitude if scaled < 0.0 else magnitude


def _encode_octahedral(x: float, y: float, z: float) -> tuple[int, int]:
    if not all(math.isfinite(value) for value in (x, y, z)):
        _fail("normal input is not finite")
    length = math.sqrt(x * x + y * y + z * z)
    if length == 0.0:
        _fail("normal input has zero length")
    x, y, z = x / length, y / length, z / length
    denominator = abs(x) + abs(y) + abs(z)
    ox, oy = x / denominator, y / denominator
    if z < 0.0:
        ox, oy = ((1.0 - abs(oy)) * (1.0 if ox >= 0.0 else -1.0),
                  (1.0 - abs(ox)) * (1.0 if oy >= 0.0 else -1.0))
    return (max(-32767, min(32767, _round_half_away_from_zero(ox, 32767))),
            max(-32767, min(32767, _round_half_away_from_zero(oy, 32767))))


def _decode_octahedral(x_value: int, y_value: int) -> tuple[float, float, float]:
    if not (-32767 <= x_value <= 32767 and -32767 <= y_value <= 32767):
        _fail("octahedral normal component is outside the canonical range")
    x, y = x_value / 32767.0, y_value / 32767.0
    z = 1.0 - abs(x) - abs(y)
    if z < 0.0:
        old_x = x
        x = (1.0 - abs(y)) * (1.0 if old_x >= 0.0 else -1.0)
        y = (1.0 - abs(old_x)) * (1.0 if y >= 0.0 else -1.0)
    length = math.sqrt(x * x + y * y + z * z)
    if length == 0.0:
        _fail("octahedral normal decodes to zero length")
    return x / length, y / length, z / length


def _expire_identity_history(
        rows: Iterable[tuple[bytes, bytes, int]], current_generation: int
        ) -> list[tuple[bytes, bytes, int]]:
    retained = []
    seen = set()
    for old_id, new_id, last_seen in rows:
        if (len(old_id) != 32 or len(new_id) != 32 or last_seen < 0 or
                last_seen > current_generation or old_id in seen):
            _fail("identity history row is invalid or duplicated")
        seen.add(old_id)
        if current_generation - last_seen < IDENTITY_HISTORY_GENERATIONS:
            retained.append((old_id, new_id, last_seen))
    retained.sort(key=lambda row: row[0])
    if len(retained) > MAX_IDENTITY_HISTORY_ENTRIES:
        _fail("identity history exceeds its entry cap")
    return retained


def validate_contract_semantics(blobs: Mapping[str, bytes]) -> dict[str, int]:
    """Validate record closure and all cross-artifact references for v1."""
    if set(blobs) != set(MAGICS):
        _fail("water contract artifact set is incomplete")
    parsed = {name: parse_artifact(blobs[name], name) for name in MAGICS}
    registry = parsed["ACWR"]
    local = [parsed[name] for name in ("ACWB", "ACWT", "ACWM")]
    if not all(row.identities == local[0].identities for row in local[1:]):
        _fail("ACWB/ACWT/ACWM identity headers disagree")
    identities = local[0].identities
    if identities.registry != _sha(blobs["ACWR"]):
        _fail("local water artifacts do not bind the exact ACWR bytes")
    if (registry.identities.source != ZERO_HASH or
            registry.identities.registry != ZERO_HASH or
            registry.identities.mesher != ZERO_HASH or
            registry.identities.classifier != identities.classifier or
            registry.identities.recipe != identities.recipe):
        _fail("ACWR identity header violates the base registry contract")

    key_section = registry.sections[0]
    keys = _parse_key_table(key_section.payload, key_section.count)
    entries = _records(registry, 2, REGISTRY_ENTRY)
    overrides = _records(registry, 3, REGISTRY_OVERRIDE)
    if len(entries) != len(keys):
        _fail("ACWR semantic keys and registry entries are not one-to-one")
    if [row[0] for row in entries] != list(range(len(keys))):
        _fail("ACWR registry entry indices are not canonical and complete")
    for entry, key in zip(entries, keys):
        (key_index, key_hash, key_kind_value, disposition_value, special_value,
         route_value, source_id, authority, reason, review) = entry
        if key_index >= len(keys) or key_hash != _sha(key):
            _fail("ACWR registry key hash or index does not close")
        key_kind = _enum(KeyKind, key_kind_value, "registry key kind")
        disposition = _enum(
            RegistryDisposition, disposition_value, "registry disposition"
        )
        special = _enum(SpecialFluid, special_value, "special fluid")
        route = _enum(RouteCapability, route_value, "registry route")
        if ZERO_HASH in (authority, reason, review):
            _fail("ACWR registry evidence hash is empty")
        if key_kind == KeyKind.EXTERIOR_TERRAIN:
            if not key.startswith(b"terrain/") or source_id > 31:
                _fail("ACWR exterior terrain source identity is invalid")
        elif key_kind == KeyKind.ENVCELL_SURFACE:
            expected_key = f"envcell/surface/{source_id:08x}".encode("ascii")
            if key != expected_key:
                _fail("ACWR EnvCell Surface source identity is invalid")
        elif key_kind != KeyKind.SYNTHETIC_NEGATIVE:
            _fail("P0 ACWR accepts only exterior and negative fixture keys")
        if disposition == RegistryDisposition.ORDINARY_WATER:
            if special != SpecialFluid.NONE or route != RouteCapability.DEDICATED_ELIGIBLE:
                _fail("ordinary water registry routing is invalid")
        elif disposition == RegistryDisposition.SPECIAL_FLUID:
            if special == SpecialFluid.NONE or route != RouteCapability.EXISTING_OWNER_ONLY:
                _fail("special fluid must identify a class and keep its owner")
        elif (special != SpecialFluid.NONE and
              disposition not in (RegistryDisposition.UNKNOWN,
                                  RegistryDisposition.SPECIAL_FLUID)):
            _fail("non-fluid registry entry carries a special-fluid hint")
        elif route != RouteCapability.EXISTING_OWNER_ONLY:
            _fail("unknown and non-fluid registry entries must keep their owner")
    validate_registry_against_source(keys, entries)
    if len(overrides) < 1:
        _fail("ACWR must retain the P0 reviewed override fixture")
    override = overrides[0]
    if (ZERO_HASH in (override[0], override[1], override[6], override[7], override[8]) or
            _enum(BodyClass, override[2], "override source class") != BodyClass.UNKNOWN or
            _enum(BodyClass, override[3], "override target class") != BodyClass.POND_POOL or
            _enum(EvidenceClass, override[4], "override evidence") !=
            EvidenceClass.REVIEWED_OVERRIDE or override[5] != 1):
        _fail("ACWR reviewed override fixture is invalid")
    reviewed_keys = {(override[0], override[1])}
    for override in overrides[1:]:
        key = (override[0], override[1])
        if (ZERO_HASH in (override[0], override[1], override[6], override[7], override[8]) or
                _enum(BodyClass, override[2], "override source class") != BodyClass.UNKNOWN or
                _enum(BodyClass, override[3], "override target class") in
                (BodyClass.UNKNOWN, BodyClass.INTERIOR, BodyClass.SPECIAL_FLUID) or
                _enum(EvidenceClass, override[4], "override evidence") !=
                EvidenceClass.REVIEWED_OVERRIDE or override[5] != 1):
            _fail("ACWR production reviewed override is invalid")
        if key in reviewed_keys:
            _fail("ACWR reviewed override is duplicated")
        reviewed_keys.add(key)

    bodies = _records(parsed["ACWB"], 1, BODY_RECORD)
    regions = _records(parsed["ACWB"], 2, REGION_RECORD)
    tiles = _records(parsed["ACWB"], 3, TILE_INDEX_RECORD)
    adjacency = _records(parsed["ACWB"], 4, ADJACENCY_RECORD)
    coverage = _records(parsed["ACWB"], 5, COVERAGE_RECORD)
    tile_metas = _records(parsed["ACWT"], 1, TILE_META_RECORD)
    vertices = _records(parsed["ACWT"], 2, VERTEX_RECORD)
    triangles = _records(parsed["ACWT"], 3, TRIANGLE_RECORD)
    seams = _records(parsed["ACWT"], 4, SEAM_RECORD)
    flows = _records(parsed["ACWT"], 5, FLOW_RECORD)
    mask_metas = _records(parsed["ACWM"], 1, MASK_META_RECORD)
    samples = _records(parsed["ACWM"], 2, MASK_SAMPLE_RECORD)

    if [row[0] for row in bodies] != sorted(row[0] for row in bodies):
        _fail("ACWB body records are not canonical")
    if len({row[0] for row in bodies}) != len(bodies):
        _fail("ACWB body identity collision")
    body_by_id = {row[0]: (index, row) for index, row in enumerate(bodies)}
    identity_claims = {}
    body_region_spans = []
    for index, body in enumerate(bodies):
        body_preimage = _domain_preimage(
            "MattekarWaterBodyV1", identities.source, identities.registry,
            identities.classifier, body[2], body[1],
        )
        _claim_identity(identity_claims, body[0], body_preimage, "body")
        if body[0] != _sha(body_preimage):
            _fail("ACWB body identity does not reproduce from its preimage")
        _enum(BodyClass, body[3], "body class")
        _enum(EvidenceClass, body[4], "body evidence")
        route = _enum(RouteCapability, body[5], "body route")
        owner = _enum(CurrentOwner, body[6], "body owner")
        if body[7] != 0 or ZERO_HASH in (body[15], body[16]):
            _fail("ACWB body reserved field or evidence hash is invalid")
        if ((route == RouteCapability.DEDICATED_ELIGIBLE) !=
                (owner == CurrentOwner.TERRAIN_CLASSIC)):
            _fail("ACWB body route and current owner disagree")
        first_region, region_count = body[17], body[18]
        body_region_spans.append((first_region, region_count))
        span = regions[first_region:first_region + region_count]
        if len(span) != region_count or any(row[1] != body[0] for row in span):
            _fail("ACWB body ownership-region span is invalid")
        if not region_count and first_region != len(regions):
            _fail("ACWB empty body region cursor is noncanonical")
        if body[8] != sum(row[10] for row in span):
            _fail("ACWB body sample denominator disagrees with its regions")
    _require_exact_partition(body_region_spans, len(regions), "ACWB body region")

    region_sort = [(row[1], row[0]) for row in regions]
    if region_sort != sorted(region_sort) or len(set(region_sort)) != len(regions):
        _fail("ACWB region records are unsorted or collide")
    region_by_id = {row[0]: (index, row) for index, row in enumerate(regions)}
    region_tile_spans = []
    managed_region_ids = []
    for region_index, region in enumerate(regions):
        if region[1] not in body_by_id:
            _fail("ACWB region references an unknown body")
        region_preimage = _domain_preimage(
            "MattekarWaterRegionV1", region[1],
            struct.pack("<ii", region[2], region[3]), identities.mesher,
            identities.recipe,
        )
        _claim_identity(identity_claims, region[0], region_preimage, "region")
        if region[0] != _sha(region_preimage):
            _fail("ACWB region identity does not reproduce from its preimage")
        first_tile, tile_count, mask_index = region[6], region[7], region[8]
        region_tile_spans.append((first_tile, tile_count))
        span = tiles[first_tile:first_tile + tile_count]
        if len(span) != tile_count or any(row[1] != region[0] for row in span):
            _fail("ACWB region tile span is invalid")
        owner_partition = _enum(
            OwnerPartition, region[5], "region source owner partition"
        )
        disposition = _enum(CoverageDisposition, region[9], "region coverage")
        if (disposition != CoverageDisposition.MANAGED_EXTERIOR or
                owner_partition != OwnerPartition.TERRAIN_CLASSIC or
                tile_count != 1 or mask_index >= len(mask_metas) or
                mask_metas[mask_index][0] != region[0]):
            _fail("managed ACWB region owner, tile, or mask is invalid")
        first_sample, sample_count = mask_metas[mask_index][6], mask_metas[mask_index][11]
        valid_count = sum(_validity_counts(samples, first_sample, sample_count)[1:])
        if region[10] != valid_count or region[13] != mask_metas[mask_index][15]:
            _fail("ACWB region and ACWM metadata disagree")
        managed_region_ids.append(region[0])
        if ZERO_HASH == region[12]:
            _fail("ACWB region source digest is empty")
    _require_exact_partition(region_tile_spans, len(tiles), "ACWB region tile")

    tile_sort = [(region_by_id[row[1]][1][1], row[1], row[0])
                 for row in tiles if row[1] in region_by_id]
    if len(tile_sort) != len(tiles):
        _fail("ACWB tile references an unknown region")
    if tile_sort != sorted(tile_sort) or len(set(tile_sort)) != len(tiles):
        _fail("ACWB tile records are unsorted or collide")
    tile_meta_indices = []
    vertex_spans = []
    triangle_spans = []
    seam_spans = []
    flow_spans = []
    for tile_index, tile in enumerate(tiles):
        if tile[1] not in region_by_id:
            _fail("ACWB tile references an unknown region")
        tile_preimage = _domain_preimage(
            "MattekarWaterTileV1", tile[1],
            struct.pack("<ii", tile[2], tile[3]), identities.mesher,
            identities.recipe,
        )
        _claim_identity(identity_claims, tile[0], tile_preimage, "tile")
        if tile[0] != _sha(tile_preimage):
            _fail("ACWB tile identity does not reproduce from its preimage")
        meta_index = tile[4]
        tile_meta_indices.append(meta_index)
        if (meta_index >= len(tile_metas) or tile_metas[meta_index][0] != tile[0] or
                tile_metas[meta_index][1] != tile[1]):
            _fail("ACWB tile metadata index is invalid")
        meta = tile_metas[meta_index]
        vertex_span = vertices[meta[8]:meta[8] + meta[9]]
        triangle_span = triangles[meta[10]:meta[10] + meta[11]]
        seam_span = seams[meta[12]:meta[12] + meta[13]]
        flow_span = flows[meta[14]:meta[14] + meta[15]]
        vertex_spans.append((meta[8], meta[9]))
        triangle_spans.append((meta[10], meta[11]))
        seam_spans.append((meta[12], meta[13]))
        flow_spans.append((meta[14], meta[15]))
        if (len(vertex_span) != meta[9] or len(triangle_span) != meta[11] or
                len(seam_span) != meta[13] or len(flow_span) != meta[15]):
            _fail("ACWT tile section span exceeds its section")
        if (tile[5] != meta[9] or tile[6] != meta[11] or
                _sha(vertices.raw(meta[8], meta[8] + meta[9])) != meta[16] or
                _sha(triangles.raw(meta[10], meta[10] + meta[11])) != meta[17]):
            _fail("ACWB tile counts or ACWT tile digests disagree")
        low, high = meta[8], meta[8] + meta[9]
        if any(not (low <= corner < high) for triangle in triangle_span
               for corner in triangle[:3]):
            _fail("ACWT triangle references a vertex outside its tile")
        triangle_values = [tuple(sorted(row[:3])) for row in triangle_span]
        if triangle_values != sorted(triangle_values):
            _fail("ACWT triangles are not in canonical numeric vertex-tuple order")
        seam_values = [(row[0], row[1], row[2], row[3]) for row in seam_span]
        vertex_values = [(row[0], row[1], row[2], row[3]) for row in vertex_span]
        if seam_values != vertex_values or any(row[4] != tile[0] for row in seam_span):
            _fail("ACWT seam vertices do not close over the tile vertices")
        if seam_values != sorted(seam_values):
            _fail("ACWT seam vertices are not canonical within the tile")
        for vertex in vertex_span:
            decoded = _decode_octahedral(vertex[5], vertex[6])
            if _encode_octahedral(*decoded) != (vertex[5], vertex[6]) or vertex[7] != 0:
                _fail("ACWT vertex normal or flags are noncanonical")
        for flow in flow_span:
            if (flow[2] > 1_000_000 or flow[3] != 0 or
                    (flow[2] < 750_000 and (flow[0] or flow[1]))):
                _fail("ACWT flow confidence, fallback, or flags are invalid")
    if tile_meta_indices != list(range(len(tile_metas))):
        _fail("ACWT tile metadata contains orphan or reordered records")
    _require_exact_partition(vertex_spans, len(vertices), "ACWT vertex")
    _require_exact_partition(triangle_spans, len(triangles), "ACWT triangle")
    _require_exact_partition(seam_spans, len(seams), "ACWT seam")
    _require_exact_partition(flow_spans, len(flows), "ACWT flow")

    if len(mask_metas) != len(managed_region_ids):
        _fail("ACWM must contain one mask metadata record per managed region")
    if [row[0] for row in mask_metas] != managed_region_ids:
        _fail("ACWM mask metadata order does not match ACWB regions")
    # Keys by their top byte: a whole world has millions, and one set of them all is too large.
    sample_key_buckets = [array("Q") for _ in range(256)]
    mask_sample_spans = []
    for mask_index, mask in enumerate(mask_metas):
        if mask[0] not in region_by_id:
            _fail("ACWM mask references an unknown region")
        region_index, region = region_by_id[mask[0]]
        if (region[7] != 1 or region[6] >= len(tiles) or
                mask[1] != region[1] or mask[2] != tiles[region[6]][0]):
            _fail("ACWM mask body or tile identity disagrees with ACWB")
        first_sample, sample_count = mask[6], mask[11]
        mask_sample_spans.append((first_sample, sample_count))
        span = samples[first_sample:first_sample + sample_count]
        if len(span) != sample_count or _sha(
                samples.raw(first_sample, first_sample + sample_count)) != mask[15]:
            _fail("ACWM sample span or digest is invalid")
        columns = list(zip(*span)) or [()] * 15
        sample_keys = array("Q", columns[0])
        if columns[0] != tuple(sorted(sample_keys)):
            _fail("ACWM samples are not canonical within their region")
        start = 0
        for top, bucket in enumerate(sample_key_buckets):
            stop = bisect_left(sample_keys, (top + 1) << 56, start)
            bucket.extend(sample_keys[start:stop])
            start = stop
        if len(set(zip(columns[1], columns[2]))) != sample_count:
            _fail("ACWM sample coordinates collide within a region")
        # Whole columns settle the usual region; one that differs is walked for what is wrong with it.
        plain = _samples_are_plain(
            columns, body_by_id[region[1]][0], region_index, region[6], mask[14])
        for sample in () if plain else span:
            (sample_key, sx, sy, valid, water, bank, route_boundary,
             distance, body_index, sample_region_index, tile_index,
             disposition_value, _base_z, reserved0, reserved1) = sample
            del sample_key, sx, sy
            # 5.9 million samples: a set lookup, not an IntEnum per sample (issue #8044).
            if disposition_value not in _COVERAGE_DISPOSITIONS:
                _enum(CoverageDisposition, disposition_value, "sample coverage")
            disposition = disposition_value
            if (body_index != body_by_id[region[1]][0] or
                    sample_region_index != region_index or
                    tile_index != region[6] or reserved0 or reserved1):
                _fail("ACWM sample indices or reserved fields are invalid")
            if not valid:
                if (water or bank or route_boundary or
                        disposition != CoverageDisposition.UNKNOWN):
                    _fail("invalid ACWM sample is not fail-closed")
            elif (disposition != CoverageDisposition.MANAGED_EXTERIOR or
                  bank != int(0 <= distance <= mask[14])):
                _fail("valid ACWM sample ownership or bank band is invalid")
            if water > 255:
                _fail("ACWM sample coverage exceeds the u8 contract")
        if tiles[region[6]][7] != first_sample or tiles[region[6]][9] != mask[15]:
            _fail("ACWB tile sample cursor or mask digest disagrees with ACWM")
    _require_exact_partition(mask_sample_spans, len(samples), "ACWM sample")
    for bucket in sample_key_buckets:
        if len(bucket) != len(set(bucket)):
            _fail("ACWM sample key collision")

    if len(coverage) != len(bodies) or [row[0] for row in coverage] != [
            row[0] for row in bodies]:
        _fail("ACWB coverage rows do not close over the body table")
    for body, row in zip(bodies, coverage):
        body_regions = regions[body[17]:body[17] + body[18]]
        managed_count = sum(
            row_region[9] == CoverageDisposition.MANAGED_EXTERIOR
            for row_region in body_regions
        )
        existing_count = 0
        missing_count = sum(
            _validity_counts(samples, mask[6], mask[11])[0]
            for mask in mask_metas if mask[1] == body[0]
        )
        if (row[1] != body[8] or row[2] != missing_count or
                row[3] != body[9] or row[4] != body[10] or
                row[5] != managed_count or row[6] != existing_count or
                row[7] != 0 or row[8] != 0):
            _fail("ACWB body coverage totals are invalid")

    previous_adjacency = None
    for row in adjacency:
        key = (row[0], row[1])
        if row[0] >= row[1] or row[0] not in region_by_id or row[1] not in region_by_id:
            _fail("ACWB adjacency endpoints are invalid or noncanonical")
        if previous_adjacency is not None and key <= previous_adjacency:
            _fail("ACWB adjacency records are unsorted or duplicated")
        if region_by_id[row[0]][1][1] != region_by_id[row[1]][1][1]:
            _fail("ACWB adjacency crosses water bodies")
        _enum(SeamOutcome, row[2], "adjacency seam outcome")
        _enum(CardinalDirection, row[3], "adjacency direction")
        if row[4] != 0 or row[5] != 0 or row[6] == ZERO_HASH:
            _fail("ACWB adjacency seam outcome or reserved fields are invalid")
        previous_adjacency = key

    return {
        "body_count": len(bodies), "region_count": len(regions),
        "tile_count": len(tiles), "sample_count": len(samples),
        "registry_entry_count": len(entries),
    }
