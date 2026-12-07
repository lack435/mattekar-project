"""ADR 0030 P0-B biome contracts_v1 canonical proof-fixture builders.

Deterministic synthesis of the ACBR/ACBO/ACBX/ACBD artifacts that give later
native/C# producers byte-exact vectors.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome._contracts_layout import *  # noqa: F401,F403
from tools.biome._contracts_codec import *  # noqa: F401,F403
from tools.biome._contracts_codec import (
    _config_hash,
    _domain_hash,
    _key_table,
    _neighbor_landblocks,
    _pack,
    _placement_key,
    _placement_preimage,
    _placement_sort_key,
    _q16_16,
    _quality_rank,
    _sha,
    _turn_i16,
    _zone_id,
)


def _fixture_artifacts(
    source: bytes, source_input: bytes, classifier: bytes, recipe: bytes, producer: bytes,
    reverse_input: bool = False,
) -> tuple[dict[str, bytes], dict[str, Any]]:
    registry_config = _config_hash("MattekarBiomeClearanceRegistryV1", {
        "revision": 1,
        "unknown_disposition": "broad-keepout-omit-meso",
        "classes": [
            "door", "gate", "portal-arrival", "lifestone", "transition",
            "use-select", "landmark", "bridge-building",
        ],
    })
    acbr_keys = ["semantic/unknown", "setup/0x02000001/door"]
    key_payload, key_indices = _key_table(reversed(acbr_keys) if reverse_input else acbr_keys)
    primitive_specs = [
        (0, PrimitiveShape.CIRCLE, 0, 0, 0, 0, -100, 300, 400, 0),
        (1, PrimitiveShape.CAPSULE, -75, 0, 75, 0, -100, 300, 200, 0),
    ]
    primitive_rows = []
    for spec in primitive_specs:
        digest = _sha(struct.pack("<IIiiiiiiII", *spec))
        primitive_rows.append((*spec, digest))
    entry_specs = [
        (key_indices["semantic/unknown"], _sha(b"semantic/unknown"),
         Disposition.UNKNOWN, 0, -100, 300, 400, 0, 1, 1, 1),
        (key_indices["setup/0x02000001/door"], _sha(b"setup/0x02000001/door"),
         Disposition.EXACT, 0x21, -100, 300, 200, 1, 1, 1, 1),
    ]
    entry_rows = []
    for spec in sorted(entry_specs, key=lambda row: row[0]):
        entry_rows.append((*spec, _sha(struct.pack("<I32sIIiiIIIII", *spec))))
    acbr_identities = Identities(
        source, source_input, registry_config, ZERO_HASH, ZERO_HASH,
        ZERO_HASH, classifier, recipe, producer,
    )
    acbr = build_artifact("ACBR", acbr_identities, [
        Section(1, key_payload, len(acbr_keys), 0),
        Section(2, _pack(entry_rows, CLEARANCE_ENTRY), len(entry_rows), CLEARANCE_ENTRY.size),
        Section(3, _pack(primitive_rows, CLEARANCE_PRIMITIVE), len(primitive_rows), CLEARANCE_PRIMITIVE.size),
        Section(4, b"", 0, PRIMITIVE_POINT.size),
    ])

    mesh_catalog_hash = _domain_hash(
        "MattekarBiomeBoundsSourceCatalogV1",
        bytes.fromhex(STATIC_PLACEMENT_IDENTITY),
    )
    mesh_a = _sha(b"fixture-door-mesh")
    mesh_b = _sha(b"fixture-unknown-mesh")
    # center xyz, endpoints ax/ay/bx/by, min/max z, radius, shape
    acbo_records = [
        ("setup/0x02000001", (0, 0, 100, -50, 0, 50, 0, -100, 300, 75,
                              BoundShape.CAPSULE), mesh_a, 1, 1),
        ("setup/unknown", (0, 0, 100, 0, 0, 0, 0, -100, 300, 400,
                           BoundShape.CIRCLE), mesh_b, 1, 1),
    ]
    acbo = build_acbo(source, mesh_catalog_hash, acbo_records, 1)

    registry_hash = _sha(acbr)
    bounds_hash = _sha(acbo)
    water_hash = bytes.fromhex(ACWM_IDENTITY)
    acbx_identities = Identities(
        source, source_input, registry_hash, bounds_hash, water_hash,
        ZERO_HASH, classifier, recipe, producer,
    )
    acbx_keys = ["profile/temperate"]
    acbx_key_payload, acbx_key_indices = _key_table(acbx_keys)
    complete_lb = 0x0F5A
    failed_lb = 0x0F5B
    edge_lb = 0x0000
    cells = [
        [complete_lb, 0, 0, 0, 0, 0, 1],
        [complete_lb, 1, 0, 0, 0, 0, 0],
        [complete_lb, 0, 1, 0, 1 << MaskClass.ROAD, 0, 0],
        [complete_lb, 1, 1, 0, 1 << MaskClass.WATER, 255, 0],
        [complete_lb, 2, 1, 0, 1 << MaskClass.BANK, 128, 0],
    ]
    cell_payload = _pack(cells, EXCLUSION_CELL)
    zone_id = _zone_id(
        source,
        classifier,
        complete_lb,
        b"profile/temperate",
        FIXTURE_PROFILE_REVISION,
        cells,
    )
    zones = [[
        complete_lb, zone_id, acbx_key_indices["profile/temperate"],
        FIXTURE_PROFILE_REVISION, _sha(cell_payload), 0, len(cells),
        BlockStatus.COMPLETE, 0,
    ]]
    masks = []
    for mask_class, cell_index in (
        (MaskClass.ROAD, 2),
        (MaskClass.WATER, 3),
        (MaskClass.BANK, 4),
    ):
        source_digest = (
            water_hash
            if mask_class in (MaskClass.WATER, MaskClass.BANK)
            else source
        )
        mask_cell_payload = EXCLUSION_CELL.pack(*cells[cell_index])
        masks.append([
            complete_lb, mask_class, Disposition.EXACT, source_digest,
            cell_index, 1, _sha(mask_cell_payload),
        ])
    zone_payload = _pack(zones, EXCLUSION_ZONE)
    mask_payload = _pack(masks, EXCLUSION_MASK)
    blocks = [
        [edge_lb, BlockStatus.DELIBERATELY_SPARSE,
         _domain_hash("MattekarBiomeExclusionBlockV1", source, struct.pack("<I", edge_lb)),
         0, 0, 0, 0, _sha(b"")],
        [complete_lb, BlockStatus.COMPLETE,
         _domain_hash("MattekarBiomeExclusionBlockV1", source, struct.pack("<I", complete_lb)),
         0, 1, 0, len(masks), _sha(zone_payload + mask_payload)],
        [failed_lb, BlockStatus.EXCLUSION_INCOMPLETE,
         _domain_hash("MattekarBiomeExclusionBlockV1", source, struct.pack("<I", failed_lb)),
         1, 0, len(masks), 0, _sha(b"")],
    ]
    neighbors = []
    for center in (edge_lb, complete_lb, failed_lb):
        for ordinal, neighbor in enumerate(_neighbor_landblocks(center)):
            status = (
                NeighborStatus.WORLD_BOUNDARY
                if neighbor == WORLD_BOUNDARY_LANDBLOCK
                else (
                    NeighborStatus.MISSING
                    if center == failed_lb and ordinal == 0
                    else NeighborStatus.PRESENT
                )
            )
            neighbors.append([
                center, neighbor, status,
                _domain_hash(
                    "MattekarBiomeNeighborV1", source,
                    struct.pack("<III", center, neighbor, status),
                ),
            ])
    acbx = build_artifact("ACBX", acbx_identities, [
        Section(1, _pack(blocks, EXCLUSION_BLOCK), len(blocks), EXCLUSION_BLOCK.size),
        Section(2, zone_payload, len(zones), EXCLUSION_ZONE.size),
        Section(3, mask_payload, len(masks), EXCLUSION_MASK.size),
        Section(4, cell_payload, len(cells), EXCLUSION_CELL.size),
        Section(5, _pack(neighbors, EXCLUSION_NEIGHBOR), len(neighbors), EXCLUSION_NEIGHBOR.size),
        Section(6, acbx_key_payload, len(acbx_keys), 0),
    ])

    dressing_keys = ["profile/temperate", "species/fern-clump", "species/grass-blade"]
    dressing_key_payload, dressing_key_indices = _key_table(dressing_keys)
    placement_specs = [
        (Layer.MICRO, 0, 0, 0, 1, "species/grass-blade", 1200, 1600, 2800,
         0.9, 0.1, 0.0, 0.0, ResponseClass.MICRO_AGGREGATE, 1),
        (Layer.MESO, 1, 0, 0, 2, "species/fern-clump", 3200, 1800, 2800,
         1.1, -0.2, 0.0, 0.0, ResponseClass.MESO_PLACEMENT, 0),
    ]
    placement_rows = []
    for (
        layer, candidate_x, candidate_y, stratum, salt, species_key,
        x_cm, y_cm, z_cm, scale_value, yaw_turn, pitch_turn, roll_turn,
        response, flags,
    ) in placement_specs:
        profile_key = "profile/temperate"
        scale = _q16_16(scale_value)
        yaw = _turn_i16(yaw_turn)
        pitch = _turn_i16(pitch_turn)
        roll = _turn_i16(roll_turn)
        preimage = _placement_preimage(
            source, zone_id, complete_lb, layer, candidate_x, candidate_y, stratum,
            salt, profile_key.encode("ascii"), species_key.encode("ascii"),
            x_cm, y_cm, z_cm, scale, yaw, pitch, roll, 1, 1, 1, 1, 1,
        )
        key = _placement_key(preimage)
        placement_rows.append([
            source, zone_id, complete_lb, layer, candidate_x, candidate_y,
            stratum, 0, salt, dressing_key_indices[profile_key],
            dressing_key_indices[species_key], x_cm, y_cm, z_cm, scale,
            yaw, pitch, roll, 0, 1, 1, 1, 1, 1, key, _quality_rank(key),
            response, flags,
        ])
    placement_rows.sort(
        key=lambda row: _placement_sort_key(
            row, [key.encode("ascii") for key in dressing_keys]
        )
    )
    placement_payload = _pack(placement_rows, PLACEMENT_RECORD)
    dressing_blocks = [
        [complete_lb, BlockStatus.COMPLETE,
         _domain_hash("MattekarBiomeDressingBlockV1", source, struct.pack("<I", complete_lb)),
         0, len(placement_rows), 0, 0, _sha(placement_payload)],
        [failed_lb, BlockStatus.FAILED_EMPTY,
         _domain_hash("MattekarBiomeDressingBlockV1", source, struct.pack("<I", failed_lb)),
         len(placement_rows), 0, 1, 0, _sha(b"")],
    ]
    coverage = [
        [complete_lb, 5, 3, 1, 1, 0, 0, 0],
        [failed_lb, 0, 0, 0, 0, 0, 1, 0],
    ]
    acbd_identities = Identities(
        source, source_input, registry_hash, bounds_hash, water_hash,
        _sha(acbx), classifier, recipe, producer,
    )
    acbd = build_artifact("ACBD", acbd_identities, [
        Section(1, _pack(dressing_blocks, DRESSING_BLOCK), len(dressing_blocks), DRESSING_BLOCK.size),
        Section(2, placement_payload, len(placement_rows), PLACEMENT_RECORD.size),
        Section(3, dressing_key_payload, len(dressing_keys), 0),
        Section(4, _pack(coverage, COVERAGE_RECORD), len(coverage), COVERAGE_RECORD.size),
    ])
    return {"ACBR": acbr, "ACBO": acbo, "ACBX": acbx, "ACBD": acbd}, {
        "complete_landblock": f"0x{complete_lb:04X}",
        "edge_world_boundary_landblock": f"0x{edge_lb:04X}",
        "failed_empty_landblock": f"0x{failed_lb:04X}",
        "zone_id_sha256": zone_id.hex(),
    }
