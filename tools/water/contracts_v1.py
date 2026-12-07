"""ADR 0031 P0-B binary contracts and canonical proof fixtures.

This is a strict reference codec, not the P1 whole-world classifier or mesher.
It freezes ACWR/ACWB/ACWT/ACWM envelopes, records, identities, bounds, and a
small source-bound fixture so later native/C# producers have byte-exact vectors.

The binary layout, codec, source readers, fixture builders, and semantic
validator live in the sibling _contracts_* modules; this module composes them
into the top-level fixture build and the manifest/fixture IO, and re-exports the
full public surface so ``from tools.water import contracts_v1`` callers resolve
every symbol unchanged.
"""

from __future__ import annotations

import argparse
import copy
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import strict_json

from tools.water._contracts_layout import *  # noqa: F401,F403
from tools.water._contracts_codec import *  # noqa: F401,F403
from tools.water._contracts_source import *  # noqa: F401,F403
from tools.water._contracts_fixture import *  # noqa: F401,F403
from tools.water._contracts_semantics import *  # noqa: F401,F403

# Underscore-prefixed names are skipped by ``import *`` but are part of the
# effective module surface (read by callers and used below), so re-export them
# explicitly to keep the facade attribute-for-attribute with the pre-split file.
from tools.water._contracts_codec import (
    _align,
    _body_id,
    _canonical,
    _config_hash,
    _domain_hash,
    _domain_preimage,
    _fail,
    _i32,
    _key_table,
    _parse_key_table,
    _pretty,
    _region_id,
    _sha,
    _tile_id,
    _validate_section,
)
from tools.water._contracts_source import (
    _source_measurements,
    _source_registry_expectations,
    _source_surface_ids,
    _source_terrain_rows,
)
from tools.water._contracts_fixture import _fixture_artifacts, _fixture_registry
from tools.water._contracts_semantics import (
    _RecordView,
    _claim_identity,
    _decode_octahedral,
    _encode_octahedral,
    _enum,
    _expire_identity_history,
    _records,
    _require_exact_partition,
    _round_half_away_from_zero,
)


def build_fixture() -> tuple[dict[str, bytes], dict[str, object]]:
    source_hash = bytes.fromhex(EXPECTED_SOURCE_IDENTITY)
    classifier_config = {
        "revision": 1,
        "connectivity": "four-neighbor",
        "component_seed": "lowest-binary-source-sample-key",
        "history_expiry_successful_generations": IDENTITY_HISTORY_GENERATIONS,
        "maximum_history_entries": MAX_IDENTITY_HISTORY_ENTRIES,
        "ownership_region_landblock_side": 1,
        "unknown_policy": "existing-owner-unsupported",
    }
    mesher_config = {
        "revision": 1,
        "coordinate_unit": "centimeter-i32",
        "source_and_base_z": "centimeter-i32-round-half-away-from-zero",
        "triangle_order": "canonical-vertex-tuple",
        "seam_order": "seam-key-then-position",
        "p0_base_surface": "SourceSurface-only",
        "maximum_vertical_error_cm": 0,
        "maximum_rms_error_cm": 0,
    }
    recipe_config = {
        "revision": 1,
        "control_resolution": 128,
        "coverage_range": [0, 255],
        "iso_boundary": [128, 255],
        "shore_distance": "signed-centimeters-positive-inside",
        "bank_band_centimeters": 2400,
        "route_boundary_band_centimeters": 2400,
        "flow_confidence_millionths": 750000,
        "missing_flow": "zero",
        "normal_encoding": "signed-i16-octahedral",
        "normal_maximum_angular_error_millidegrees": 100,
    }
    classifier_hash = _config_hash("MattekarWaterClassifierConfigV1", classifier_config)
    mesher_hash = _config_hash("MattekarWaterMesherConfigV1", mesher_config)
    recipe_hash = _config_hash("MattekarWaterRecipeConfigV1", recipe_config)
    registry, registry_summary = _fixture_registry(
        source_hash, classifier_hash, recipe_hash
    )
    registry_hash = _sha(registry)
    local, fixture_summary = _fixture_artifacts(
        source_hash, registry_hash, classifier_hash, mesher_hash, recipe_hash
    )
    blobs = {"ACWR": registry, **local}
    semantic_summary = validate_contract_semantics(blobs)
    source_measurements = _source_measurements()
    rounding_vectors = [
        {"input": str(value), "result": str(_round_half_away_from_zero(value))}
        for value in (-2.5, -1.5, -0.5, -0.0, 0.0, 0.5, 1.5, 2.5)
    ]
    normal_vectors = []
    for source_normal in ((0.0, 0.0, 1.0), (1.0, 0.0, 0.0),
                          (0.0, 1.0, 0.0), (1.0, 2.0, 3.0)):
        encoded = _encode_octahedral(*source_normal)
        decoded = _decode_octahedral(*encoded)
        source_length = math.sqrt(sum(value * value for value in source_normal))
        normalized = tuple(value / source_length for value in source_normal)
        dot = max(-1.0, min(1.0, sum(
            left * right for left, right in zip(normalized, decoded)
        )))
        error_millidegrees = _round_half_away_from_zero(
            math.degrees(math.acos(dot)), 1000
        )
        if error_millidegrees > 100:
            _fail("octahedral proof vector exceeds its angular error bound")
        normal_vectors.append({
            "encoded": list(encoded), "error_millidegrees": error_millidegrees,
            "source": [str(value) for value in source_normal],
        })
    history_old = _sha(b"history-old")
    history_retained = _sha(b"history-retained")
    history_expired = _sha(b"history-expired")
    history_rows = _expire_identity_history((
        (history_old, history_retained, 85),
        (history_expired, history_retained, 84),
    ), 100)

    artifact_rows = {}
    for name, blob in blobs.items():
        parsed = parse_artifact(blob, name)
        artifact_rows[name] = {
            "bytes": len(blob),
            "path": {
                "ACWR": "water_surface_registry.acwr",
                "ACWB": "water_index.acwb",
                "ACWT": "water_tiles.acwt",
                "ACWM": "water_masks.acwm",
            }[name],
            "sha256": _sha(blob).hex(),
            "section_rows": [
                {
                    "bytes": section.byte_count,
                    "count": section.count,
                    "kind": section.kind,
                    "name": SECTION_LAYOUTS[name][section.kind][0],
                    "record_bytes": section.record_bytes,
                    "sha256": section.digest.hex(),
                }
                for section in parsed.sections
            ],
        }

    manifest = {
        "acceptance": {
            "acwm_contract_fixture_sha256": artifact_rows["ACWM"]["sha256"],
            "composed_p0_status": "accepted",
            "decision": "accepted-p0-contract-and-reference-closeout",
            "production_generation_status": "not-implemented-until-p1",
            "scope": (
                "binary registry/index/tile/mask contracts and proof fixtures"
            ),
        },
        "artifact_contract": {
            "alignment_bytes": ALIGNMENT,
            "directory_entry_bytes": DIRECTORY_BYTES,
            "endianness": "little",
            "header_bytes": HEADER_BYTES,
            "major": MAJOR,
            "minor": MINOR,
            "required_section_flag": SECTION_REQUIRED,
            "schema_revision": SCHEMA_REVISION,
        },
        "artifacts": artifact_rows,
        "bundle_contract": {
            "artifact_group": "WaterReconstructionV1",
            "base_registry_kind": "WaterSurfaceRegistry",
            "local_paths": [
                "payload/environment/water/water_index.bin",
                "payload/environment/water/water_tiles.bin",
                "payload/environment/water/water_masks.bin",
            ],
            "required_participants": [
                "water.terrain_ownership", "water.dedicated_surface",
            ],
            "registry_path": "payload/environment/water/water_surface_registry.bin",
            "semantic_key_kinds": [
                "WaterBody", "WaterOwnershipRegion", "WaterTile", "WaterRoute",
            ],
            "required_capabilities": [
                "WaterSurfaceRegistry", "WaterSurfaceResponseV1",
            ],
        },
        "classifier_config": classifier_config,
      "fixture_summary": {**fixture_summary, "validated": semantic_summary},
        "identities": {
            "classifier_sha256": classifier_hash.hex(),
            "mesher_sha256": mesher_hash.hex(),
            "recipe_sha256": recipe_hash.hex(),
            "registry_sha256": registry_hash.hex(),
            "source_corpus_sha256": source_hash.hex(),
        },
        "identity_contract": {
            "body": "SHA256-domain(MattekarWaterBodyV1,source,registry,classifier,seed,component)",
            "canonical_order": "body-id,region-id,tile-id,then-sample-key-within-region",
            "history_expiry_successful_generations": IDENTITY_HISTORY_GENERATIONS,
            "maximum_history_entries": MAX_IDENTITY_HISTORY_ENTRIES,
            "region": "SHA256-domain(MattekarWaterRegionV1,body-id,x-i32,y-i32,mesher,recipe)",
            "tile": "SHA256-domain(MattekarWaterTileV1,region-id,x-i32,y-i32,mesher,recipe)",
            "history_fixture": {
                "current_generation": 100,
                "expired_count": 1,
                "retained_count": len(history_rows),
                "retained_old_ids": [row[0].hex() for row in history_rows],
            },
        },
        "limits": {
            "artifact_file_bytes": MAX_FILE_BYTES,
            "artifact_section_count": MAX_SECTION_COUNT,
            "artifact_section_records": MAX_SECTION_RECORDS,
            "semantic_key_bytes": MAX_SEMANTIC_KEY_BYTES,
            "generation_wall_seconds": 1800,
            "maximum_bodies": 65536,
            "maximum_mesh_triangles_per_tile": 131072,
            "maximum_mesh_vertices_per_tile": 65536,
            "maximum_async_bytes": 268435456,
            "maximum_async_reads": 64,
            "maximum_components": 256,
            "maximum_game_thread_commit_microseconds_per_frame": 2000,
            "maximum_interaction_field_cells": 16777216,
            "maximum_material_instances": 256,
            "maximum_ownership_regions": 262144,
            "maximum_pending_tiles": 64,
            "maximum_reflection_allocations": 1,
            "maximum_resident_regions": 256,
            "maximum_resident_tiles": 256,
            "maximum_stream_lru_bytes": 1073741824,
            "maximum_staging_memory_bytes": 536870912,
            "maximum_tiles": 262144,
            "maximum_tiles_per_region": 1,
            "terrain_restore_ack_deadline_ms": 250,
            "underwater_uncertainty_lower_bound_cm": 25,
            "water_field_side_texels": 256,
            "water_stamp_capacity": 4096,
            "status": "frozen-p1-admission-caps; production observations are a P1 acceptance gate",
        },
        "manifest_identity_sha256": "",
        "mesher_config": mesher_config,
        "numeric_contract": {
            "base_surface": {
                "maximum_rms_error_cm": 0,
                "maximum_vertical_error_cm": 0,
                "p0_route": "SourceSurface-only",
            },
            "coverage": {
                "base_water": "255-blend",
                "both_water": 255,
                "neither_water": 0,
                "overlay_water": "blend",
                "range": [0, 255],
            },
            "fixed_point": {
                "coordinates": "i32 centimeters",
                "flow": "signed Q16.16 centimeters-per-second",
                "normal": "signed normalized i16 octahedral",
                "rounding": "half-away-from-zero; negative-zero-is-zero",
            },
            "grid": {
                "border_halo_texels": 1,
                "control_resolution": 128,
                "edge_rule": "half-open; lower source key owns exact boundary",
                "interpolation": "same two-triangle split as TerrainBaker",
                "iso_boundary": "128/255",
            },
            "shore": {
                "bank_band_centimeters": 2400,
                "distance": "signed i32 centimeters; positive inside",
                "route_boundary_band_centimeters": 2400,
            },
            "proof_vectors": {
                "normal": normal_vectors,
                "rounding": rounding_vectors,
            },
        },
        "ownership_contract": {
            "acwm_runtime_owner_bits": "not-serialized; generation-tagged runtime binding only",
            "coverage_report_partitions": [
                "dry", "TerrainClassic", "DedicatedRestored",
                "DedicatedRemastered", "missing",
            ],
            "emergency_revoke": {
                "allocation_after_commit": "forbidden",
                "maximum_handles_per_committed_region": 1,
                "operations": ["non-failing-hide", "release-exact-generation"],
                "terrain_restore_ack_deadline_ms": 250,
            },
            "forced_outcomes": [
                "Unrealizing", "AckTimeout", "WorldGone",
            ],
            "normal_transitions": [
                "SeamToSource", "SeamToDedicated",
            ],
            "unsupported_route": "ExistingOwnerUnsupported-without-owner-bit",
        },
        "record_contract": {
            name: {"bytes": RECORD_LAYOUTS[name].size,
                   "fields": list(RECORD_FIELDS[name])}
            for name in sorted(RECORD_LAYOUTS)
        },
        "recipe_config": recipe_config,
        "reference_matrix": [
            {
                "claim": "one rainy Classic/Original View exterior shoreline pair",
                "evidence_path": REFERENCE_PATH.as_posix(),
                "id": "beach-fort-ocean-shore-rain",
                "status": "accepted-existing-reference",
            },
            {
                "claim": "lava-like, magical, missing-surface, and NotFluid fail closed",
                "evidence_path": "water_surface_registry.acwr",
                "id": "registry-negative-fixtures",
                "status": "accepted-binary-contract-fixture",
            },
        ],
        "registry_summary": registry_summary,
        "schema": SCHEMA,
        "seam_contract": {
            "forced_outcomes": ["Unrealizing", "AckTimeout", "WorldGone"],
            "mixed_owner_base": "Dedicated tapers to exact SourceSurfaceZ at boundary",
            "normal_outcomes": ["SeamToSource", "SeamToDedicated"],
            "position_continuity": "C0 except counted forced outcomes",
            "same_owner_base": "shared untapered BaseSurfaceZ",
            "vertex_identity": "seam-key then quantized x/y/z centimeters",
        },
        "source_inventory": {
            "path": SOURCE_INVENTORY_PATH.as_posix(),
            "report_identity_sha256": EXPECTED_SOURCE_REPORT_IDENTITY,
            "source_identity_sha256": EXPECTED_SOURCE_IDENTITY,
        },
        "source_measurements": source_measurements,
        "coverage_denominators": {
            "enhanced": [
                "eligible bodies", "required streamed tiles", "complete routes",
                "fallback routes", "quarantined routes", "unsupported routes",
                "geometry", "mask", "material", "shoreline", "flow",
                "reflection", "interaction", "underwater", "reviewed overrides",
            ],
            "source": [
                "valid ACWM samples", "weighted area cm2", "shoreline length cm",
                "managed regions", "existing-owner unsupported bodies",
                "failed regions", "holes and missing samples",
            ],
        },
    }
    identity_basis = copy.deepcopy(manifest)
    del identity_basis["manifest_identity_sha256"]
    manifest["manifest_identity_sha256"] = _sha(_canonical(identity_basis)).hex()
    return blobs, manifest


def _validate_manifest_bytes(data: bytes) -> dict[str, object]:
    try:
        document = strict_json.loads(data)
    except strict_json.StrictJsonError as exc:
        raise ContractError(str(exc)) from exc
    if not isinstance(document, dict) or document.get("schema") != SCHEMA:
        _fail("water contract manifest schema is invalid")
    try:
        canonical = strict_json.canonical_bytes(document, label="water contract manifest")
    except strict_json.StrictJsonError as exc:
        raise ContractError(str(exc)) from exc
    if canonical != data:
        _fail("water contract manifest is not canonical JSON")
    identity = document.get("manifest_identity_sha256")
    if not isinstance(identity, str) or len(identity) != 64:
        _fail("water contract manifest identity is invalid")
    basis = copy.deepcopy(document)
    del basis["manifest_identity_sha256"]
    if _sha(_canonical(basis)).hex() != identity:
        _fail("water contract manifest identity does not reproduce")
    return document


def validate_fixture(directory: Path, repo_root: Path = ROOT) -> dict[str, object]:
    expected_blobs, expected_manifest = build_fixture()
    manifest_path = directory / "contract_manifest_v1.json"
    try:
        manifest = _validate_manifest_bytes(manifest_path.read_bytes())
    except OSError as exc:
        raise ContractError(f"cannot read {manifest_path}: {exc}") from exc
    if manifest != expected_manifest:
        _fail("committed water contract manifest differs from canonical fixture")
    for name, expected in expected_blobs.items():
        row = manifest["artifacts"][name]
        path = directory / row["path"]
        try:
            actual = path.read_bytes()
        except OSError as exc:
            raise ContractError(f"cannot read {path}: {exc}") from exc
        if actual != expected:
            _fail(f"committed {name} fixture differs from canonical bytes")
        parse_artifact(actual, name)
    validate_contract_semantics({
        name: (directory / manifest["artifacts"][name]["path"]).read_bytes()
        for name in MAGICS
    })

    source_path = repo_root / SOURCE_INVENTORY_PATH
    reference_path = repo_root / REFERENCE_PATH
    try:
        source = json.loads(source_path.read_text(encoding="ascii"))
        reference = json.loads(reference_path.read_text(encoding="ascii"))
    except (OSError, ValueError) as exc:
        raise ContractError(f"cannot validate bound evidence: {exc}") from exc
    if (source.get("source_identity_sha256") != EXPECTED_SOURCE_IDENTITY or
            source.get("report_identity_sha256") != EXPECTED_SOURCE_REPORT_IDENTITY):
        _fail("water contract source inventory binding is stale")
    if (reference.get("family") != "presentation.water" or
            reference.get("matrix_id") != "water-beach-fort-shoreline-rain-midday"):
        _fail("water contract Classic reference binding is stale")
    for collection in (reference.get("original_view"), reference.get("classic")):
        if not isinstance(collection, list) or len(collection) != 1:
            _fail("water Classic reference is incomplete")
    # The capture images themselves are not read: they are retail client screenshots, kept
    # private (tools/public_export/public-paths.txt), and a hash pin on committed data tests
    # nothing (AGENTS.md "Committed data is not a test subject").
    return manifest


def write_fixture(directory: Path) -> dict[str, object]:
    blobs, manifest = build_fixture()
    directory.mkdir(parents=True, exist_ok=True)
    for name, blob in blobs.items():
        path = directory / manifest["artifacts"][name]["path"]
        path.write_bytes(blob)
    (directory / "contract_manifest_v1.json").write_bytes(_pretty(manifest))
    return validate_fixture(directory)


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "directory", nargs="?", type=Path,
        default=Path("tests/water/p0/contracts_v1"),
    )
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    try:
        manifest = write_fixture(args.directory) if args.write else validate_fixture(args.directory)
    except ContractError as exc:
        print(f"water-contracts-v1: FAIL {exc}", file=sys.stderr)
        return 2
    print(
        "water-contracts-v1: PASS "
        f"manifest={manifest['manifest_identity_sha256']} "
        f"acwm={manifest['artifacts']['ACWM']['sha256']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
