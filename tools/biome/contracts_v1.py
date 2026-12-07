#!/usr/bin/env python3
"""ADR 0030 P0-B biome binary contracts and canonical proof fixtures.

The binary layout, codec/primitives, semantic validator, fixture builders, and
source-evidence readers live in the sibling _contracts_* modules; this module
composes them into the top-level fixture build and the manifest/fixture IO, and
re-exports the full public surface so every `from tools.biome import contracts_v1`
caller resolves every symbol unchanged.
"""

from __future__ import annotations

import argparse
import copy
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import strict_json

from tools.biome._contracts_layout import *  # noqa: F401,F403
from tools.biome._contracts_codec import *  # noqa: F401,F403
from tools.biome._contracts_semantics import *  # noqa: F401,F403
from tools.biome._contracts_fixture import *  # noqa: F401,F403
from tools.biome._contracts_source import *  # noqa: F401,F403

# Underscore-prefixed names are skipped by ``import *`` but are part of the
# effective module surface (read by callers), so re-export them explicitly to
# keep the facade attribute-for-attribute with the pre-split file.
from tools.biome._contracts_codec import (
    _align,
    _bound_id,
    _canonical,
    _config_hash,
    _domain_hash,
    _fail,
    _key_table,
    _neighbor_landblocks,
    _pack,
    _parse_key_table,
    _placement_key,
    _placement_preimage,
    _placement_sort_key,
    _pretty,
    _q16_16,
    _quality_rank,
    _records,
    _round_half_away,
    _sha,
    _strict_convex_ccw,
    _turn_i16,
    _validate_section,
    _zone_id,
)
from tools.biome._contracts_semantics import (
    _artifact_sections,
    _validate_clearance_artifact,
)
from tools.biome._contracts_fixture import _fixture_artifacts
from tools.biome._contracts_source import _water_binding


def build_fixture() -> tuple[dict[str, bytes], dict[str, Any]]:
    water = _water_binding()
    source_hash = bytes.fromhex(SOURCE_IDENTITY)
    input_hash = bytes.fromhex(RETAIL_SCENERY_IDENTITY)
    classifier_config = {
        "revision": 1,
        "grid": "terrain-control-cell",
        "cell_edges": "half-open-lexicographically-lower-owner",
        "connectivity": "four-neighbor-equal-profile-class",
        "member_cell_order": "landblock-then-y-then-x",
        "unknown_policy": "Unclassified-no-added-placement",
        "envcell_policy": "v1-all-interiors-excluded",
        "water_dependency": ACWM_IDENTITY,
    }
    recipe_config = {
        "revision": 1,
        "candidate_order": (
            "landblock-zone-id-bytes-ascending-layer-species-placement-key"
        ),
        "coordinate_unit": "signed-i32-centimeters-round-half-away-from-zero",
        "scale": "unsigned-Q16.16-round-half-away-from-zero",
        "rotation": "signed-i16-turns-wrap-minus-half-to-half",
        "neighbor_ring": "eight-block-Moore",
        "exclusion_first": True,
    }
    producer_config = {
        "revision": 1,
        "source_producer": "datpipe-biome-v1",
        "determinism": "canonical-builder-with-explicit-artifact-row-order",
        "proof_scope": "semantic-key-catalog-input-order-independent",
        "runtime_ownership": "none-in-P0-proof-fixtures",
    }
    classifier_hash = _config_hash("MattekarBiomeClassifierConfigV1", classifier_config)
    recipe_hash = _config_hash("MattekarBiomePlacementRecipeV1", recipe_config)
    producer_hash = _config_hash("MattekarBiomeProducerV1", producer_config)
    blobs, fixture_summary = _fixture_artifacts(
        source_hash, input_hash, classifier_hash, recipe_hash, producer_hash
    )
    semantic_summary = validate_semantics(blobs)
    artifacts: dict[str, Any] = {}
    paths = {
        "ACBR": "semantic_clearance_registry.acbr",
        "ACBO": "dynamic_bounds.acbo",
        "ACBX": "biome_exclusions.acbx",
        "ACBD": "biome_dressing.acbd",
    }
    for name, blob in blobs.items():
        row: dict[str, Any] = {
            "bytes": len(blob), "path": paths[name], "sha256": _sha(blob).hex()
        }
        if name == "ACBO":
            _keys, records, _header = parse_acbo(blob)
            row["record_count"] = len(records)
        else:
            parsed = parse_artifact(blob, name)
            row["section_rows"] = [
                {
                    "bytes": section.byte_count,
                    "count": section.count,
                    "kind": section.kind,
                    "name": SECTION_LAYOUTS[name][section.kind][0],
                    "record_bytes": section.record_bytes,
                    "sha256": section.digest.hex(),
                }
                for section in parsed.sections
            ]
        artifacts[name] = row
    record_contract = {
        name: {"bytes": RECORD_LAYOUTS[name].size, "fields": list(RECORD_FIELDS[name])}
        for name in sorted(RECORD_LAYOUTS)
    }
    limits = {
        "artifact_file_bytes": MAX_FILE_BYTES,
          "maximum_active_landblocks": 256,
          "maximum_acbd_acbx_resident_bytes": 512 * 1024 * 1024,
          "maximum_component_groups_per_landblock": 128,
          "maximum_added_hism_components_resident": 32768,
          "maximum_added_draw_calls_per_landblock": 128,
          "maximum_added_draw_calls_resident": 32768,
          "maximum_added_instances_per_landblock": 65536,
        "maximum_added_instances_resident": 2_000_000,
        "maximum_pending_async_reads": 64,
        "maximum_pending_async_bytes": 256 * 1024 * 1024,
        "maximum_staged_generations": 2,
        "maximum_hidden_build_instances_per_frame": 4096,
        "maximum_commit_microseconds": 200,
        "maximum_dynamic_objects_per_frame": 128,
        "maximum_dynamic_queries_per_frame": 512,
          "maximum_dynamic_placements_per_frame": 4096,
          "maximum_cull_updates_per_frame": 4096,
          "maximum_contact_demand_per_frame": 512,
        "maximum_unknown_object_radius_cm": 2400,
        "maximum_micro_history_groups": 8192,
        "maximum_meso_history_entries": 32768,
        "maximum_contact_stamps": 4096,
        "maximum_retained_off_index_bytes": 64 * 1024 * 1024,
          "maximum_generation_seconds": 1800,
          "maximum_dormant_cpu_microseconds": 30,
          "maximum_dormant_gpu_microseconds": 30,
        "retail_surface_history_entries_unchanged": 16384,
    }
    manifest: dict[str, Any] = {
          "acceptance": {
              "composed_p0_status": "accepted",
              "decision": "accepted-p0-contract-and-source-baseline",
              "production_generation_status": "not-implemented-until-p1",
              "scope": (
                  "byte-exact contracts, synthetic proof prototypes, fail-empty rules, "
                  "accepted ACWM binding, and admission caps"
              ),
          },
        "artifacts": artifacts,
        "binary_contract": {
            "common_alignment_bytes": ALIGNMENT,
            "common_directory_entry_bytes": DIRECTORY_BYTES,
            "common_header_bytes": COMMON_HEADER_BYTES,
            "acbo_header_bytes": ACBO_HEADER.size,
            "endianness": "little",
            "major": MAJOR,
            "minor": MINOR,
            "schema_revision": SCHEMA_REVISION,
            "record_contract": record_contract,
        },
          "bindings": {
              "acwm": water,
        },
        "classifier_config": classifier_config,
        "recipe_config": recipe_config,
        "producer_config": producer_config,
        "config_identities": {
            "classifier_sha256": classifier_hash.hex(),
            "recipe_sha256": recipe_hash.hex(),
            "producer_sha256": producer_hash.hex(),
        },
        "coverage_denominators": {
            "original_scenery": [
                "source-model-identities", "expected-retail-placements", "eligible-response",
                "realized", "omitted", "placeholder", "material-unprepared",
                "response-certified", "representative-landscapes",
            ],
            "added_dressing": [
                "eligible-exterior-landblocks", "classified", "deliberately-sparse",
                "explicitly-excluded", "unclassified", "failed", "generated-candidates",
                "exclusion-rejected", "accepted-micro", "accepted-meso", "quality-visible",
                "complete-bundles", "fallback-bundles", "quarantined", "missing-bundles",
            ],
        },
        "exclusion_contract": {
            "classes": [
                "road", "static", "bridge-building", "door-gate", "portal-arrival",
                "lifestone-transition", "use-select", "landmark", "terrain-hole",
                "water", "unsafe-bank", "special-fluid", "world-boundary",
            ],
            "envcell_policy": "v1-all-interiors-excluded",
            "neighbor_closure": "eight-block-Moore-ring-or-explicit-WorldBoundary",
            "world_boundary_landblock_sentinel": WORLD_BOUNDARY_LANDBLOCK,
            "missing_core_dependency": "ExclusionIncomplete-fail-whole-block-empty",
            "unknown_semantic": "broad-keepout-omit-Meso-only-nonobscuring-Micro-may-remain",
            "dynamic_unknown": "bounded-circle-or-hide-complete-landblock-Meso",
        },
        "fixture_summary": {**fixture_summary, **semantic_summary},
        "hism_contract": {
            "schema": "ACBD-HISM-v1",
            "custom_data_floats": 3,
            "channels": [
                "SurfaceSnowHistory", "SurfaceSnowHistoryMode", "Variation01",
            ],
            "group_order": (
                "layer,species-semantic-key,mesh-candidate,material-candidate,"
                "response-archetype,lod-policy"
            ),
            "instance_order": "placement-key-ascending",
            "collision": "NoCollision-no-overlap-no-navigation-no-gameplay-traces",
            "runtime_owner": "none-in-P0-synthetic-prototype",
        },
          "limits": limits,
        "numeric_contract": {
            "coordinates": "signed-i32-centimeters-round-half-away-from-zero",
            "negative_zero": "canonical-zero",
            "nonfinite": "reject-before-quantization",
            "scale": "unsigned-Q16.16-inclusive-bounded",
            "turns": "wrap-minus-half-inclusive-to-half-exclusive-signed-i16-1-over-32768",
            "quality_rank": "sha256-domain-big-endian-unsigned-256",
            "quality_optional_counts": {
                "Low": "ceil(optional*0.25)-Micro-only",
                "Medium": "ceil(optional-Micro*0.50),ceil(optional-Meso*0.25)",
                "High": "ceil(optional*0.75)",
                "Ultra": "all",
            },
        },
        "pack_contract": {
            "group": "BiomeDressingV1",
            "base": {
                "ACBR": "payload/environment/biome/semantic_clearance_registry.bin",
                "profiles": "ProjectAuthored-mattekar",
            },
            "local": {
                "ACBO": "payload/environment/biome/dynamic_bounds.bin",
                "ACBX": "payload/environment/biome/biome_exclusions.bin",
                "ACBD": "payload/environment/biome/biome_dressing.bin",
                "ACWM": "WaterOwnershipMask-owned-by-ADR0031",
            },
            "provides": [
                "BiomeClearanceRegistry", "BiomeDynamicBounds", "BiomePlacementSet",
                "WaterOwnershipMask",
            ],
            "participant": "environment.biome_dressing",
        },
        "prototype_contract": {
            "kind": "synthetic-data-contract-only",
            "micro": "species/grass-blade",
            "meso": "species/fern-clump",
            "runtime_components": 0,
            "runtime_ownership_landed": False,
            "coverage_claimed": False,
        },
        "runtime_contract": {
            "artifact_generation": [
                "Local PackContentId", "ACBD SHA-256", "ACBX SHA-256",
                "bound ACWM SHA-256", "bound ACBO SHA-256",
            ],
            "surface_response_handle": [
                "artifact generation", "stream generation", "presentation generation",
                "environment-state generation", "registration serial",
            ],
            "reveal_status": ["Ready", "RevealWithMesoHidden", "Invalid"],
            "block_states": [
                "NotRequested", "Preparing", "Committed", "FailedEmpty",
                "ExclusionIncomplete", "CulledPending", "Unrealizing",
            ],
            "missing_environment": "neutral-response",
            "original_scenery_owner": "UAcWorldStreamer-unchanged",
            "added_dressing_owner": "UAcBiomeDressingDomain-when-P1-implements",
        },
        "schema": SCHEMA,
        "manifest_identity_sha256": "",
    }
    identity_basis = copy.deepcopy(manifest)
    del identity_basis["manifest_identity_sha256"]
    manifest["manifest_identity_sha256"] = _sha(_canonical(identity_basis)).hex()
    return blobs, manifest


def _validate_manifest_bytes(data: bytes) -> dict[str, Any]:
    try:
        document = strict_json.loads(data)
        canonical = strict_json.canonical_bytes(document, label="biome contract manifest")
    except strict_json.StrictJsonError as error:
        raise ContractError(str(error)) from error
    if not isinstance(document, dict) or document.get("schema") != SCHEMA:
        _fail("biome contract manifest schema is invalid")
    if canonical != data:
        _fail("biome contract manifest is not canonical JSON")
    identity = document.get("manifest_identity_sha256")
    if not isinstance(identity, str) or len(identity) != 64:
        _fail("biome contract manifest identity is invalid")
    basis = copy.deepcopy(document)
    del basis["manifest_identity_sha256"]
    if _sha(_canonical(basis)).hex() != identity:
        _fail("biome contract manifest identity does not reproduce")
    return document


def validate_fixture(directory: Path) -> dict[str, Any]:
    expected_blobs, expected_manifest = build_fixture()
    manifest_path = directory / "contract_manifest_v1.json"
    try:
        manifest = _validate_manifest_bytes(manifest_path.read_bytes())
    except OSError as error:
        raise ContractError(f"cannot read {manifest_path}: {error}") from error
    if manifest != expected_manifest:
        _fail("committed biome contract manifest differs from canonical fixture")
    actual_blobs: dict[str, bytes] = {}
    for name, expected in expected_blobs.items():
        path = directory / manifest["artifacts"][name]["path"]
        try:
            actual = path.read_bytes()
        except OSError as error:
            raise ContractError(f"cannot read {path}: {error}") from error
        if actual != expected:
            _fail(f"committed {name} fixture differs from canonical bytes")
        actual_blobs[name] = actual
    validate_semantics(actual_blobs)
    _water_binding()
    return manifest


def write_fixture(directory: Path) -> dict[str, Any]:
    blobs, manifest = build_fixture()
    directory.mkdir(parents=True, exist_ok=True)
    for name, blob in blobs.items():
        (directory / manifest["artifacts"][name]["path"]).write_bytes(blob)
    (directory / "contract_manifest_v1.json").write_bytes(_pretty(manifest))
    return manifest


def _main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args(argv)
    try:
        manifest = write_fixture(args.directory) if args.write else validate_fixture(args.directory)
    except (ContractError, OSError) as error:
        print(f"biome-contracts-v1: FAIL: {error}", file=sys.stderr)
        return 1
    print(
        "biome-contracts-v1: PASS "
        f"manifest={manifest['manifest_identity_sha256']} "
        f"acbd={manifest['artifacts']['ACBD']['sha256']} "
        f"acwm={manifest['bindings']['acwm']['artifact_sha256']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
