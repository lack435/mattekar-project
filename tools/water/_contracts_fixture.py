"""ADR 0031 P0-B water contracts_v1 canonical proof-fixture builders.

Deterministic synthesis of the ACWR registry and the ACWB/ACWT/ACWM artifacts
that give later native/C# producers byte-exact vectors.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.water._contracts_layout import *  # noqa: F401,F403
from tools.water._contracts_codec import *  # noqa: F401,F403
from tools.water._contracts_codec import (
    _body_id,
    _i32,
    _key_table,
    _parse_key_table,
    _region_id,
    _sha,
    _tile_id,
)
from tools.water._contracts_source import (
    _source_registry_expectations,
    _source_surface_ids,
    _source_terrain_rows,
)


def _fixture_registry(source_hash: bytes, classifier_hash: bytes,
                       recipe_hash: bytes) -> tuple[bytes, dict[str, object]]:
    terrain_rows = _source_terrain_rows()
    surface_ids = _source_surface_ids()
    source_expectations = _source_registry_expectations()
    keys = ([f"terrain/{terrain_type:02x}" for terrain_type in range(32)] +
            [f"envcell/surface/{surface_id:08x}" for surface_id in surface_ids] + [
        "fixture/envcell/lava-like",
        "fixture/envcell/magical",
        "fixture/envcell/missing-surface",
        "fixture/envcell/not-fluid",
    ])
    key_payload, key_indices = _key_table(keys)
    source_authority = bytes.fromhex(EXPECTED_SOURCE_REPORT_IDENTITY)
    project_authority = _sha(b"mattekar-water-registry-p0")
    review = _sha(b"adr-0031-p0-b-reviewed-contract-slice")
    entries = []
    all_dispositions = {name: 0 for name in (
        "Unknown", "OrdinaryWater", "SpecialFluid", "NotFluid"
    )}
    terrain_dispositions = dict(all_dispositions)
    envcell_dispositions = dict(all_dispositions)
    synthetic_dispositions = dict(all_dispositions)
    for source_row in terrain_rows:
        terrain_type = source_row["terrain_type"]
        key = f"terrain/{terrain_type:02x}"
        disposition, special, route, _ = source_expectations[key]
        if disposition == RegistryDisposition.ORDINARY_WATER:
            reason = "P0-A exact managed exterior terrain identity 0x10"
        else:
            reason = "P0-A keeps every non-0x10 terrain identity Unknown"
        disposition_name = disposition.name.title().replace("_", "")
        all_dispositions[disposition_name] += 1
        terrain_dispositions[disposition_name] += 1
        raw_key = key.encode("ascii")
        entries.append(REGISTRY_ENTRY.pack(
            key_indices[key], _sha(raw_key), KeyKind.EXTERIOR_TERRAIN,
            disposition, special, route, terrain_type,
            source_authority, _sha(reason.encode("ascii")), review,
        ))
    for surface_id in surface_ids:
        key = f"envcell/surface/{surface_id:08x}"
        disposition, special, route, _ = source_expectations[key]
        all_dispositions["Unknown"] += 1
        envcell_dispositions["Unknown"] += 1
        entries.append(REGISTRY_ENTRY.pack(
            key_indices[key], _sha(key.encode("ascii")),
            KeyKind.ENVCELL_SURFACE, disposition, special, route, surface_id,
            source_authority, _sha(
                b"inventoried EnvCell Surface remains Unknown without reviewed authority"
            ), review,
        ))
    fixture_rows = (
        ("fixture/envcell/lava-like", RegistryDisposition.UNKNOWN,
         SpecialFluid.LAVA_LIKE, "appearance is not hazard authority"),
        ("fixture/envcell/magical", RegistryDisposition.UNKNOWN,
         SpecialFluid.MAGICAL, "appearance is not fluid authority"),
        ("fixture/envcell/missing-surface", RegistryDisposition.UNKNOWN,
         SpecialFluid.NONE, "missing surface fails unknown"),
        ("fixture/envcell/not-fluid", RegistryDisposition.NOT_FLUID,
         SpecialFluid.NONE, "reviewed non-fluid negative"),
    )
    for ordinal, (key, disposition, special, reason) in enumerate(fixture_rows):
        disposition_name = disposition.name.title().replace("_", "")
        all_dispositions[disposition_name] += 1
        synthetic_dispositions[disposition_name] += 1
        entries.append(REGISTRY_ENTRY.pack(
            key_indices[key], _sha(key.encode("ascii")),
            KeyKind.SYNTHETIC_NEGATIVE, disposition, special,
            RouteCapability.EXISTING_OWNER_ONLY, ordinal,
            project_authority, _sha(reason.encode("ascii")), review,
        ))
    entries.sort(key=lambda row: REGISTRY_ENTRY.unpack(row)[0])
    scope = _sha(b"fixture/override/ambiguous-body")
    override = REGISTRY_OVERRIDE.pack(
        scope, _sha(b"ambiguous-component"), BodyClass.UNKNOWN,
        BodyClass.POND_POOL, EvidenceClass.REVIEWED_OVERRIDE, 1,
        project_authority, _sha(b"synthetic reviewed override fixture"), review,
    )
    registry_identities = Identities(
        ZERO_HASH, ZERO_HASH, classifier_hash, ZERO_HASH, recipe_hash,
    )
    artifact = build_artifact("ACWR", registry_identities, (
        Section(1, key_payload, len(keys), 0),
        Section(2, b"".join(entries), len(entries), REGISTRY_ENTRY.size),
        Section(3, override, 1, REGISTRY_OVERRIDE.size),
    ))
    parsed = parse_artifact(artifact, "ACWR")
    _parse_key_table(parsed.sections[0].payload, parsed.sections[0].count)
    return artifact, {
        "entry_count": len(entries),
        "envcell_surface_entry_count": len(surface_ids),
        "key_count": len(keys),
        "override_count": 1,
        "all_dispositions": all_dispositions,
        "envcell_surface_dispositions": envcell_dispositions,
        "synthetic_dispositions": synthetic_dispositions,
        "terrain_dispositions": terrain_dispositions,
    }


def _fixture_artifacts(source_hash: bytes, registry_hash: bytes,
                       classifier_hash: bytes, mesher_hash: bytes,
                       recipe_hash: bytes, reverse_input: bool = False
                       ) -> tuple[dict[str, bytes], dict[str, object]]:
    identities = Identities(
        source_hash, registry_hash, classifier_hash, mesher_hash, recipe_hash,
    )
    body_specs = list(enumerate([
        (BodyClass.OCEAN_COASTAL, EvidenceClass.PROFILE_AND_BOUNDARY,
         RouteCapability.DEDICATED_ELIGIBLE, CurrentOwner.TERRAIN_CLASSIC, 2),
        (BodyClass.LAKE, EvidenceClass.GEOMETRY_AND_HEIGHT,
         RouteCapability.DEDICATED_ELIGIBLE, CurrentOwner.TERRAIN_CLASSIC, 1),
        (BodyClass.RIVER_STREAM, EvidenceClass.GEOMETRY_AND_HEIGHT,
         RouteCapability.DEDICATED_ELIGIBLE, CurrentOwner.TERRAIN_CLASSIC, 1),
        (BodyClass.POND_POOL, EvidenceClass.GEOMETRY_AND_HEIGHT,
         RouteCapability.DEDICATED_ELIGIBLE, CurrentOwner.TERRAIN_CLASSIC, 1),
        (BodyClass.WETLAND_SHALLOW, EvidenceClass.PROFILE_AND_BOUNDARY,
         RouteCapability.DEDICATED_ELIGIBLE, CurrentOwner.TERRAIN_CLASSIC, 1),
        (BodyClass.INTERIOR, EvidenceClass.INCOMPLETE,
         RouteCapability.EXISTING_OWNER_ONLY,
         CurrentOwner.EXISTING_OWNER_UNSUPPORTED, 0),
        (BodyClass.SPECIAL_FLUID, EvidenceClass.INCOMPLETE,
         RouteCapability.EXISTING_OWNER_ONLY,
         CurrentOwner.EXISTING_OWNER_UNSUPPORTED, 0),
        (BodyClass.UNKNOWN, EvidenceClass.INCOMPLETE,
         RouteCapability.EXISTING_OWNER_ONLY,
          CurrentOwner.EXISTING_OWNER_UNSUPPORTED, 0),
    ]))
    if reverse_input:
        body_specs.reverse()
    body_infos = []
    for source_ordinal, (body_class, evidence, route, owner,
                         region_count) in body_specs:
        seed = _sha(f"seed/{body_class.name}".encode("ascii"))[:16]
        component = _sha(f"component/{body_class.name}".encode("ascii"))
        body_id = _body_id(identities, seed, component)
        body_infos.append({
            "body_id": body_id, "component": component, "seed": seed,
            "body_class": body_class, "evidence": evidence, "route": route,
            "owner": owner, "region_count": region_count,
            "source_ordinal": source_ordinal,
            "source_surface": _sha(
                f"source-surface/{body_class.name}".encode("ascii")
            ),
            "base_contract": _sha(
                f"base-contract/{body_class.name}".encode("ascii")
            ),
        })
    body_infos.sort(key=lambda row: row["body_id"])
    for body_index, body in enumerate(body_infos):
        body["body_index"] = body_index

    region_infos = []
    for body in body_infos:
        body_ordinal = body["source_ordinal"]
        region_count = body["region_count"]
        local_regions = list(range(region_count))
        if reverse_input:
            local_regions.reverse()
        for local_region in local_regions:
            rx = body_ordinal * 4 + local_region
            ry = body_ordinal * 3
            region_id = _region_id(identities, body["body_id"], rx, ry)
            tile_id = _tile_id(identities, region_id, 0, 0)
            base_x = rx * 19200
            base_y = ry * 19200
            base_z = body_ordinal * 25
            region_infos.append({
                "region_id": region_id, "body": body, "rx": rx, "ry": ry,
                "tile_id": tile_id, "base_x": base_x, "base_y": base_y,
                "base_z": base_z,
            })
    region_infos.sort(key=lambda row: (row["body"]["body_id"], row["region_id"]))
    for region_index, region in enumerate(region_infos):
        region["region_index"] = region_index

    tile_infos = sorted(region_infos, key=lambda row: (
        row["body"]["body_id"], row["region_id"], row["tile_id"],
    ))
    for tile_index, tile in enumerate(tile_infos):
        tile["tile_index"] = tile_index

    vertices = []
    triangles = []
    seams = []
    flows = []
    tile_metas = []
    for tile in tile_infos:
        base_x, base_y, base_z = tile["base_x"], tile["base_y"], tile["base_z"]
        positions = (
            (base_x, base_y, base_z),
            (base_x + 19200, base_y, base_z),
            (base_x + 19200, base_y + 19200, base_z),
            (base_x, base_y + 19200, base_z),
        )
        semantic_vertices = []
        for corner, (x, y, z) in enumerate(positions):
            seam_key = int.from_bytes(_sha(
                struct.pack("<32sI", tile["tile_id"], corner)
            )[:8], "little")
            semantic_vertices.append((seam_key, x, y, z, corner))
        semantic_vertices.sort(key=lambda row: row[:4])
        first_vertex = len(vertices)
        corner_indices = {}
        tile_vertex_rows = []
        first_seam = len(seams)
        for local_index, (seam_key, x, y, z, corner) in enumerate(semantic_vertices):
            corner_indices[corner] = first_vertex + local_index
            vertex = VERTEX_RECORD.pack(
                seam_key, _i32(x, "vertex x"), _i32(y, "vertex y"),
                _i32(z, "source z"), _i32(z, "base z"), 0, 0, 0,
            )
            tile_vertex_rows.append(vertex)
            vertices.append(vertex)
            seams.append(SEAM_RECORD.pack(
                seam_key, _i32(x, "seam x"), _i32(y, "seam y"),
                _i32(z, "seam z"), tile["tile_id"],
            ))
        first_triangle = len(triangles)
        tile_triangle_values = [
            (corner_indices[0], corner_indices[1], corner_indices[2], 0, 0),
            (corner_indices[0], corner_indices[2], corner_indices[3], 0, 0),
        ]
        tile_triangle_values.sort(key=lambda row: tuple(sorted(row[:3])))
        tile_triangle_rows = [TRIANGLE_RECORD.pack(*row)
                              for row in tile_triangle_values]
        triangles.extend(tile_triangle_rows)
        first_flow = len(flows)
        flow_count = 1 if tile["body"]["body_class"] == BodyClass.RIVER_STREAM else 0
        if flow_count:
            flows.append(FLOW_RECORD.pack(65536, 0, 1_000_000, 0))
        tile["first_vertex"] = first_vertex
        tile["first_sample"] = 0
        tile["vertex_digest"] = _sha(b"".join(tile_vertex_rows))
        tile["triangle_digest"] = _sha(b"".join(tile_triangle_rows))
        tile_metas.append(TILE_META_RECORD.pack(
            tile["tile_id"], tile["region_id"], base_x, base_y, base_z,
            base_x + 19200, base_y + 19200, base_z,
            first_vertex, 4, first_triangle, 2, first_seam, 4,
            first_flow, flow_count, tile["vertex_digest"],
            tile["triangle_digest"],
        ))

    samples = []
    mask_metas = []
    for region in region_infos:
        sample_values = []
        sample_coordinates = [(sx, sy) for sy in range(4) for sx in range(4)]
        if reverse_input:
            sample_coordinates.reverse()
        for sx, sy in sample_coordinates:
                sample_ordinal = sy * 4 + sx
                if sample_ordinal == 0:
                    validity, water_coverage, distance = 0, 0, -2400
                    disposition = CoverageDisposition.UNKNOWN
                elif sample_ordinal in (1, 4, 5):
                    validity, water_coverage, distance = 1, 128, 0
                    disposition = CoverageDisposition.MANAGED_EXTERIOR
                else:
                    validity, water_coverage = 1, 255
                    distance = (min(sx, sy, 3 - sx, 3 - sy) + 1) * 2400
                    disposition = CoverageDisposition.MANAGED_EXTERIOR
                bank = 1 if validity and 0 <= distance <= 2400 else 0
                route_boundary = 1 if validity and (
                    sx in (0, 3) or sy in (0, 3)
                ) else 0
                sample_key = int.from_bytes(_sha(
                    struct.pack("<32sHH", region["region_id"], sx, sy)
                )[:8], "little")
                sample_values.append((
                    sample_key, sx, sy, validity, water_coverage, bank,
                    route_boundary, distance, region["body"]["body_index"],
                    region["region_index"], region["tile_index"], disposition,
                    region["base_z"], 0, 0,
                ))
        sample_values.sort(key=lambda row: row[0])
        first_sample = len(samples)
        sample_rows = [MASK_SAMPLE_RECORD.pack(*row) for row in sample_values]
        samples.extend(sample_rows)
        sample_digest = _sha(b"".join(sample_rows))
        region["first_sample"] = first_sample
        region["sample_digest"] = sample_digest
        region["mask_index"] = len(mask_metas)
        mask_metas.append(MASK_META_RECORD.pack(
            region["region_id"], region["body"]["body_id"], region["tile_id"],
            0x1000 + region["region_index"], 4, 1, first_sample,
            region["base_x"], region["base_y"],
            region["base_x"] + 19200, region["base_y"] + 19200,
            16, 128, 255, 2400, sample_digest,
        ))
        region["first_sample"] = first_sample

    regions_by_body = {body["body_id"]: [] for body in body_infos}
    for region in region_infos:
        regions_by_body[region["body"]["body_id"]].append(region)

    bodies = []
    coverage = []
    for body in body_infos:
        body_regions = regions_by_body[body["body_id"]]
        first_region = (body_regions[0]["region_index"] if body_regions
                        else len(region_infos))
        valid_sample_count = len(body_regions) * 15
        bodies.append(BODY_RECORD.pack(
            body["body_id"], body["component"], body["seed"],
            body["body_class"], body["evidence"], body["route"], body["owner"],
            0, valid_sample_count, valid_sample_count * 57600,
            valid_sample_count * 2400,
            -200 + body["source_ordinal"] * 10,
            200 + body["source_ordinal"] * 10, 50, 2500,
            body["source_surface"], body["base_contract"], first_region,
            len(body_regions),
        ))
        coverage.append(COVERAGE_RECORD.pack(
            body["body_id"], valid_sample_count, len(body_regions),
            valid_sample_count * 57600, valid_sample_count * 2400,
            len(body_regions), 0, 0, 0,
        ))

    regions = []
    tiles = []
    for region in region_infos:
        region_source_hash = _sha(
            b"region-source\0" + region["body"]["body_id"] +
            struct.pack("<ii", region["rx"], region["ry"])
        )
        regions.append(REGION_RECORD.pack(
            region["region_id"], region["body"]["body_id"],
            region["rx"], region["ry"], 0x1000 + region["region_index"],
            OwnerPartition.TERRAIN_CLASSIC, region["tile_index"], 1,
            region["mask_index"], CoverageDisposition.MANAGED_EXTERIOR,
            15, 15 * 57600, region_source_hash, region["sample_digest"],
        ))
    for tile in tile_infos:
        tiles.append(TILE_INDEX_RECORD.pack(
            tile["tile_id"], tile["region_id"], 0, 0,
            tile["tile_index"], 4, 2, tile["first_sample"],
            _sha(b"tile-source\0" + tile["tile_id"]), tile["sample_digest"],
        ))

    adjacency = []
    ocean_regions = [
        row["region_id"] for row in region_infos
        if row["body"]["body_class"] == BodyClass.OCEAN_COASTAL
    ]
    if len(ocean_regions) == 2:
        seam_digest = _sha(b"ocean-adjacency\0" + b"".join(ocean_regions))
        adjacency.append(ADJACENCY_RECORD.pack(
            ocean_regions[0], ocean_regions[1], SeamOutcome.SEAM_TO_SOURCE,
            CardinalDirection.NORTH, 0, 0, seam_digest,
        ))

    acwb = build_artifact("ACWB", identities, (
        Section(1, b"".join(bodies), len(bodies), BODY_RECORD.size),
        Section(2, b"".join(regions), len(regions), REGION_RECORD.size),
        Section(3, b"".join(tiles), len(tiles), TILE_INDEX_RECORD.size),
        Section(4, b"".join(adjacency), len(adjacency), ADJACENCY_RECORD.size),
        Section(5, b"".join(coverage), len(coverage), COVERAGE_RECORD.size),
    ))
    acwt = build_artifact("ACWT", identities, (
        Section(1, b"".join(tile_metas), len(tile_metas), TILE_META_RECORD.size),
        Section(2, b"".join(vertices), len(vertices), VERTEX_RECORD.size),
        Section(3, b"".join(triangles), len(triangles), TRIANGLE_RECORD.size),
        Section(4, b"".join(seams), len(seams), SEAM_RECORD.size),
        Section(5, b"".join(flows), len(flows), FLOW_RECORD.size),
    ))
    acwm = build_artifact("ACWM", identities, (
        Section(1, b"".join(mask_metas), len(mask_metas), MASK_META_RECORD.size),
      Section(2, b"".join(samples), len(samples), MASK_SAMPLE_RECORD.size),
  ))
    body_rows = [{
        "body_id": body["body_id"].hex(),
        "class": body["body_class"].name,
        "route_capability": RouteCapability(body["route"]).name,
        "region_count": len(regions_by_body[body["body_id"]]),
    } for body in body_infos]
    region_rows = [{
        "region_id": region["region_id"].hex(),
        "body_id": region["body"]["body_id"].hex(),
        "tile_count": 1, "sample_count": 16,
    } for region in region_infos]
    tile_rows = [{
        "tile_id": tile["tile_id"].hex(),
        "region_id": tile["region_id"].hex(),
        "vertex_count": 4, "triangle_count": 2,
    } for tile in tile_infos]
    return {"ACWB": acwb, "ACWT": acwt, "ACWM": acwm}, {
        "body_rows": body_rows,
        "region_rows": region_rows,
        "tile_rows": tile_rows,
        "body_count": len(bodies),
        "managed_region_count": len(regions),
        "managed_tile_count": len(tiles),
        "mask_sample_count": len(samples),
        "adjacency_count": len(adjacency),
        "provenance": "synthetic-contract-vectors-no-source-coverage",
      }
