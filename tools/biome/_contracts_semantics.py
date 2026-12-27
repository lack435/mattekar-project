"""ADR 0030 P0-B biome contracts_v1 semantic validation.

The standalone ACBR clearance validator and the full four-artifact
(ACBR/ACBO/ACBX/ACBD) cross-closure check, including the town-scope gate.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path
from typing import Mapping

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome._contracts_layout import *  # noqa: F401,F403
from tools.biome._contracts_codec import *  # noqa: F401,F403
from tools.biome._contracts_codec import (
    _domain_hash,
    _fail,
    _neighbor_landblocks,
    _parse_key_table,
    _placement_key,
    _placement_preimage,
    _placement_sort_key,
    _quality_rank,
    _records,
    _sha,
    _strict_convex_ccw,
    _zone_id,
)


def _validate_clearance_artifact(acbr: ParsedArtifact) -> dict[str, int]:
    key_section = next(section for section in acbr.sections if section.kind == 1)
    keys = _parse_key_table(key_section.payload, key_section.count)
    entries = _records(acbr, 2, CLEARANCE_ENTRY)
    primitives = _records(acbr, 3, CLEARANCE_PRIMITIVE)
    points = _records(acbr, 4, PRIMITIVE_POINT)
    points_by_primitive: dict[int, list[list[Any]]] = {}
    for point in points:
        points_by_primitive.setdefault(point[0], []).append(point)
    referenced_keys: set[int] = set()
    primitive_cursor = 0
    for index, entry in enumerate(entries):
        key_index = entry[0]
        if key_index >= len(keys) or key_index in referenced_keys:
            _fail("ACBR key references are not one-to-one")
        referenced_keys.add(key_index)
        if entry[1] != _sha(keys[key_index]):
            _fail("ACBR key digest mismatch")
        if entry[2] not in (Disposition.UNKNOWN, Disposition.EXACT):
            _fail("ACBR disposition is invalid")
        if entry[4] > entry[5] or entry[6] <= 0:
            _fail("ACBR vertical/clearance bounds are invalid")
        if entry[7] != primitive_cursor or entry[8] <= 0:
            _fail("ACBR primitive spans are not contiguous")
        primitive_cursor += entry[8]
        digest_basis = struct.pack("<I32sIIiiIIIII", *entry[:-1])
        if entry[-1] != _sha(digest_basis):
            _fail("ACBR entry digest mismatch")
        for primitive in primitives[entry[7]:entry[7] + entry[8]]:
            if primitive[0] != index:
                _fail("ACBR primitive owner mismatch")
    if primitive_cursor != len(primitives) or referenced_keys != set(range(len(keys))):
        _fail("ACBR spans or keys are incomplete")
    point_cursor = 0
    for index, primitive in enumerate(primitives):
        try:
            shape = PrimitiveShape(primitive[1])
        except ValueError:
            _fail("ACBR primitive shape is invalid")
        if primitive[6] > primitive[7] or primitive[8] <= 0:
            _fail("ACBR primitive bounds are invalid")
        if shape != PrimitiveShape.CONVEX_POLYGON and primitive[9] != 0:
            _fail("ACBR non-polygon primitive declares convex points")
        expected_points = primitive[9] if shape == PrimitiveShape.CONVEX_POLYGON else 0
        owned = points_by_primitive.get(index, [])
        if (
            len(owned) != expected_points
            or [point[1] for point in owned] != list(range(expected_points))
        ):
            _fail("ACBR convex-point ownership is invalid")
        coordinates = [(point[2], point[3]) for point in owned]
        if shape == PrimitiveShape.CIRCLE and primitive[2:4] != primitive[4:6]:
            _fail("ACBR circle center encoding is invalid")
        if shape == PrimitiveShape.CAPSULE and primitive[2:4] == primitive[4:6]:
            _fail("ACBR capsule endpoints are degenerate")
        if shape == PrimitiveShape.CONVEX_POLYGON and (
            any(primitive[field] for field in range(2, 6))
            or not _strict_convex_ccw(coordinates)
        ):
            _fail("ACBR convex polygon is invalid")
        point_cursor += len(owned)
        digest_basis = struct.pack("<IIiiiiiiII", *primitive[:-1])
        digest_basis += b"".join(PRIMITIVE_POINT.pack(*point) for point in owned)
        if primitive[-1] != _sha(digest_basis):
            _fail("ACBR primitive digest mismatch")
    if point_cursor != len(points):
        _fail("ACBR has unreferenced convex points")
    return {
        "entry_count": len(entries),
        "primitive_count": len(primitives),
        "point_count": len(points),
    }


def validate_clearance_registry(data: bytes) -> dict[str, int]:
    """Validate one standalone ACBR artifact through its consumer contract."""
    return _validate_clearance_artifact(parse_artifact(data, "ACBR"))


def _artifact_sections(blobs: Mapping[str, bytes]) -> dict[str, ParsedArtifact]:
    return {name: parse_artifact(blobs[name], name) for name in MAGICS}


def _legacy_town_scope_valid(schema: int, landblock: int, species: bytes) -> bool:
    """Read-only compatibility for pre-#9829 Local ACBD files on disk until Setup regenerates."""
    return schema == 3 and landblock == 0xA9B4 and species in (
        b"species/terrain-outcrop-a9b4", b"species/short-grass"
    )


def validate_semantics(
    blobs: Mapping[str, bytes], *, accepted_water_identity: bytes | None = None,
) -> dict[str, int]:
    if set(blobs) != {"ACBR", "ACBO", "ACBX", "ACBD"}:
        _fail("biome artifact set is incomplete")
    parsed = _artifact_sections(blobs)
    acbo_keys, acbo_rows, acbo_header = parse_acbo(blobs["ACBO"])
    acbr = parsed["ACBR"]
    acbx = parsed["ACBX"]
    acbd = parsed["ACBD"]
    if acbx.identities.source != acbd.identities.source:
        _fail("ACBX/ACBD source identities disagree")
    if acbx.identities.input != acbd.identities.input:
        _fail("ACBX/ACBD source-input identities disagree")
    if acbx.identities.registry != _sha(blobs["ACBR"]):
        _fail("ACBX does not bind exact ACBR bytes")
    if acbx.identities.bounds != _sha(blobs["ACBO"]):
        _fail("ACBX does not bind exact ACBO bytes")
    expected_water = (
        bytes.fromhex(ACWM_IDENTITY)
        if accepted_water_identity is None
        else accepted_water_identity
    )
    if len(expected_water) != 32 or expected_water == ZERO_HASH:
        _fail("requested ACWM identity must be a nonzero SHA-256 digest")
    if acbx.identities.water != expected_water:
        _fail("ACBX does not bind the accepted ACWM identity")
    if acbx.identities.exclusion != ZERO_HASH:
        _fail("ACBX cannot self-bind its final artifact hash")
    if acbd.identities.exclusion != _sha(blobs["ACBX"]):
        _fail("ACBD does not bind exact ACBX bytes")
    if acbd.identities.registry != acbx.identities.registry:
        _fail("ACBD registry identity disagrees with ACBX")
    if acbd.identities.bounds != acbx.identities.bounds:
        _fail("ACBD bounds identity disagrees with ACBX")
    if acbd.identities.water != acbx.identities.water:
        _fail("ACBD water identity disagrees with ACBX")
    if acbd.identities.classifier != acbx.identities.classifier:
        _fail("ACBD classifier identity disagrees with ACBX")
    if acbd.identities.recipe != acbx.identities.recipe:
        _fail("ACBD recipe identity disagrees with ACBX")
    if acbd.identities.producer != acbx.identities.producer:
        _fail("ACBD producer identity disagrees with ACBX")
    if (
        acbr.identities.source != acbx.identities.source
        or acbr.identities.input != acbx.identities.input
        or acbr.identities.classifier != acbx.identities.classifier
        or acbr.identities.recipe != acbx.identities.recipe
        or acbr.identities.producer != acbx.identities.producer
        or acbr.identities.bounds != ZERO_HASH
        or acbr.identities.water != ZERO_HASH
        or acbr.identities.exclusion != ZERO_HASH
    ):
        _fail("ACBR shared identities or Base dependency slots disagree")
    if acbo_header["source_sha256"] != acbx.identities.source.hex():
        _fail("ACBO source identity disagrees with ACBX")

    clearance_summary = _validate_clearance_artifact(acbr)

    acbx_key_section = next(section for section in acbx.sections if section.kind == 6)
    acbx_keys = _parse_key_table(acbx_key_section.payload, acbx_key_section.count)
    blocks = _records(acbx, 1, EXCLUSION_BLOCK)
    zones = _records(acbx, 2, EXCLUSION_ZONE)
    masks = _records(acbx, 3, EXCLUSION_MASK)
    cells = _records(acbx, 4, EXCLUSION_CELL)
    neighbors = _records(acbx, 5, EXCLUSION_NEIGHBOR)
    neighbors_by_block: dict[int, list[list[Any]]] = {}
    for neighbor in neighbors:
        neighbors_by_block.setdefault(neighbor[0], []).append(neighbor)
    if [block[0] for block in blocks] != sorted(block[0] for block in blocks):
        _fail("ACBX blocks are not sorted")
    zone_cursor = 0
    mask_cursor = 0
    for block in blocks:
        landblock, status = block[0], block[1]
        if status not in tuple(BlockStatus):
            _fail("ACBX block status is invalid")
        if block[2] != _domain_hash(
            "MattekarBiomeExclusionBlockV1", acbx.identities.source,
            struct.pack("<I", landblock),
        ):
            _fail("ACBX block identity does not reproduce")
        if block[3] != zone_cursor or block[5] != mask_cursor:
            _fail("ACBX block spans are not contiguous")
        block_zones = zones[block[3]:block[3] + block[4]]
        block_masks = masks[block[5]:block[5] + block[6]]
        if any(zone[0] != landblock for zone in block_zones):
            _fail("ACBX zone landblock mismatch")
        if any(mask[0] != landblock for mask in block_masks):
            _fail("ACBX mask landblock mismatch")
        if status == BlockStatus.EXCLUSION_INCOMPLETE and (block_zones or block_masks):
            _fail("ACBX incomplete block must fail empty")
        block_neighbors = neighbors_by_block.get(landblock, [])
        if len(block_neighbors) != 8:
            _fail("ACBX block does not carry an eight-neighbor Moore ring")
        expected_neighbors = _neighbor_landblocks(landblock)
        if [row[1] for row in block_neighbors] != expected_neighbors:
            _fail("ACBX neighbor ring ordering changed")
        missing = any(row[2] == NeighborStatus.MISSING for row in block_neighbors)
        if missing and status != BlockStatus.EXCLUSION_INCOMPLETE:
            _fail("ACBX missing neighbor does not force fail-empty state")
        for neighbor in block_neighbors:
            if neighbor[2] not in tuple(NeighborStatus):
                _fail("ACBX neighbor status is invalid")
            expected_status = (
                NeighborStatus.WORLD_BOUNDARY
                if neighbor[1] == WORLD_BOUNDARY_LANDBLOCK
                else neighbor[2]
            )
            if neighbor[2] != expected_status or (
                neighbor[2] == NeighborStatus.WORLD_BOUNDARY
                and neighbor[1] != WORLD_BOUNDARY_LANDBLOCK
            ):
                _fail("ACBX WorldBoundary neighbor encoding is invalid")
            expected_digest = _domain_hash(
                "MattekarBiomeNeighborV1", acbx.identities.source,
                struct.pack("<III", neighbor[0], neighbor[1], neighbor[2]),
            )
            if neighbor[3] != expected_digest:
                _fail("ACBX neighbor identity does not reproduce")
        zone_cursor += block[4]
        mask_cursor += block[6]
        digest_basis = b"".join(
            EXCLUSION_ZONE.pack(*row) for row in block_zones
        ) + b"".join(EXCLUSION_MASK.pack(*row) for row in block_masks)
        if block[7] != _sha(digest_basis):
            _fail("ACBX block digest mismatch")
    if zone_cursor != len(zones) or mask_cursor != len(masks):
        _fail("ACBX block spans do not cover all rows")
    if set(neighbors_by_block) != {block[0] for block in blocks}:
        _fail("ACBX has neighbor rows for an unknown block")
    cell_cursor = 0
    zone_ids: set[bytes] = set()
    for index, zone in enumerate(zones):
        if zone[2] >= len(acbx_keys):
            _fail("ACBX zone profile key is invalid")
        start, count = zone[5], zone[6]
        if start != cell_cursor or count <= 0 or start + count > len(cells):
            _fail("ACBX zone cell spans are not bounded and contiguous")
        span = cells[start:start + count]
        if not span or any(cell[0] != zone[0] or cell[3] != index for cell in span):
            _fail("ACBX zone cell span is invalid")
        if zone[7] not in tuple(BlockStatus):
            _fail("ACBX zone status is invalid")
        packed_span = b"".join(EXCLUSION_CELL.pack(*row) for row in span)
        if zone[4] != _sha(packed_span):
            _fail("ACBX zone cell digest mismatch")
        expected_zone = _zone_id(
            acbx.identities.source,
            acbx.identities.classifier,
            zone[0],
            acbx_keys[zone[2]],
            zone[3],
            span,
        )
        if zone[1] != expected_zone:
            _fail("ACBX zone identity does not reproduce")
        if zone[1] in zone_ids:
            _fail("ACBX zone identities are not unique")
        zone_ids.add(zone[1])
        cell_cursor += count
    if cell_cursor != len(cells):
        _fail("ACBX zone cell spans do not cover every cell exactly once")
    for mask in masks:
        if mask[1] not in tuple(MaskClass) or mask[2] not in (
            Disposition.UNKNOWN, Disposition.EXACT
        ):
            _fail("ACBX mask class/disposition is invalid")
        start, count = mask[4], mask[5]
        if count <= 0 or start + count > len(cells):
            _fail("ACBX mask cell span is outside the cell section")
        span = cells[start:start + count]
        if any(
            cell[0] != mask[0] or not (cell[4] & (1 << mask[1]))
            for cell in span
        ):
            _fail("ACBX mask cells do not carry the declared exclusion class")
        if mask[6] != _sha(b"".join(EXCLUSION_CELL.pack(*row) for row in span)):
            _fail("ACBX mask digest mismatch")
        if mask[1] in (MaskClass.WATER, MaskClass.BANK):
            if mask[3] != acbx.identities.water:
                _fail("ACBX water/bank mask source does not bind ACWM")
        elif mask[3] != acbx.identities.source:
            _fail("ACBX non-water mask source identity changed")
    known_exclusion_bits = sum(1 << mask_class for mask_class in MaskClass)
    mask_provenance = {
        (cell[0], cell[1], cell[2], mask[1])
        for mask in masks
        for cell in cells[mask[4]:mask[4] + mask[5]]
    }
    for cell in cells:
        if cell[4] & ~known_exclusion_bits:
            _fail("ACBX cell carries an unknown exclusion-class bit")
        for mask_class in MaskClass:
            if (
                cell[4] & (1 << mask_class)
                and (cell[0], cell[1], cell[2], mask_class) not in mask_provenance
            ):
                _fail("ACBX cell exclusion bit has no mask provenance")
    if any(cell[5] < 0 or cell[5] > 255 for cell in cells):
        _fail("ACBX water coverage is outside u8 semantics")
    cell_by_coordinate: dict[tuple[int, int, int], list[Any]] = {}
    for cell in cells:
        key = (cell[0], cell[1], cell[2])
        if key in cell_by_coordinate:
            _fail("ACBX cell coordinates are not unique within a landblock")
        cell_by_coordinate[key] = cell

    acbd_key_section = next(section for section in acbd.sections if section.kind == 3)
    acbd_keys = _parse_key_table(acbd_key_section.payload, acbd_key_section.count)
    dressing_blocks = _records(acbd, 1, DRESSING_BLOCK)
    placements = _records(acbd, 2, PLACEMENT_RECORD)
    coverage = _records(acbd, 4, COVERAGE_RECORD)
    if len(dressing_blocks) != len(coverage):
        _fail("ACBD block/coverage rows disagree")
    if [block[0] for block in dressing_blocks] != sorted(
        block[0] for block in dressing_blocks
    ):
        _fail("ACBD blocks are not sorted")
    placement_cursor = 0
    placement_keys: dict[bytes, bytes] = {}
    for block_index, (block, row) in enumerate(
        zip(dressing_blocks, coverage, strict=True)
    ):
        if block[1] not in tuple(BlockStatus):
            _fail("ACBD block status is invalid")
        if (
            block[3] != placement_cursor
            or block[5] != block_index
            or row[0] != block[0]
        ):
            _fail("ACBD block spans or coverage index are invalid")
        if block[2] != _domain_hash(
            "MattekarBiomeDressingBlockV1", acbd.identities.source,
            struct.pack("<I", block[0]),
        ):
            _fail("ACBD block identity does not reproduce")
        if block[3] + block[4] > len(placements):
            _fail("ACBD block placement span is outside the placement section")
        span = placements[block[3]:block[3] + block[4]]
        if block[1] == BlockStatus.FAILED_EMPTY and span:
            _fail("ACBD failed block must contain no placements")
        if any(item[2] != block[0] for item in span):
            _fail("ACBD placement landblock differs from its containing block")
        if sorted(span, key=lambda item: _placement_sort_key(item, acbd_keys)) != span:
            _fail("ACBD block placements are not in canonical zone/layer/species/key order")
        if block[7] != _sha(b"".join(PLACEMENT_RECORD.pack(*item) for item in span)):
            _fail("ACBD block digest mismatch")
        if (
            row[1] != row[2] + row[3] + row[4] + row[5]
            or row[3] != sum(item[3] == Layer.MICRO for item in span)
            or row[4] != sum(item[3] == Layer.MESO for item in span)
            or row[6] != (1 if block[1] == BlockStatus.FAILED_EMPTY else 0)
        ):
            _fail("ACBD coverage does not conserve placements")
        placement_cursor += block[4]
    if placement_cursor != len(placements):
        _fail("ACBD placement spans are incomplete")
    for placement in placements:
        if placement[0] != acbd.identities.source or placement[3] not in (
            Layer.MICRO, Layer.MESO
        ):
            _fail("ACBD placement source or layer is invalid")
        if placement[9] >= len(acbd_keys) or placement[10] >= len(acbd_keys):
            _fail("ACBD placement key-table index is invalid")
        tilt_limit = 7282 if acbd_keys[placement[10]].startswith(b"species/volcanic-wall-") else 4096
        if abs(placement[16]) > tilt_limit or abs(placement[17]) > tilt_limit:
            _fail("ACBD placement surface tilt is unsupported")
        if placement[1] not in zone_ids:
            _fail("ACBD placement zone is absent from bound ACBX semantics")
        flags = placement[27]
        fine_static_clearance = bool(flags & PLACEMENT_FLAG_FINE_STATIC_CLEARANCE)
        remastered_only = bool(flags & PLACEMENT_FLAG_REMASTERED_ONLY)
        if flags & ~KNOWN_PLACEMENT_FLAGS:
            _fail("ACBD placement carries unknown flags")
        if fine_static_clearance and (
            placement[3] != Layer.MICRO
            or not remastered_only
        ):
            _fail("ACBD fine-static placement flags are inconsistent")
        fine_town = bool(flags & PLACEMENT_FLAG_FINE_TOWN_CLEARANCE)
        if fine_town and (fine_static_clearance or not remastered_only
                          or placement[3] != Layer.MICRO
                          or not _legacy_town_scope_valid(placement[23], placement[2],
                                                          acbd_keys[placement[10]])):
            _fail("ACBD town clearance scope or schema is invalid")
        if remastered_only and not (fine_static_clearance or fine_town):
            _fail("ACBD Remastered-only placement lacks fine-static clearance")
        exclusion_cell = cell_by_coordinate.get(
            (placement[2], placement[4], placement[5])
        )
        if exclusion_cell is None:
            _fail("ACBD placement has no bound ACBX candidate cell")
        if zones[exclusion_cell[3]][1] != placement[1]:
            _fail("ACBD placement candidate cell belongs to a different zone")
        if exclusion_cell[4] != 0 and not (
            fine_static_clearance
            and exclusion_cell[4] == 1 << MaskClass.STATIC
            or fine_town and not exclusion_cell[4] & ~(
                (1 << MaskClass.ROAD) | (1 << MaskClass.STATIC) | (1 << MaskClass.SEMANTIC))
        ):
            _fail("ACBD placement occupies an excluded ACBX candidate cell")
        profile = acbd_keys[placement[9]]
        species = acbd_keys[placement[10]]
        preimage = _placement_preimage(
            placement[0], placement[1], *placement[2:7], placement[8], profile, species,
            *placement[11:18], *placement[19:24],
        )
        expected_key = _placement_key(preimage)
        if placement[24] != expected_key or placement[25] != _quality_rank(expected_key):
            _fail("ACBD placement identity or quality rank does not reproduce")
        prior = placement_keys.get(expected_key)
        if prior is not None and prior != preimage:
            _fail("ACBD same-key/different-preimage collision")
        placement_keys[expected_key] = preimage
        if placement[26] not in tuple(ResponseClass) or placement[7] or placement[18]:
            _fail("ACBD placement response or reserved fields are invalid")
    return {
        "acbo_record_count": len(acbo_rows),
        "acbr_entry_count": clearance_summary["entry_count"],
        "acbx_block_count": len(blocks),
        "acbx_cell_count": len(cells),
        "acbd_placement_count": len(placements),
        "micro_prototype_count": sum(row[3] == Layer.MICRO for row in placements),
        "meso_prototype_count": sum(row[3] == Layer.MESO for row in placements),
    }
