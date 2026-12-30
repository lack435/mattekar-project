"""ADR 0031 P1 deterministic water reconstruction producer."""

from __future__ import annotations

import argparse
import gc
import hashlib
import json
import math
import os
import struct
import sys
from dataclasses import dataclass, field
from array import array
from collections import Counter
from itertools import compress
from pathlib import Path
from typing import Any, Iterable, Mapping, Sequence

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water import contracts_v1


from tools.water.reconstruction_common_v1 import (
    SOURCE_INVENTORY_PATH,
    CONTRACT_PATH,
    OVERRIDES_PATH,
    SCHEMA,
    SOURCE_SCHEMA,
    OVERRIDE_SCHEMA,
    OVERRIDE_AUTHORITY_PHRASE,
    ACWS_HEADER,
    ACWS_MAGIC,
    ACWS_HEADER_BYTES,
    ACWS_VERTEX,
    ACWS_BLOCK_PREFIX,
    CONTROL_SIDE,
    VERTEX_SIDE,
    CELL_SIDE,
    CELL_CENTIMETERS,
    TEXEL_CENTIMETERS,
    BAND_CENTIMETERS,
    BLOCK_RECORD_BYTES,
    MAX_SOURCE_BYTES,
    MAX_OVERRIDE_BYTES,
    WATER_TYPE,
    EXPECTED_EXTRACTOR_SHA256,
    EXPECTED_SOURCE_STREAM_SHA256,
    CLASS_NAMES,
    ReconstructionError,
    SourceVertex,
    SourceBlock,
    SourceDocument,
    Component,
    Classification,
    _fail,
    _sha,
    _write_atomic,
    _canonical,
    _pretty,
    _round_half_away,
    _read_limited,
)
from tools.water.reconstruction_components_v1 import (
    collect_vertices,
    build_components,
    regeneration_diff,
    validate_component_census,
    classify_component,
    classify_world,
    _classify,
    load_classifications,
)


def read_source(path: Path) -> SourceDocument:
    data = _read_limited(path, MAX_SOURCE_BYTES)
    if len(data) < ACWS_HEADER_BYTES:
        _fail("ACWS source is truncated")
    fields = ACWS_HEADER.unpack_from(data)
    (magic, major, minor, header_bytes, file_bytes, control_side, block_count,
     block_record_bytes, reserved, landblock_hash, region_hash, payload_hash,
     extractor_hash, trailing_reserved) = fields
    if (magic, major, minor, header_bytes) != (ACWS_MAGIC, 1, 0, ACWS_HEADER_BYTES):
        _fail("ACWS magic, version, or header size is invalid")
    if file_bytes != len(data) or control_side != CONTROL_SIDE:
        _fail("ACWS file length or control resolution is invalid")
    if block_record_bytes != BLOCK_RECORD_BYTES or reserved or trailing_reserved:
        _fail("ACWS record shape or reserved fields are invalid")
    expected_length = ACWS_HEADER_BYTES + block_count * BLOCK_RECORD_BYTES
    if expected_length != len(data):
        _fail("ACWS block count does not close the file")
    payload = data[ACWS_HEADER_BYTES:]
    if _sha(payload) != payload_hash:
        _fail("ACWS payload hash mismatch")

    blocks = []
    previous_word = -1
    cursor = ACWS_HEADER_BYTES
    for _ in range(block_count):
        block_start = cursor
        word, block_reserved = ACWS_BLOCK_PREFIX.unpack_from(data, cursor)
        cursor += ACWS_BLOCK_PREFIX.size
        if block_reserved or word <= previous_word or word > 0xFEFE:
            _fail("ACWS landblocks are not strictly ordered or valid")
        previous_word = word
        vertices = []
        for _ in range(VERTEX_SIDE * VERTEX_SIDE):
            terrain, height_cm, vertex_reserved = ACWS_VERTEX.unpack_from(data, cursor)
            cursor += ACWS_VERTEX.size
            if vertex_reserved:
                _fail("ACWS vertex reserved field is nonzero")
            vertices.append(SourceVertex(terrain, height_cm))
        coverage = data[cursor:cursor + CONTROL_SIDE * CONTROL_SIDE]
        cursor += len(coverage)
        if not any(vertex.is_water for vertex in vertices):
            _fail("ACWS includes a landblock without source type-0x10 evidence")
        block_bytes = data[block_start:cursor]
        blocks.append(SourceBlock(
            word, tuple(vertices), coverage, _sha(block_bytes),
        ))
    if cursor != len(data):
        _fail("ACWS source has trailing bytes")
    return SourceDocument(
        tuple(blocks), landblock_hash, region_hash, payload_hash,
        extractor_hash, _sha(data),
    )


def _inventory_binding(root: Path) -> tuple[bytes, bytes, bytes, dict[str, Any]]:
    try:
        inventory = json.loads((root / SOURCE_INVENTORY_PATH).read_text(
            encoding="ascii",
        ))
    except (OSError, ValueError, TypeError) as exc:
        raise ReconstructionError(f"cannot read P0 source inventory: {exc}") from exc
    rows = {
        row["domain"]: row for row in inventory["source_basis"]["record_sets"]
    }
    try:
        source_identity = bytes.fromhex(inventory["source_identity_sha256"])
        landblock_hash = bytes.fromhex(rows["cell-landblock"]["sha256"])
        region_hash = bytes.fromhex(rows["portal-region"]["sha256"])
    except (KeyError, TypeError, ValueError) as exc:
        raise ReconstructionError(f"P0 source inventory binding is invalid: {exc}") from exc
    return source_identity, landblock_hash, region_hash, inventory


def validate_source_binding(source: SourceDocument, root: Path = ROOT) -> dict[str, Any]:
    if source.extractor_hash != EXPECTED_EXTRACTOR_SHA256:
        _fail("ACWS extractor revision is not the accepted strict-alpha P1 producer")
    source_identity, landblock_hash, region_hash, inventory = _inventory_binding(root)
    if (source.landblock_record_hash, source.region_record_hash) != (landblock_hash, region_hash):
        return {
            "source_identity": _sha(b"MattekarCustomWaterSourceV1\0" + source.landblock_record_hash
                                    + source.region_record_hash + source.payload_hash),
            "inventory": None,
        }
    if source.file_sha256 != EXPECTED_SOURCE_STREAM_SHA256:
        _fail("ACWS bytes do not match the accepted P1 source stream")
    return {
        "source_identity": source_identity,
        "inventory": inventory,
    }


def _split_northwest_southeast(
    block_x: int, block_y: int, cell_x: int, cell_y: int,
) -> bool:
    """Return True when the cell's diagonal runs north-west to south-east.

    Clean-room from the retail client's CLandBlockStruct::ConstructPolygons
    (0x532A50) as documented in datpipe/LandSplit.cs: a 32-bit wrapping hash of
    the global cell coordinates whose top bit set means a SW-NE cut, so a clear
    top bit means NW-SE.
    """
    global_x = (block_x * CELL_SIDE + cell_x) & 0xFFFFFFFF
    global_y = (block_y * CELL_SIDE + cell_y) & 0xFFFFFFFF
    split_hash = (
        (global_x * 0x0CCAC033 + 0x6C1AC587) * global_y
        - global_x * 0x421BE3BD
        - 0x519B8F25
    ) & 0xFFFFFFFF
    return split_hash < 0x80000000


def _cell_texel_owners(
    sample_owner: Mapping[tuple[int, int], int], global_x: int, global_y: int, texels_per_cell: int,
) -> list[list[int]]:
    """The water component each texel of one cell belongs to, as rows of texels: the nearest corner's."""
    corners = (
        (global_x, global_y), (global_x + 1, global_y),
        (global_x + 1, global_y + 1), (global_x, global_y + 1),
    )
    owners = {sample_owner[corner] for corner in corners if corner in sample_owner}
    if not owners:
        _fail("positive control coverage has no source water component")
    if len(owners) == 1:
        return [[*owners] * texels_per_cell] * texels_per_cell
    result = []
    for texel_y in range(texels_per_cell):
        row = []
        for texel_x in range(texels_per_cell):
            center_x = (texel_x + 0.5) / texels_per_cell
            center_y = (texel_y + 0.5) / texels_per_cell
            distances = []
            for corner_index, corner in enumerate(corners):
                candidate = sample_owner.get(corner)
                if candidate is None:
                    continue
                corner_x = 1.0 if corner_index in (1, 2) else 0.0
                corner_y = 1.0 if corner_index in (2, 3) else 0.0
                distances.append((
                    (center_x - corner_x) ** 2 + (center_y - corner_y) ** 2,
                    candidate,
                ))
            row.append(min(distances)[1])
        result.append(row)
    return result


def _component_assignments(
    blocks: Sequence[SourceBlock],
    components: Sequence[Component],
) -> dict[int, array]:
    if len(components) > 256:
        _fail("water component count exceeds the frozen 256-component cap")
    sample_owner = {
        sample: component.ordinal
        for component in components for sample in component.samples
    }
    assignments = {}
    texels_per_cell = CONTROL_SIDE // CELL_SIDE
    for block in blocks:
        block_assignments = array("h", [-1]) * (CONTROL_SIDE * CONTROL_SIDE)
        # A cell's corners decide its texels' owner, so each covered cell looks them up once (issue #8044).
        for cell_x in range(CELL_SIDE):
            for cell_y in range(CELL_SIDE):
                owners = None
                for local_y in range(texels_per_cell):
                    start = (cell_y * texels_per_cell + local_y) * CONTROL_SIDE + cell_x * texels_per_cell
                    row = block.coverage[start:start + texels_per_cell]
                    if not any(row):
                        continue
                    if owners is None:
                        owners = _cell_texel_owners(
                            sample_owner, block.block_x * CELL_SIDE + cell_x,
                            block.block_y * CELL_SIDE + cell_y, texels_per_cell)
                    for local_x, coverage in enumerate(row):
                        if coverage:
                            block_assignments[start + local_x] = owners[local_y][local_x]
        assignments[block.word] = block_assignments
    return assignments


def _distance_field(
    block: SourceBlock,
    component_ordinal: int,
    blocks_by_word: Mapping[int, SourceBlock],
    assignments: Mapping[int, array],
) -> list[int]:
    halo = BAND_CENTIMETERS // TEXEL_CENTIMETERS
    side = CONTROL_SIDE + 2 * halo
    # ADR 0031 P5A (f6): `body_wet` (this body's owned water) sets the signed-distance SIGN, but the
    # shore ("dry") distance is measured to the nearest SOURCE-dry texel, not to the nearest
    # not-this-body texel. Another body's water -- or this body's ceded water -- is source-wet, so it
    # is a route boundary, not shore, and does not draw the winner's shore fade toward the seam.
    # Rows are gathered a neighbor block at a time: (block step, its texel span, where that lands).
    spans = ((-1, CONTROL_SIDE - halo, CONTROL_SIDE), (0, 0, CONTROL_SIDE), (1, 0, halo))
    body_wet = []
    source_wet = []
    valid = []
    for row in range(side):
        block_step_y, local_y = divmod(row - halo, CONTROL_SIDE)
        block_y = block.block_y + block_step_y
        body_row: list[bool] = []
        source_row: list[bool] = []
        valid_row: list[bool] = []
        for block_step_x, first, last in spans:
            block_x = block.block_x + block_step_x
            word = (block_x << 8) | block_y
            neighbor = blocks_by_word.get(word)
            if neighbor is None:
                dry = [False] * (last - first)
                body_row += dry
                source_row += dry
                valid_row += [0 <= block_x <= 254 and 0 <= block_y <= 254] * (last - first)
                continue
            start = local_y * CONTROL_SIDE
            wet = [coverage >= 128 for coverage in neighbor.coverage[start + first:start + last]]
            source_row += wet
            valid_row += [True] * (last - first)
            body_row += [is_wet and owner == component_ordinal for is_wet, owner in
                         zip(wet, assignments[word][start + first:start + last])]
        body_wet.append(body_row)
        source_wet.append(source_row)
        valid.append(valid_row)

    def transform(seed: list[list[bool]]) -> list[list[int]]:
        infinity = BAND_CENTIMETERS + 4 * TEXEL_CENTIMETERS
        result = [[0 if is_seed and is_valid else infinity for is_seed, is_valid in zip(*rows)]
                  for rows in zip(seed, valid)]
        if not any(0 in row for row in result):
            return [[BAND_CENTIMETERS] * side for _ in range(side)]
        straight = TEXEL_CENTIMETERS
        diagonal = _round_half_away(TEXEL_CENTIMETERS * math.sqrt(2.0))
        # Beyond the edges lies a value too far to win, so every texel has all its neighbors.
        beyond = [infinity + diagonal] * (side + 2)
        for forward in (True, False):
            limit = infinity if forward else BAND_CENTIMETERS
            previous = beyond
            order = range(side) if forward else range(side - 1, -1, -1)
            for y in order:
                # The way back is the way there on mirrored rows.
                row = result[y] if forward else result[y][::-1]
                beside = beyond[0]
                current = [beside]
                for x, value in enumerate(row):
                    if value:
                        if beside + straight < value:
                            value = beside + straight
                        near = previous[x + 1] + straight
                        if near < value:
                            value = near
                        near = previous[x] + diagonal
                        if near < value:
                            value = near
                        near = previous[x + 2] + diagonal
                        if near < value:
                            value = near
                        if value > limit:
                            value = limit
                    current.append(value)
                    beside = value
                current.append(beyond[0])
                previous = current
                result[y] = current[1:-1] if forward else current[-2:0:-1]
        return result

    source_dry = [[valid[y][x] and not source_wet[y][x] for x in range(side)]
                  for y in range(side)]
    distance_to_wet = transform(body_wet)
    distance_to_dry = transform(source_dry)
    output = []
    for y in range(halo, halo + CONTROL_SIDE):
        for x in range(halo, halo + CONTROL_SIDE):
            output.append(distance_to_dry[y][x] if body_wet[y][x]
                          else -distance_to_wet[y][x])
    return output


def _height_at(block: SourceBlock, texel_x: int, texel_y: int) -> int:
    texels_per_cell = CONTROL_SIDE // CELL_SIDE
    cell_x = texel_x // texels_per_cell
    cell_y = texel_y // texels_per_cell
    u = (texel_x % texels_per_cell + 0.5) / texels_per_cell
    v = (texel_y % texels_per_cell + 0.5) / texels_per_cell
    heights = (
        block.vertex(cell_x, cell_y).height_cm,
        block.vertex(cell_x + 1, cell_y).height_cm,
        block.vertex(cell_x + 1, cell_y + 1).height_cm,
        block.vertex(cell_x, cell_y + 1).height_cm,
    )
    if _split_northwest_southeast(block.block_x, block.block_y, cell_x, cell_y):
        if u + v <= 1.0:
            value = heights[0] + u * (heights[1] - heights[0]) + v * (heights[3] - heights[0])
        else:
            value = heights[2] + (1.0 - u) * (heights[3] - heights[2]) + (1.0 - v) * (heights[1] - heights[2])
    elif u >= v:
        value = heights[0] + u * (heights[1] - heights[0]) + v * (heights[2] - heights[1])
    else:
        value = heights[0] + u * (heights[2] - heights[3]) + v * (heights[3] - heights[0])
    return _round_half_away(value)


def _shoreline_length_cm(
    region: Mapping[str, Any],
    blocks_by_word: Mapping[int, SourceBlock],
) -> int:
    # ADR 0031 P5A (f6): physical shoreline is only where a covered texel abuts a SOURCE-dry
    # neighbor. A neighbor that is any body's source water -- another body, or this body's ceded
    # water in a lost landblock -- is a water-water ownership seam handled by the route-boundary
    # taper, not a shore edge. So the land/shore decision keys off source coverage (block.coverage),
    # never the emitted (winner-masked) region coverage.
    # Each side compares the whole region with its neighbors' texels moved one step (issue #8044).
    block = region["block"]
    side = CONTROL_SIDE

    def source(step_x: int, step_y: int) -> bytes:
        neighbor = blocks_by_word.get(((block.block_x + step_x) << 8) | (block.block_y + step_y))
        return bytes(side * side) if neighbor is None else neighbor.coverage

    here = source(0, 0)
    left, right = source(-1, 0), source(1, 0)
    rows = range(0, side * side, side)
    neighbors = (
        b"".join(left[row + side - 1:row + side] + here[row:row + side - 1] for row in rows),
        b"".join(here[row + 1:row + side] + right[row:row + 1] for row in rows),
        source(0, -1)[-side:] + here[:-side],
        here[side:] + source(0, 1)[:side],
    )
    covered = int.from_bytes(region["coverages"].translate(_IS_COVERED), "little")
    return TEXEL_CENTIMETERS * sum(
        (covered & int.from_bytes(neighbor.translate(_IS_DRY), "little")).bit_count()
        for neighbor in neighbors
    )


# Coverage byte -> 1 when the texel counts as water (as dry), else 0.
_IS_COVERED = bytes(value >= 128 for value in range(256))
_IS_DRY = bytes(value < 128 for value in range(256))


def _production_registry(
    base_registry: bytes,
    classifications: Sequence[Classification],
    override_document_hash: bytes,
) -> bytes:
    parsed = contracts_v1.parse_artifact(base_registry, "ACWR")
    # ADR 0031 P5A (f8): the frozen P5 threshold-config hash is threaded into the PRODUCTION
    # classifier identity (the base fixture used only the config-hash builder), and the domain tag is
    # bumped P1 -> P5, so any threshold change re-keys every body/region id and takes the fresh
    # generation path (f11). Only reviewed overrides -- not auto classifications -- become ACWR
    # reviewed-override rows; auto classes live on the body records with GEOMETRY_AND_HEIGHT evidence.
    classifier_hash = _sha(
        b"MattekarWaterClassifierP5V1\0" + parsed.identities.classifier +
        contracts_v1.P5_CLASSIFIER_CONFIG_SHA256 + override_document_hash
    )
    identities = contracts_v1.Identities(
        contracts_v1.ZERO_HASH, contracts_v1.ZERO_HASH, classifier_hash,
        contracts_v1.ZERO_HASH, parsed.identities.recipe,
    )
    sections = []
    for section in parsed.sections:
        payload = section.payload
        count = section.count
        if section.kind == 3:
            production_rows = []
            for classification in classifications:
                if classification.evidence != contracts_v1.EvidenceClass.REVIEWED_OVERRIDE:
                    continue
                component = classification.component
                scope = _sha(
                    b"MattekarWaterOverrideScopeV1\0" +
                    struct.pack("<iiI", component.seed[0], component.seed[1],
                                len(component.samples))
                )
                production_rows.append(contracts_v1.REGISTRY_OVERRIDE.pack(
                    scope, component.digest, contracts_v1.BodyClass.UNKNOWN,
                    classification.body_class, classification.evidence, 1,
                    classification.authority_sha256,
                    classification.reason_sha256,
                    classification.review_sha256,
                ))
            production_rows.sort()
            payload = payload + b"".join(production_rows)
            count += len(production_rows)
        sections.append(contracts_v1.Section(
            section.kind, payload, count, section.record_bytes, section.flags,
        ))
    return contracts_v1.build_artifact("ACWR", identities, sections)


def _artifact_identities(source_identity: bytes, registry: bytes) -> contracts_v1.Identities:
    registry_parsed = contracts_v1.parse_artifact(registry, "ACWR")
    frozen = contracts_v1.parse_artifact(
        (ROOT / CONTRACT_PATH / "water_index.acwb").read_bytes(), "ACWB",
    ).identities
    return contracts_v1.Identities(
        source_identity, _sha(registry), registry_parsed.identities.classifier,
        frozen.mesher, frozen.recipe,
    )


def _body_id(identities: contracts_v1.Identities, component: Component) -> bytes:
    seed = struct.pack("<iiQ", component.seed[0], component.seed[1], 0)
    return contracts_v1._body_id(identities, seed, component.digest)


def validate_offline_static_boundary(blobs: Mapping[str, bytes]) -> dict[str, Any]:
    acwb = contracts_v1.parse_artifact(blobs["ACWB"], "ACWB")
    acwt = contracts_v1.parse_artifact(blobs["ACWT"], "ACWT")
    bodies = contracts_v1._records(acwb, 1, contracts_v1.BODY_RECORD)
    vertices = contracts_v1._records(acwt, 2, contracts_v1.VERTEX_RECORD)
    flows = contracts_v1._records(acwt, 5, contracts_v1.FLOW_RECORD)
    if any(vertex[3] != vertex[4] for vertex in vertices):
        _fail("P1 static proof contains a displaced BaseSurface vertex")
    if len(flows):
        _fail("P1 static proof contains an authored flow vector")
    unsupported_with_regions = [
        body[0].hex() for body in bodies
        if body[3] in (
            contracts_v1.BodyClass.INTERIOR,
            contracts_v1.BodyClass.SPECIAL_FLUID,
            contracts_v1.BodyClass.UNKNOWN,
        ) and body[18]
    ]
    if unsupported_with_regions:
        _fail("P1 static proof manages an unsupported body class")
    forbidden = ("collision", "navigation", "gameplay", "camera", "weather_blocker")
    fields = [field for values in contracts_v1.RECORD_FIELDS.values() for field in values]
    if any(term in field for term in forbidden for field in fields):
        _fail("P1 artifact schema unexpectedly carries runtime authority fields")
    return {
        "authored_flow_vector_count": 0,
        "base_equals_source_vertex_count": len(vertices),
        "classic_visibility_change": "not-representable-in-offline-v1-artifacts",
        "runtime_authority_fields": [],
        "unsupported_managed_body_count": 0,
    }


def _resolve_bodies(
    components: Sequence[Component],
    by_ordinal: Mapping[int, Classification],
    identities: contracts_v1.Identities,
) -> list[dict[str, Any]]:
    bodies = []
    for component in components:
        classification = by_ordinal.get(component.ordinal)
        body_class = (classification.body_class if classification
                      else contracts_v1.BodyClass.UNKNOWN)
        evidence = (classification.evidence if classification
                    else contracts_v1.EvidenceClass.INCOMPLETE)
        # ADR 0031 P4C: class-aware route -- a classification of a deferred class (should be
        # unreachable through the ACWR-validated pipeline) still fails closed to the existing owner.
        is_dedicated = (classification is not None and
                        contracts_v1.is_dedicated_eligible(classification.body_class))
        route = (contracts_v1.RouteCapability.DEDICATED_ELIGIBLE if is_dedicated
                 else contracts_v1.RouteCapability.EXISTING_OWNER_ONLY)
        owner = (contracts_v1.CurrentOwner.TERRAIN_CLASSIC if is_dedicated
                 else contracts_v1.CurrentOwner.EXISTING_OWNER_UNSUPPORTED)
        bodies.append({
            "component": component,
            "body_id": _body_id(identities, component),
            "class": body_class,
            "evidence": evidence,
            "route": route,
            "owner": owner,
            "classification": classification,
        })
    bodies.sort(key=lambda row: row["body_id"])
    for index, body in enumerate(bodies):
        body["body_index"] = index
    return bodies


def _resolve_regions(
    blocks: Sequence[SourceBlock],
    bodies: Sequence[dict[str, Any]],
    body_by_ordinal: Mapping[int, dict[str, Any]],
    eligible: set[int],
    assignments: Mapping[int, array],
    identities: contracts_v1.Identities,
) -> tuple[list[dict[str, Any]], dict[int, int], dict[int, int]]:
    regions = []
    # ADR 0031 P5A winner-takes-landblock (f1): the native ACWM parser accepts exactly one ownership
    # region per landblock (AcWaterArtifacts.cpp:1103), so a landblock claimed by more than one
    # eligible body resolves to a single owner deterministically -- the body owning the most water
    # samples there, tiebroken by body_id. The loser's samples in that landblock get no region and
    # render TerrainClassic; the ceded coverage is reported (design 3), not silently dropped.
    ceded_landblocks = {body["component"].ordinal: 0 for body in bodies}
    ceded_samples = {body["component"].ordinal: 0 for body in bodies}
    for block in blocks:
        owned_samples = {
            owner: count for owner, count in Counter(compress(
                assignments[block.word], block.coverage.translate(_IS_COVERED))).items()
            if owner in eligible
        }
        if not owned_samples:
            continue
        winner = min(
            owned_samples,
            key=lambda ordinal: (
                -owned_samples[ordinal], body_by_ordinal[ordinal]["body_id"],
            ),
        )
        for ordinal, count in owned_samples.items():
            if ordinal != winner:
                ceded_landblocks[ordinal] += 1
                ceded_samples[ordinal] += count
        body = body_by_ordinal[winner]
        region_id = contracts_v1._region_id(
            identities, body["body_id"], block.block_x, block.block_y,
        )
        tile_id = contracts_v1._tile_id(identities, region_id, 0, 0)
        regions.append({
            "body": body, "block": block, "region_id": region_id,
            "tile_id": tile_id,
        })
    regions.sort(key=lambda row: (row["body"]["body_id"], row["region_id"]))
    for index, region in enumerate(regions):
        region["region_index"] = index
        region["tile_index"] = index
        block = region["block"]
        ordinal = region["body"]["component"].ordinal
        # A texel without an owner has no coverage, so a block of one body is its region as it stands.
        region["coverages"] = bytes(block.coverage) if set(assignments[block.word]) <= {-1, ordinal} else bytes(
            coverage if owner == ordinal else 0
            for coverage, owner in zip(block.coverage, assignments[block.word])
        )
    return regions, ceded_landblocks, ceded_samples


@dataclass
class _TileStreams:
    """ACWT/ACWM/ACWB region-side rows, appended by _emit_region in region order."""

    vertices: list[bytes] = field(default_factory=list)
    triangles: list[bytes] = field(default_factory=list)
    seams: list[bytes] = field(default_factory=list)
    tile_metas: list[bytes] = field(default_factory=list)
    mask_samples: bytearray = field(default_factory=bytearray)
    mask_sample_count: int = 0
    mask_metas: list[bytes] = field(default_factory=list)
    region_records: list[bytes] = field(default_factory=list)
    tile_records: list[bytes] = field(default_factory=list)
    tile_vertex_counts: list[int] = field(default_factory=list)
    tile_triangle_counts: list[int] = field(default_factory=list)
    total_weighted_area: int = 0


def _region_mesh(
    region: Mapping[str, Any], first_vertex: int,
) -> tuple[set[tuple[int, int]], list[tuple[int, ...]], list[bytes], list[bytes], list[bytes]]:
    """One region's iso-boundary cell mesh: its used corners, semantic vertices and ACWT rows."""
    block = region["block"]
    local_coverages = region["coverages"]

    active_cells = set()
    texels_per_cell = CONTROL_SIDE // CELL_SIDE
    for texel_y in range(CONTROL_SIDE):
        for texel_x in range(CONTROL_SIDE):
            if local_coverages[texel_y * CONTROL_SIDE + texel_x] >= 128:
                active_cells.add((
                    texel_x // texels_per_cell, texel_y // texels_per_cell,
                ))
    used_corners = set()
    for cell_x, cell_y in active_cells:
        used_corners.update((
            (cell_x, cell_y), (cell_x + 1, cell_y),
            (cell_x + 1, cell_y + 1), (cell_x, cell_y + 1),
        ))
    if not used_corners:
        _fail(
            f"managed region 0x{block.word:04x} has no iso-boundary mesh cells"
        )
    semantic_vertices = []
    for local_x, local_y in used_corners:
        global_x = block.block_x * CELL_SIDE + local_x
        global_y = block.block_y * CELL_SIDE + local_y
        z = block.vertex(local_x, local_y).height_cm
        seam_key = int.from_bytes(_sha(struct.pack(
            "<32siii", region["body"]["body_id"], global_x, global_y, z,
        ))[:8], "little")
        semantic_vertices.append((seam_key, global_x, global_y, z, local_x, local_y))
    semantic_vertices.sort(key=lambda row: row[:4])
    corner_indices = {}
    tile_vertex_rows = []
    seam_rows = []
    for local_index, (seam_key, global_x, global_y, z, local_x, local_y) in enumerate(semantic_vertices):
        index = first_vertex + local_index
        corner_indices[(local_x, local_y)] = index
        row = contracts_v1.VERTEX_RECORD.pack(
            seam_key, global_x * CELL_CENTIMETERS,
            global_y * CELL_CENTIMETERS, z, z, 0, 0, 0,
        )
        tile_vertex_rows.append(row)
        seam_rows.append(contracts_v1.SEAM_RECORD.pack(
            seam_key, global_x * CELL_CENTIMETERS,
            global_y * CELL_CENTIMETERS, z, region["tile_id"],
        ))

    tile_triangle_values = []
    for cell_x, cell_y in sorted(active_cells):
        lower_left = corner_indices[(cell_x, cell_y)]
        lower_right = corner_indices[(cell_x + 1, cell_y)]
        upper_right = corner_indices[(cell_x + 1, cell_y + 1)]
        upper_left = corner_indices[(cell_x, cell_y + 1)]
        if _split_northwest_southeast(block.block_x, block.block_y, cell_x, cell_y):
            values = ((lower_left, lower_right, upper_left),
                      (lower_right, upper_right, upper_left))
        else:
            values = ((lower_left, lower_right, upper_right),
                      (upper_left, lower_left, upper_right))
        for value in values:
            tile_triangle_values.append((*value, 0, 0))
    tile_triangle_values.sort(key=lambda row: tuple(sorted(row[:3])))
    tile_triangle_rows = [
        contracts_v1.TRIANGLE_RECORD.pack(*row)
        for row in tile_triangle_values
    ]
    return used_corners, semantic_vertices, tile_vertex_rows, seam_rows, tile_triangle_rows


def _region_mask_samples(
    region: Mapping[str, Any],
    distances: Sequence[int],
    region_by_key: Mapping[tuple[bytes, int, int], dict[str, Any]],
) -> tuple[list[bytes], int]:
    """One region's ACWM mask-sample rows (sample-key order) and its weighted water area."""
    block = region["block"]
    local_coverages = region["coverages"]
    local_sample_rows = []
    weighted_area = 0
    body_id = region["body"]["body_id"]
    left_neighbor = region_by_key.get((body_id, block.block_x - 1, block.block_y))
    right_neighbor = region_by_key.get((body_id, block.block_x + 1, block.block_y))
    bottom_neighbor = region_by_key.get((body_id, block.block_x, block.block_y - 1))
    top_neighbor = region_by_key.get((body_id, block.block_x, block.block_y + 1))
    left_edge = (None if left_neighbor is None else bytes(
        left_neighbor["coverages"][y * CONTROL_SIDE + CONTROL_SIDE - 1]
        for y in range(CONTROL_SIDE)
    ))
    right_edge = (None if right_neighbor is None else bytes(
        right_neighbor["coverages"][y * CONTROL_SIDE]
        for y in range(CONTROL_SIDE)
    ))
    bottom_edge = (None if bottom_neighbor is None else
                   bottom_neighbor["coverages"][(CONTROL_SIDE - 1) * CONTROL_SIDE:])
    top_edge = (None if top_neighbor is None else
                top_neighbor["coverages"][:CONTROL_SIDE])
    for texel_y in range(CONTROL_SIDE):
        for texel_x in range(CONTROL_SIDE):
            offset = texel_y * CONTROL_SIDE + texel_x
            coverage = local_coverages[offset]
            weighted_area += coverage * TEXEL_CENTIMETERS * TEXEL_CENTIMETERS // 255
            distance = distances[offset]
            sample_key = int.from_bytes(_sha(struct.pack(
                "<32sHH", region["region_id"], texel_x, texel_y,
            ))[:8], "little")
            left_boundary = left_edge is None or left_edge[texel_y] < 128
            right_boundary = right_edge is None or right_edge[texel_y] < 128
            bottom_boundary = bottom_edge is None or bottom_edge[texel_x] < 128
            top_boundary = top_edge is None or top_edge[texel_x] < 128
            route_boundary = int(
                (left_boundary and (texel_x + 0.5) * TEXEL_CENTIMETERS <= BAND_CENTIMETERS) or
                (right_boundary and (CONTROL_SIDE - texel_x - 0.5) * TEXEL_CENTIMETERS <= BAND_CENTIMETERS) or
                (bottom_boundary and (texel_y + 0.5) * TEXEL_CENTIMETERS <= BAND_CENTIMETERS) or
                (top_boundary and (CONTROL_SIDE - texel_y - 0.5) * TEXEL_CENTIMETERS <= BAND_CENTIMETERS)
            )
            row = contracts_v1.MASK_SAMPLE_RECORD.pack(
                sample_key, texel_x, texel_y, 1, coverage,
                int(coverage >= 128 and 0 <= distance <= BAND_CENTIMETERS),
                route_boundary,
                distance, region["body"]["body_index"],
                region["region_index"], region["tile_index"],
                contracts_v1.CoverageDisposition.MANAGED_EXTERIOR,
                _height_at(block, texel_x, texel_y), 0, 0,
            )
            local_sample_rows.append((sample_key, row))
    local_sample_rows.sort(key=lambda item: item[0])
    return [row for _, row in local_sample_rows], weighted_area


def _region_samples(
    region: Mapping[str, Any],
    blocks_by_word: Mapping[int, SourceBlock],
    assignments: Mapping[int, array],
    region_by_key: Mapping[tuple[bytes, int, int], Mapping[str, Any]],
) -> tuple[bytes, int, int]:
    """One region's joined ACWM mask-sample rows, their count, and its weighted water area."""
    distances = _distance_field(
        region["block"], region["ordinal"], blocks_by_word, assignments,
    )
    rows, weighted_area = _region_mask_samples(region, distances, region_by_key)
    return b"".join(rows), len(rows), weighted_area


# Fewer regions than this bake in this process: a pool's start-up costs more than it saves.
PARALLEL_MIN_REGIONS = 32
MAX_REGION_WORKERS = 8
_WORKER_INPUTS: dict[str, Any] = {}


def _slim_region(region: Mapping[str, Any]) -> dict[str, Any]:
    """The fields _region_samples reads, without the body's component (its whole sample list)."""
    return {
        "block": region["block"], "coverages": region["coverages"],
        "region_id": region["region_id"], "region_index": region["region_index"],
        "tile_index": region["tile_index"], "ordinal": region["body"]["component"].ordinal,
        "body": {"body_id": region["body"]["body_id"], "body_index": region["body"]["body_index"]},
    }


def _init_region_worker(blocks_by_word, assignments, region_by_key) -> None:
    _WORKER_INPUTS.update(blocks_by_word=blocks_by_word, assignments=assignments,
                          region_by_key=region_by_key)


def _region_samples_in_worker(region: Mapping[str, Any]) -> tuple[bytes, int, int]:
    return _region_samples(region, _WORKER_INPUTS["blocks_by_word"],
                           _WORKER_INPUTS["assignments"], _WORKER_INPUTS["region_by_key"])


def _all_region_samples(
    regions: Sequence[dict[str, Any]],
    blocks_by_word: Mapping[int, SourceBlock],
    assignments: Mapping[int, array],
    region_by_key: Mapping[tuple[bytes, int, int], dict[str, Any]],
) -> list[tuple[bytes, int, int]]:
    """Every region's mask samples, in region order. Each region is independent of the others, so
    a whole world fans out across processes (issue #8044); the rows are the same either way. A pool
    that cannot start or breaks falls back to baking here."""
    slim = [_slim_region(region) for region in regions]
    workers = min(os.cpu_count() or 1, MAX_REGION_WORKERS)
    if len(regions) >= PARALLEL_MIN_REGIONS and workers > 1:
        from concurrent.futures.process import BrokenProcessPool
        from tools.biome import pool_lifeline
        neighbors = {key: {"coverages": row["coverages"]} for key, row in region_by_key.items()}
        try:
            with pool_lifeline.pool(workers, _init_region_worker,
                                    (blocks_by_word, assignments, neighbors)) as executor:
                return list(executor.map(_region_samples_in_worker, slim,
                                         chunksize=max(1, len(slim) // (workers * 4))))
        except (BrokenProcessPool, OSError) as exc:
            print(f"water reconstruction: worker pool failed ({type(exc).__name__}: {exc}); "
                  "baking the regions in this process", file=sys.stderr, flush=True)
    return [_region_samples(region, blocks_by_word, assignments, region_by_key) for region in slim]


def _emit_region(
    region: dict[str, Any],
    samples: tuple[bytes, int, int],
    streams: _TileStreams,
) -> None:
    """Append one region's mesh, mask and index rows to the streams; record its area and edges."""
    block = region["block"]

    first_vertex = len(streams.vertices)
    first_seam = len(streams.seams)
    (used_corners, semantic_vertices, tile_vertex_rows, seam_rows,
     tile_triangle_rows) = _region_mesh(region, first_vertex)
    streams.vertices.extend(tile_vertex_rows)
    streams.seams.extend(seam_rows)
    first_triangle = len(streams.triangles)
    streams.triangles.extend(tile_triangle_rows)
    streams.tile_vertex_counts.append(len(tile_vertex_rows))
    streams.tile_triangle_counts.append(len(tile_triangle_rows))

    first_sample = streams.mask_sample_count
    sample_bytes, sample_count, weighted_area = samples
    streams.mask_samples.extend(sample_bytes)
    streams.mask_sample_count += sample_count
    sample_digest = _sha(sample_bytes)
    streams.total_weighted_area += weighted_area

    minimum_x = block.block_x * CELL_SIDE * CELL_CENTIMETERS
    minimum_y = block.block_y * CELL_SIDE * CELL_CENTIMETERS
    maximum_x = minimum_x + CELL_SIDE * CELL_CENTIMETERS
    maximum_y = minimum_y + CELL_SIDE * CELL_CENTIMETERS
    z_values = [block.vertex(x, y).height_cm
                for x, y in used_corners]
    streams.tile_metas.append(contracts_v1.TILE_META_RECORD.pack(
        region["tile_id"], region["region_id"], minimum_x, minimum_y,
        min(z_values), maximum_x, maximum_y, max(z_values),
        first_vertex, len(tile_vertex_rows), first_triangle,
        len(tile_triangle_rows), first_seam, len(seam_rows), 0, 0,
        _sha(b"".join(tile_vertex_rows)), _sha(b"".join(tile_triangle_rows)),
    ))
    streams.mask_metas.append(contracts_v1.MASK_META_RECORD.pack(
        region["region_id"], region["body"]["body_id"], region["tile_id"],
        block.word, CONTROL_SIDE, 1, first_sample,
        minimum_x, minimum_y, maximum_x, maximum_y,
        CONTROL_SIDE * CONTROL_SIDE, 128, 255, BAND_CENTIMETERS,
        sample_digest,
    ))
    region_source = _sha(
        b"MattekarWaterRegionSourceV1\0" + block.source_sha256 +
        region["body"]["component"].digest,
    )
    streams.region_records.append(contracts_v1.REGION_RECORD.pack(
        region["region_id"], region["body"]["body_id"],
        block.block_x, block.block_y, block.word,
        contracts_v1.OwnerPartition.TERRAIN_CLASSIC,
        region["tile_index"], 1, region["region_index"],
        contracts_v1.CoverageDisposition.MANAGED_EXTERIOR,
        CONTROL_SIDE * CONTROL_SIDE, weighted_area,
        region_source, sample_digest,
    ))
    streams.tile_records.append(contracts_v1.TILE_INDEX_RECORD.pack(
        region["tile_id"], region["region_id"], 0, 0,
        region["tile_index"], len(tile_vertex_rows), len(tile_triangle_rows),
        first_sample, block.source_sha256, sample_digest,
    ))
    region["weighted_area"] = weighted_area
    region["edge_vertices"] = {
        "left": {(x, y, z) for _, x, y, z, local_x, _ in semantic_vertices if local_x == 0},
        "right": {(x, y, z) for _, x, y, z, local_x, _ in semantic_vertices if local_x == CELL_SIDE},
        "bottom": {(x, y, z) for _, x, y, z, _, local_y in semantic_vertices if local_y == 0},
        "top": {(x, y, z) for _, x, y, z, _, local_y in semantic_vertices if local_y == CELL_SIDE},
    }


def _body_records(
    bodies: Sequence[dict[str, Any]],
    regions: Sequence[dict[str, Any]],
    regions_by_body: Mapping[bytes, Sequence[dict[str, Any]]],
    blocks_by_word: Mapping[int, SourceBlock],
) -> tuple[list[bytes], list[bytes]]:
    body_records = []
    coverage_records = []
    for body in bodies:
        component = body["component"]
        body_regions = regions_by_body[body["body_id"]]
        first_region = (body_regions[0]["region_index"] if body_regions
                        else len(regions))
        weighted_area = sum(row["weighted_area"] for row in body_regions)
        valid_mask_samples = len(body_regions) * CONTROL_SIDE * CONTROL_SIDE
        shoreline = sum(
            _shoreline_length_cm(region, blocks_by_word) for region in body_regions
        )
        seed = struct.pack("<iiQ", component.seed[0], component.seed[1], 0)
        source_surface = _sha(
            b"MattekarWaterSourceSurfaceV1\0" + component.digest,
        )
        classification = body["classification"]
        authority = (classification.authority_sha256 if classification
                     else contracts_v1.ZERO_HASH)
        base_contract = _sha(
            b"MattekarWaterExactSourceBaseV1\0" + component.digest + authority,
        )
        body_records.append(contracts_v1.BODY_RECORD.pack(
            body["body_id"], component.digest, seed,
            body["class"], body["evidence"], body["route"], body["owner"], 0,
            valid_mask_samples, weighted_area, shoreline,
            component.minimum_z_cm, component.maximum_z_cm, 0,
            BAND_CENTIMETERS, source_surface, base_contract,
            first_region, len(body_regions),
        ))
        coverage_records.append(contracts_v1.COVERAGE_RECORD.pack(
            body["body_id"], valid_mask_samples, 0,
            weighted_area, shoreline, len(body_regions),
            0, 0, 0,
        ))
    return body_records, coverage_records


def _seam_adjacency(
    regions: Sequence[dict[str, Any]],
    region_by_key: Mapping[tuple[bytes, int, int], dict[str, Any]],
) -> tuple[list[bytes], int, int, int]:
    """Verify shared source seams between same-body neighbor regions; emit ACWB adjacency rows.

    Returns (adjacency rows, verified shared vertices, unmatched source edge vertices,
    separated neighbor regions).
    """
    adjacency = []
    verified_seam_vertex_count = 0
    unmatched_source_edge_vertex_count = 0
    separated_neighbor_region_count = 0
    for region in regions:
        for dx, dy, direction in ((1, 0, contracts_v1.CardinalDirection.EAST),
                                  (0, 1, contracts_v1.CardinalDirection.NORTH)):
            neighbor = region_by_key.get((
                region["body"]["body_id"], region["block"].block_x + dx,
                region["block"].block_y + dy,
            ))
            if neighbor is None:
                continue
            edge_a = "right" if dx else "top"
            edge_b = "left" if dx else "bottom"
            values_a = {(x, y): z for x, y, z in region["edge_vertices"][edge_a]}
            values_b = {(x, y): z for x, y, z in neighbor["edge_vertices"][edge_b]}
            common = set(values_a) & set(values_b)
            if not common:
                separated_neighbor_region_count += 1
                continue
            if any(values_a[key] != values_b[key] for key in common):
                mismatches = [
                    (key, values_a[key], values_b[key]) for key in sorted(common)
                    if values_a[key] != values_b[key]
                ]
                _fail(
                    f"adjacent dedicated regions 0x{region['block'].word:04x}/"
                    f"0x{neighbor['block'].word:04x} disagree on their shared source seam; "
                    f"common={len(common)} mismatch={mismatches[:2]}"
                )
            verified_seam_vertex_count += len(common)
            unmatched_source_edge_vertex_count += len(set(values_a) ^ set(values_b))
            region_a = region["region_id"]
            region_b = neighbor["region_id"]
            if region_a > region_b:
                region_a, region_b = region_b, region_a
                direction = {
                    contracts_v1.CardinalDirection.EAST: contracts_v1.CardinalDirection.WEST,
                    contracts_v1.CardinalDirection.NORTH: contracts_v1.CardinalDirection.SOUTH,
                }[direction]
            row = contracts_v1.ADJACENCY_RECORD.pack(
                region_a, region_b,
                contracts_v1.SeamOutcome.SEAM_TO_DEDICATED, direction,
                0, 0, _sha(region_a + region_b),
            )
            adjacency.append(((region_a, region_b), row))
    adjacency.sort(key=lambda item: item[0])
    adjacency = [row for _, row in adjacency]
    return (adjacency, verified_seam_vertex_count, unmatched_source_edge_vertex_count,
            separated_neighbor_region_count)


def _local_artifacts(
    identities: contracts_v1.Identities,
    body_records: Sequence[bytes],
    coverage_records: Sequence[bytes],
    adjacency: Sequence[bytes],
    streams: _TileStreams,
) -> dict[str, bytes]:
    return {
        "ACWB": contracts_v1.build_artifact("ACWB", identities, (
            contracts_v1.Section(1, b"".join(body_records), len(body_records), contracts_v1.BODY_RECORD.size),
            contracts_v1.Section(2, b"".join(streams.region_records), len(streams.region_records), contracts_v1.REGION_RECORD.size),
            contracts_v1.Section(3, b"".join(streams.tile_records), len(streams.tile_records), contracts_v1.TILE_INDEX_RECORD.size),
            contracts_v1.Section(4, b"".join(adjacency), len(adjacency), contracts_v1.ADJACENCY_RECORD.size),
            contracts_v1.Section(5, b"".join(coverage_records), len(coverage_records), contracts_v1.COVERAGE_RECORD.size),
        )),
        "ACWT": contracts_v1.build_artifact("ACWT", identities, (
            contracts_v1.Section(1, b"".join(streams.tile_metas), len(streams.tile_metas), contracts_v1.TILE_META_RECORD.size),
            contracts_v1.Section(2, b"".join(streams.vertices), len(streams.vertices), contracts_v1.VERTEX_RECORD.size),
            contracts_v1.Section(3, b"".join(streams.triangles), len(streams.triangles), contracts_v1.TRIANGLE_RECORD.size),
            contracts_v1.Section(4, b"".join(streams.seams), len(streams.seams), contracts_v1.SEAM_RECORD.size),
            contracts_v1.Section(5, b"", 0, contracts_v1.FLOW_RECORD.size),
        )),
        "ACWM": contracts_v1.build_artifact("ACWM", identities, (
            contracts_v1.Section(1, b"".join(streams.mask_metas), len(streams.mask_metas), contracts_v1.MASK_META_RECORD.size),
            contracts_v1.Section(2, streams.mask_samples, streams.mask_sample_count, contracts_v1.MASK_SAMPLE_RECORD.size),
        )),
    }


def _class_coverage_report(
    bodies: Sequence[dict[str, Any]],
    regions_by_body: Mapping[bytes, Sequence[dict[str, Any]]],
    ceded_landblocks: Mapping[int, int],
    ceded_samples: Mapping[int, int],
) -> tuple[dict[str, dict[str, Any]], dict[str, Any]]:
    # ADR 0031 P4C accept-or-defer denominator: a static per-class policy declaration (all eight
    # classes) plus this run's observed counts. Source-side presence (source_sample_count, from the
    # component samples) is reported separately from the managed-region metrics, so a deferred body
    # with zero regions is not misreported as having zero source presence.
    class_disposition = {}
    for body_class in contracts_v1.BodyClass:
        disposition, reason = contracts_v1.class_disposition(body_class)
        class_disposition[body_class.name] = {
            "disposition": disposition,
            "reason": reason,
            "body_count": 0,
            "region_count": 0,
            "managed_weighted_area_cm2": 0,
            "source_sample_count": 0,
        }
    # ADR 0031 P5A zero-region fallback (f5, offline-report scope): an eligible body left with zero
    # emitted regions after winner-takes resolution (it lost every landblock it touched) is reported
    # as EXISTING_OWNER_UNSUPPORTED fallback -- nonzero source presence, zero dedicated coverage --
    # not as dedicated coverage of its nominal class. A deferred (UNKNOWN) body stays on its class
    # row with its source presence, as before, so the deferred denominator is unchanged.
    coverage_fallback = {
        "existing_owner_unsupported_body_count": 0,
        "existing_owner_unsupported_source_sample_count": 0,
        "ceded_landblock_count": 0,
        "ceded_sample_count": 0,
    }
    per_body_ceded = []
    for body in bodies:
        body_regions = regions_by_body[body["body_id"]]
        ordinal = body["component"].ordinal
        source_sample_count = len(body["component"].samples)
        is_eligible = contracts_v1.is_dedicated_eligible(body["class"])
        if is_eligible and not body_regions:
            coverage_fallback["existing_owner_unsupported_body_count"] += 1
            coverage_fallback["existing_owner_unsupported_source_sample_count"] += (
                source_sample_count
            )
        else:
            entry = class_disposition[contracts_v1.BodyClass(body["class"]).name]
            entry["body_count"] += 1
            entry["region_count"] += len(body_regions)
            entry["managed_weighted_area_cm2"] += sum(
                row["weighted_area"] for row in body_regions)
            entry["source_sample_count"] += source_sample_count
        coverage_fallback["ceded_landblock_count"] += ceded_landblocks[ordinal]
        coverage_fallback["ceded_sample_count"] += ceded_samples[ordinal]
        if ceded_landblocks[ordinal] or ceded_samples[ordinal]:
            per_body_ceded.append({
                "body_id": body["body_id"].hex(),
                "ordinal": ordinal,
                "ceded_landblock_count": ceded_landblocks[ordinal],
                "ceded_sample_count": ceded_samples[ordinal],
            })
    per_body_ceded.sort(key=lambda row: row["ordinal"])
    coverage_fallback["per_body_ceded"] = per_body_ceded
    return class_disposition, coverage_fallback


def build_production(
    source: SourceDocument,
    classifications: Sequence[Classification],
    source_identity: bytes,
    base_registry_bytes: bytes,
    override_document_hash: bytes,
) -> tuple[dict[str, bytes], dict[str, Any]]:
    samples = collect_vertices(source.blocks)
    components = build_components(samples)
    by_ordinal = {row.component.ordinal: row for row in classifications}
    # ADR 0031 P4C: only dedicated-eligible classes take a dedicated route and stage regions.
    # Classifications are structurally eligible-only (the ACWR validator rejects deferred override
    # targets), so this filter is defense-in-depth: a deferred class produces zero regions.
    eligible = {
        ordinal for ordinal, row in by_ordinal.items()
        if contracts_v1.is_dedicated_eligible(row.body_class)
    }
    assignments = _component_assignments(source.blocks, components)
    blocks_by_word = {block.word: block for block in source.blocks}
    registry_bytes = _production_registry(
        base_registry_bytes, classifications, override_document_hash,
    )
    identities = _artifact_identities(source_identity, registry_bytes)

    bodies = _resolve_bodies(components, by_ordinal, identities)
    body_by_ordinal = {body["component"].ordinal: body for body in bodies}
    regions, ceded_landblocks, ceded_samples = _resolve_regions(
        source.blocks, bodies, body_by_ordinal, eligible, assignments, identities,
    )
    region_by_key = {
        (row["body"]["body_id"], row["block"].block_x, row["block"].block_y): row
        for row in regions
    }

    streams = _TileStreams()
    samples = _all_region_samples(regions, blocks_by_word, assignments, region_by_key)
    if len(samples) != len(regions):
        _fail("water region sample count does not match the regions")
    for index, region in enumerate(regions):
        _emit_region(region, samples[index], streams)
        # The stream now holds these rows; keep one whole-world copy, not two (it is ~280 MB).
        samples[index] = None
    del samples

    regions_by_body = {body["body_id"]: [] for body in bodies}
    for region in regions:
        regions_by_body[region["body"]["body_id"]].append(region)
    body_records, coverage_records = _body_records(
        bodies, regions, regions_by_body, blocks_by_word,
    )
    (adjacency, verified_seam_vertex_count, unmatched_source_edge_vertex_count,
     separated_neighbor_region_count) = _seam_adjacency(regions, region_by_key)

    local_blobs = _local_artifacts(
        identities, body_records, coverage_records, adjacency, streams,
    )
    # Drop the (whole-world: ~280 MB) mask-sample buffer before validation re-parses the blobs.
    streams.mask_samples = bytearray()
    gc.collect()
    blobs = {"ACWR": registry_bytes, **local_blobs}
    contracts_v1.validate_contract_semantics(blobs)
    offline_boundary = validate_offline_static_boundary(blobs)
    class_disposition, coverage_fallback = _class_coverage_report(
        bodies, regions_by_body, ceded_landblocks, ceded_samples,
    )
    report = {
        "class_disposition": class_disposition,
        "artifact_bytes": {name: len(data) for name, data in sorted(blobs.items())},
        "artifact_sha256": {name: _sha(data).hex() for name, data in sorted(blobs.items())},
        "body_count": len(bodies),
        "classified_body_count": len(classifications),
        "classifier_config_sha256": contracts_v1.P5_CLASSIFIER_CONFIG_SHA256.hex(),
        "classifier_override_document_sha256": override_document_hash.hex(),
        "coverage_fallback": coverage_fallback,
        "component_count": len(components),
        "component_records": [
            {
                "body_id": body_by_ordinal[component.ordinal]["body_id"].hex(),
                "component_sha256": component.digest.hex(),
                "ordinal": component.ordinal,
                "samples": [[x, y] for x, y in component.samples],
            }
            for component in components
        ],
        "flow_vector_count": 0,
        "maximum_mask_samples_per_region": CONTROL_SIDE * CONTROL_SIDE,
        "maximum_triangles_per_tile": max(streams.tile_triangle_counts, default=0),
        "maximum_vertices_per_tile": max(streams.tile_vertex_counts, default=0),
        "mask_sample_count": streams.mask_sample_count,
        "production_status": "accepted-p1-offline-reconstruction",
        "regeneration_baseline": {
            "added_count": len(components),
            "merge_count": 0,
            "previous": "none-first-production-generation",
            "removed_count": 0,
            "split_count": 0,
            "unchanged_count": 0,
        },
        "region_count": len(regions),
        "seam_verification": {
            "adjacency_count": len(adjacency),
            "separated_neighbor_region_count": separated_neighbor_region_count,
            "unmatched_exact_source_edge_vertex_count": unmatched_source_edge_vertex_count,
            "verified_shared_vertex_count": verified_seam_vertex_count,
        },
        "source_identity_sha256": source_identity.hex(),
        "source_landblock_count": len(source.blocks),
        "source_stream_sha256": source.file_sha256.hex(),
        # ADR 0031 P5A (f10): per-body classifier/override evidence replaces the retired three
        # proof-role section. Each classified body records its resolved class, whether the class
        # came from the geometric classifier ("auto") or a reviewed override ("override"), the
        # recorded reason, and the evidence hashes (zero for auto, nonzero for reviewed overrides).
        "classification_evidence": [
            {
                "body_class": classification.body_class.name,
                "component_ordinal": classification.component.ordinal,
                "evidence_source": classification.evidence_source,
                "maximum_base_error_cm": 0,
                "reason": classification.reason,
                "route": "dedicated-no-displacement-source-surface",
                "authority_sha256": classification.authority_sha256.hex(),
                "reason_sha256": classification.reason_sha256.hex(),
                "review_sha256": classification.review_sha256.hex(),
            }
            for classification in classifications
        ],
        "offline_static_boundary_proof": offline_boundary,
        "tile_count": len(streams.tile_metas),
        "triangle_count": len(streams.triangles),
        "vertex_count": len(streams.vertices),
        "weighted_area_cm2": streams.total_weighted_area,
        "unsupported_body_count": len(components) - len(classifications),
    }
    return blobs, report


def _component_records_to_components(records: Sequence[Mapping[str, Any]]) -> tuple[Component, ...]:
    components = []
    for record in records:
        try:
            samples = tuple((int(row[0]), int(row[1])) for row in record["samples"])
            digest = bytes.fromhex(str(record["component_sha256"]))
            ordinal = int(record["ordinal"])
        except (KeyError, TypeError, ValueError, IndexError) as exc:
            raise ReconstructionError(f"previous component record is invalid: {exc}") from exc
        if samples != tuple(sorted(set(samples))) or len(digest) != 32:
            _fail("previous component record is noncanonical")
        components.append(Component(
            ordinal, samples, min(samples), digest,
            min(x for x, _ in samples), max(x for x, _ in samples),
            min(y for _, y in samples), max(y for _, y in samples),
            0, 0, 0,
        ))
    components.sort(key=lambda row: row.ordinal)
    if [row.ordinal for row in components] != list(range(len(components))):
        _fail("previous component ordinals are not complete and canonical")
    return tuple(components)


def apply_previous_generation(
    production: dict[str, Any], previous: Mapping[str, Any] | None,
    allow_incompatible_previous: bool = False,
) -> None:
    current_components = _component_records_to_components(production["component_records"])
    artifact_identity = _sha(_canonical(production["artifact_sha256"])).hex()
    current_history = {
        "artifact_identity_sha256": artifact_identity,
        "component_count": len(current_components),
        "mappings": [
            {
                "body_id": row["body_id"],
                "component_sha256": row["component_sha256"],
            }
            for row in production["component_records"]
        ],
    }
    if previous is None:
        production["regeneration_report"] = {
            "added_count": len(current_components),
            "merge_count": 0,
            "previous": "none-first-production-generation",
            "removed_count": 0,
            "split_count": 0,
            "unchanged_count": 0,
        }
        history = [current_history]
    else:
        try:
            previous_production = previous["production"]
            claimed_identity = str(previous["report_identity_sha256"])
            identity_payload = {
                key: value for key, value in previous.items()
                if key != "report_identity_sha256"
            }
            if _sha(_canonical(identity_payload)).hex() != claimed_identity:
                if allow_incompatible_previous:
                    apply_previous_generation(production, None)
                    production["regeneration_report"]["previous"] = (
                        "ignored-invalid-previous-report"
                    )
                    return
                _fail("previous production report identity does not reproduce")
            # ADR 0031 P5A (f11): the P5 threshold config is bound into the production classifier
            # identity (f8), so a threshold-only change (same source, same override doc) re-keys
            # every artifact. Include the classifier-config hash in the compatibility predicate so
            # such a change is treated as incompatible (fresh generation), not diffed against a stale
            # same-classifier report. Missing on both sides (older reports) stays compatible.
            if (previous_production["source_identity_sha256"] !=
                    production["source_identity_sha256"] or
                    previous_production["classifier_override_document_sha256"] !=
                    production["classifier_override_document_sha256"] or
                    previous_production.get("classifier_config_sha256") !=
                    production.get("classifier_config_sha256")):
                if allow_incompatible_previous:
                    apply_previous_generation(production, None)
                    production["regeneration_report"]["previous"] = (
                        "ignored-incompatible-source-or-classifier"
                    )
                    return
                _fail("previous production report belongs to a different source or classifier")
            previous_components = _component_records_to_components(
                previous_production["component_records"],
            )
            history = list(previous_production.get("identity_history", []))
        except (KeyError, TypeError) as exc:
            if allow_incompatible_previous:
                apply_previous_generation(production, None)
                production["regeneration_report"]["previous"] = (
                    "ignored-invalid-previous-report"
                )
                return
            raise ReconstructionError(f"previous production report is invalid: {exc}") from exc
        production["regeneration_report"] = regeneration_diff(
            previous_components, current_components,
        )
        production["regeneration_report"]["previous_report_identity_sha256"] = claimed_identity
        history.append(current_history)
    history = history[-contracts_v1.IDENTITY_HISTORY_GENERATIONS:]
    if sum(len(row.get("mappings", [])) for row in history) > contracts_v1.MAX_IDENTITY_HISTORY_ENTRIES:
        _fail("bounded component identity history exceeds its 65,536-entry cap")
    production["identity_history"] = history
    production.pop("regeneration_baseline", None)


def write_output(
    source_path: Path, output: Path, root: Path = ROOT,
    previous_report: Path | None = None,
    allow_incompatible_previous: bool = False,
) -> dict[str, Any]:
    source = read_source(source_path)
    binding = validate_source_binding(source, root)
    samples = collect_vertices(source.blocks)
    components = build_components(samples)
    if binding["inventory"] is None:
        classifications = classify_world(components)
        override_document_hash = contracts_v1.ZERO_HASH
    else:
        validate_component_census(components, binding["inventory"])
        classifications, override_document_hash = load_classifications(
            components, binding["source_identity"], root / OVERRIDES_PATH,
        )
    registry_path = root / CONTRACT_PATH / "water_surface_registry.acwr"
    registry = registry_path.read_bytes()
    blobs, production = build_production(
        source, classifications, binding["source_identity"], registry,
        override_document_hash,
    )
    previous = None
    if previous_report is not None:
        try:
            previous = json.loads(_read_limited(previous_report, 4 * 1024 * 1024))
        except (OSError, ValueError, TypeError) as exc:
            if not allow_incompatible_previous:
                raise ReconstructionError(
                    f"cannot parse previous production report: {exc}"
                ) from exc
    apply_previous_generation(
        production, previous,
        allow_incompatible_previous=allow_incompatible_previous,
    )
    output.mkdir(parents=True, exist_ok=True)
    paths = {
        "ACWR": "water_surface_registry.acwr",
        "ACWB": "water_index.acwb",
        "ACWT": "water_tiles.acwt",
        "ACWM": "water_masks.acwm",
    }
    for name, data in blobs.items():
        _write_atomic(output / paths[name], data)
    report = {
        "artifacts": {
            name: {"bytes": len(data), "path": paths[name], "sha256": _sha(data).hex()}
            for name, data in sorted(blobs.items())
        },
        "classifier_overrides_sha256": (
            _sha((root / OVERRIDES_PATH).read_bytes()).hex() if binding["inventory"] is not None else None),
        "production": production,
        "schema": SCHEMA,
        "source_path": source_path.name,
    }
    report["report_identity_sha256"] = _sha(_canonical(report)).hex()
    _write_atomic(output / "reconstruction_report_v1.json", _pretty(report))
    return report


def _main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--previous-report", type=Path)
    parser.add_argument("--allow-incompatible-previous", action="store_true")
    args = parser.parse_args()
    report = write_output(
        args.source, args.output, previous_report=args.previous_report,
        allow_incompatible_previous=args.allow_incompatible_previous,
    )
    production = {
        key: value for key, value in report["production"].items()
        if key not in ("component_records", "identity_history")
    }
    print(json.dumps({
        "report_identity_sha256": report["report_identity_sha256"],
        "production": production,
    }, sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
