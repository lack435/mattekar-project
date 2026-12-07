#!/usr/bin/env python3
"""Certify ADR 0030 P1B retail center masks through the production path."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import contracts_v1 as contracts
from tools.biome import production_v1 as production
from tools.rendition import strict_json


SCHEMA = "mattekar.biome-p1b-offline-closeout.v1"
CASE_SCHEMA = "mattekar.biome-p1b-offline-closeout-case.v1"
CASE_REVISION = 1
SOURCE_EVIDENCE_REVISION = (
    "adr-0030-p1b-retail-clearance-source-evidence-current-tree-v1"
)
MAX_CASE_BYTES = 256 * 1024
WITNESS_CENTERS = (0x0101, 0x20BF, 0x22BF)
EXPECTED_INPUT_SHA256 = "f6610ea33c071069c8375fb9ba88e8696adc8f09186a29c4b8917f3e2f95e0de"
REVIEW_REQUIRED = (
    "door", "gate", "portal-arrival", "lifestone", "transition",
    "use-select", "landmark",
)
EXACT_SOURCE_CLAIMS = (
    "LandblockInfo.Buildings identifies a placement as bridge/building class",
    "LandblockInfo.Objects identifies an exact static placement but no gameplay class",
    "BuildInfo.Portals identifies structural apertures/interior links only",
)
MASK_PATTERN = re.compile(r"0x[0-9A-F]{16}")
BLOCK_PATTERN = re.compile(r"0x[0-9A-F]{4}")
HASH_PATTERN = re.compile(r"[0-9a-f]{64}")


class CloseoutError(RuntimeError):
    """The standalone case cannot certify the bounded offline closeout."""


def _fail(message: str) -> None:
    raise CloseoutError(message)


def _sha(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def _canonical(value: object) -> bytes:
    return json.dumps(
        value, ensure_ascii=True, sort_keys=True, separators=(",", ":"),
    ).encode("ascii")


def _pretty(value: object) -> bytes:
    return (
        json.dumps(value, ensure_ascii=True, sort_keys=True, indent=2) + "\n"
    ).encode("ascii")


def _read_case(path: Path) -> tuple[dict[str, Any], bytes]:
    data = path.read_bytes()
    if len(data) > MAX_CASE_BYTES:
        _fail("offline closeout case exceeds the 256 KiB input cap")
    try:
        document = strict_json.loads(data, max_bytes=MAX_CASE_BYTES)
    except strict_json.StrictJsonError as exc:
        raise CloseoutError(str(exc)) from exc
    if not isinstance(document, dict) or set(document) != {
        "center_source_evidence", "projection_policy", "retail_source", "revision",
        "schema", "semantic_boundary",
    }:
        _fail("offline closeout case must contain the frozen members")
    if document.get("schema") != CASE_SCHEMA or document.get("revision") != CASE_REVISION:
        _fail("offline closeout case schema or revision is not accepted")

    retail = document.get("retail_source")
    if not isinstance(retail, dict) or set(retail) != {
        "building_placement_row_count", "input_sha256", "placement_projection_row_count",
        "producer_revision", "source_block_count", "static_object_row_count",
    }:
        _fail("retail source metadata has invalid members")
    if (
        not HASH_PATTERN.fullmatch(str(retail.get("input_sha256", "")))
        or retail["input_sha256"] != EXPECTED_INPUT_SHA256
        or retail.get("producer_revision") != SOURCE_EVIDENCE_REVISION
    ):
        _fail("retail source identity is not accepted")
    expected_counts = {
        "building_placement_row_count": 15,
        "placement_projection_row_count": 35,
        "source_block_count": 24,
        "static_object_row_count": 20,
    }
    if any(
        not isinstance(retail.get(name), int)
        or isinstance(retail.get(name), bool)
        or retail[name] != value
        for name, value in expected_counts.items()
    ):
        _fail("retail source counts do not match the reviewed case")

    policy = document.get("projection_policy")
    if not isinstance(policy, dict) or policy != {
        "building_dilation_cells": production.BUILDING_DILATION_CELLS,
        "maximum_placement_xy_reach_meters": 168,
        "road_dilation_cells": production.ROAD_DILATION_CELLS,
        "static_dilation_cells": production.STATIC_DILATION_CELLS,
    }:
        _fail("retail clearance projection policy does not match production")
    boundary = document.get("semantic_boundary")
    if (
        not isinstance(boundary, dict) or set(boundary) != {
            "exact_source_claims", "review_required_before_exact_acbr",
            "structural_portal_is_not_gameplay_portal", "unknown_policy",
        }
        or boundary.get("exact_source_claims") != list(EXACT_SOURCE_CLAIMS)
        or boundary.get("review_required_before_exact_acbr") != list(REVIEW_REQUIRED)
        or boundary.get("structural_portal_is_not_gameplay_portal") is not True
        or boundary.get("unknown_policy")
        != "unreviewed static identities remain Unknown; no name or behavior is inferred"
    ):
        _fail("retail semantic boundary is missing or has changed")
    return document, data


def _block(value: object) -> int:
    if not isinstance(value, str) or not BLOCK_PATTERN.fullmatch(value):
        _fail("landblock values must be canonical 0xFFFF strings")
    word = int(value, 16)
    if (word >> 8) > 0xFE or (word & 0xFF) > 0xFE:
        _fail("landblock values must remain inside the retail world")
    return word


def _mask(value: object) -> int:
    if not isinstance(value, str) or not MASK_PATTERN.fullmatch(value):
        _fail("mask values must be canonical 0xFFFFFFFFFFFFFFFF strings")
    return int(value, 16)


def _count(row: dict[str, Any], name: str, mask: int) -> None:
    value = row.get(name)
    if not isinstance(value, int) or isinstance(value, bool) or value != mask.bit_count():
        _fail(f"{name} does not match its mask")


def _witnesses(document: dict[str, Any]) -> dict[int, dict[str, int]]:
    center_evidence = document.get("center_source_evidence")
    if not isinstance(center_evidence, dict) or set(center_evidence) != {
        "building_source_present", "road_source_present", "static_source_present",
        "witness_rows",
    }:
        _fail("center source evidence has invalid members")
    if any(
        center_evidence.get(name) is not True
        for name in (
            "building_source_present", "road_source_present", "static_source_present",
        )
    ):
        _fail("center source evidence does not cover every required source class")
    rows = center_evidence.get("witness_rows")
    if not isinstance(rows, list) or len(rows) != len(WITNESS_CENTERS):
        _fail("center source evidence must contain the three reviewed witnesses")
    result: dict[int, dict[str, int]] = {}
    expected_members = {
        "building_clearance_cell_count", "building_clearance_mask_hex",
        "building_footprint_cell_count", "building_footprint_mask_hex", "complete",
        "exclusion_cell_count", "exclusion_mask_hex", "landblock",
        "road_clearance_cell_count", "road_clearance_mask_hex",
        "road_source_cell_count", "road_source_mask_hex",
        "static_footprint_cell_count", "static_footprint_mask_hex",
    }
    for row in rows:
        if not isinstance(row, dict) or set(row) != expected_members or row["complete"] is not True:
            _fail("a center witness is incomplete or has invalid members")
        word = _block(row["landblock"])
        if word in result:
            _fail("center witnesses contain a duplicate landblock")
        masks = {
            "road_source": _mask(row["road_source_mask_hex"]),
            "road_clearance": _mask(row["road_clearance_mask_hex"]),
            "static_footprint": _mask(row["static_footprint_mask_hex"]),
            "building_footprint": _mask(row["building_footprint_mask_hex"]),
            "building_clearance": _mask(row["building_clearance_mask_hex"]),
            "exclusion": _mask(row["exclusion_mask_hex"]),
        }
        for prefix in (
            "road_source", "road_clearance", "static_footprint",
            "building_footprint", "building_clearance", "exclusion",
        ):
            _count(row, f"{prefix}_cell_count", masks[prefix])
        if masks["building_footprint"] & ~masks["static_footprint"]:
            _fail("building footprints must be included in static footprints")
        if (
            masks["road_clearance"]
            | masks["static_footprint"]
            | masks["building_clearance"]
        ) != masks["exclusion"]:
            _fail("center exclusion is not the union of reviewed source masks")
        result[word] = masks
    if tuple(sorted(result)) != WITNESS_CENTERS:
        _fail("center source evidence does not use the reviewed witness set")
    return result


def _source_document(
    document: dict[str, Any], case_bytes: bytes, witnesses: dict[int, dict[str, int]],
) -> production.SourceDocument:
    words: set[int] = set()
    for center in WITNESS_CENTERS:
        words.add(center)
        words.update(
            word for word in contracts._neighbor_landblocks(center)
            if word != contracts.WORLD_BOUNDARY_LANDBLOCK
        )
    blocks: dict[int, production.SourceBlock] = {}
    for word in sorted(words):
        witness = witnesses.get(word, {})
        road = witness.get("road_source", 0)
        static = witness.get("static_footprint", 0)
        building = witness.get("building_footprint", 0)
        digest = _sha(struct.pack("<IQQQ", word, road, static, building))
        blocks[word] = production.SourceBlock(
            word, 0, (4,) * 81, (0,) * 81, road, 0, static, building, digest,
        )
    return production.SourceDocument(
        _sha(case_bytes),
        _sha(document["retail_source"]["producer_revision"].encode("ascii")),
        _sha(_canonical(document["center_source_evidence"]["witness_rows"])),
        1, blocks, (),
    )


def _mask_from_cells(
    cell_states: dict[tuple[int, int, int], production.CellState], word: int,
    mask_class: contracts.MaskClass | None,
) -> int:
    result = 0
    for y in range(production.GRID_SIDE):
        for x in range(production.GRID_SIDE):
            bits = cell_states[(word, x, y)].exclusion_bits
            if bits and (mask_class is None or bits & (1 << mask_class)):
                result |= 1 << (y * production.GRID_SIDE + x)
    return result


def build_report(path: Path) -> dict[str, Any]:
    document, case_bytes = _read_case(path)
    witnesses = _witnesses(document)
    source = _source_document(document, case_bytes, witnesses)

    terrain_map, profiles, profile_identity = production.load_profiles(
        ROOT / production.PROFILE_PATH,
    )
    classifier = contracts._config_hash("MattekarBiomeP1BOfflineClassifierV1", {
        "building_dilation_cells": production.BUILDING_DILATION_CELLS,
        "profile_identity_sha256": profile_identity.hex(),
        "road_dilation_cells": production.ROAD_DILATION_CELLS,
        "source_case_sha256": _sha(case_bytes).hex(),
        "witness_centers": [f"0x{word:04X}" for word in WITNESS_CENTERS],
    })
    recipe = contracts._config_hash("MattekarBiomeP1BOfflineRecipeV1", {
        "candidate_order": "landblock-zone-layer-species-placement-key",
        "exclusion_first": True,
        "revision": 1,
    })
    producer = contracts._config_hash("MattekarBiomeP1BOfflineProducerV1", {
        "production_functions": [
            "build_exclusion_for_centers", "build_dressing_for_centers",
        ],
        "revision": 1,
    })
    acbr = production.build_acbr(
        ROOT / production.CLEARANCE_PATH, source.data_sha256, classifier, recipe, producer,
    )
    acbo = production.build_acbo(source)
    water_hash = bytes.fromhex(contracts.ACWM_PRODUCTION_IDENTITY)
    acbx, cell_states, block_status = production.build_exclusion_for_centers(
        source, terrain_map, {}, acbr, acbo, water_hash, classifier, recipe, producer,
        proof_centers=WITNESS_CENTERS,
    )
    acbd, _, _, coverage_summary = production.build_dressing_for_centers(
        source, profiles, acbr, acbo, acbx, water_hash, classifier, recipe, producer,
        cell_states, block_status, proof_centers=WITNESS_CENTERS,
    )
    contracts.validate_semantics(
        {"ACBR": acbr, "ACBO": acbo, "ACBX": acbx, "ACBD": acbd},
        accepted_water_identity=water_hash,
    )
    parsed_acbd = contracts.parse_artifact(acbd, "ACBD")
    coverage_rows = contracts._records(parsed_acbd, 4, contracts.COVERAGE_RECORD)
    coverage_by_word = {row[0]: row for row in coverage_rows}
    placement_rows = contracts._records(parsed_acbd, 2, contracts.PLACEMENT_RECORD)
    for row in placement_rows:
        word, x, y = row[2], row[4], row[5]
        if cell_states[(word, x, y)].exclusion_bits:
            _fail(f"0x{word:04X} accepted a placement in an excluded cell")

    centers: list[dict[str, Any]] = []
    for word in WITNESS_CENTERS:
        expected = witnesses[word]
        actual = {
            "road_clearance": _mask_from_cells(
                cell_states, word, contracts.MaskClass.ROAD,
            ),
            "static_footprint": _mask_from_cells(
                cell_states, word, contracts.MaskClass.STATIC,
            ),
            "building_clearance": _mask_from_cells(
                cell_states, word, contracts.MaskClass.SEMANTIC,
            ),
            "exclusion": _mask_from_cells(cell_states, word, None),
        }
        for name, value in actual.items():
            if value != expected[name]:
                _fail(
                    f"0x{word:04X} production {name} does not match source evidence: "
                    f"0x{value:016X} != 0x{expected[name]:016X}"
                )
        coverage = coverage_by_word[word]
        accepted_count = coverage[3] + coverage[4]
        suppressed_count = coverage[2] + coverage[5]
        if (
            coverage[1] <= 0 or accepted_count <= 0 or suppressed_count <= 0
            or accepted_count + suppressed_count != coverage[1]
            or coverage[6] != 0
        ):
            _fail(f"0x{word:04X} did not exercise bounded pre-admission suppression")
        centers.append({
            "accepted_candidate_count": accepted_count,
            "building_clearance_mask_hex": f"0x{actual['building_clearance']:016X}",
            "candidate_count": coverage[1],
            "deliberately_sparse": coverage[5],
            "exclusion_mask_hex": f"0x{actual['exclusion']:016X}",
            "exclusion_rejected": coverage[2],
            "landblock": f"0x{word:04X}",
            "road_clearance_mask_hex": f"0x{actual['road_clearance']:016X}",
            "static_footprint_mask_hex": f"0x{actual['static_footprint']:016X}",
            "status": contracts.BlockStatus(block_status[word]).name,
            "suppressed_candidate_count": suppressed_count,
        })

    report: dict[str, Any] = {
        "accepted_artifacts_rewritten": False,
        "replay_artifacts": {
            "ACBD": {"bytes": len(acbd), "sha256": _sha(acbd).hex()},
            "ACBR": {"bytes": len(acbr), "sha256": _sha(acbr).hex()},
            "ACBO": {"bytes": len(acbo), "sha256": _sha(acbo).hex()},
            "ACBX": {"bytes": len(acbx), "sha256": _sha(acbx).hex()},
        },
        "centers": centers,
        "closeout_scope": "offline-production-path-road-static-building-center-acceptance",
        "production_path": [
            "build_exclusion_for_centers", "build_dressing_for_centers",
            "validate_semantics",
        ],
        "replay_inputs": {
            "acwm_identity_binding": "nominal-contract-allow-list-only",
            "heights_cm": "synthetic-zero",
            "ring_source_masks": "synthetic-empty-no-retail-ring-masks-in-case",
            "source_masks": "retail-case-road-static-building-centers",
            "terrain": (
                "synthetic-uniform-encoded-terrain-word-4-type-1-profile-temperate"
            ),
            "water": "absent-no-acwm-cells-consulted",
        },
        "runtime_ownership": "not-landed",
        "schema": SCHEMA,
        "semantic_boundary": {
            "evidence_mode": "scope-declaration-not-per-placement-verification",
            "review_required_before_exact_acbr": list(REVIEW_REQUIRED),
            "static_object_policy": "unknown-pending-reviewed-gameplay-identity",
        },
        "source_case": {
            "retail_input_sha256": document["retail_source"]["input_sha256"],
            "retail_producer_revision": document["retail_source"]["producer_revision"],
            "sha256": _sha(case_bytes).hex(),
        },
        "summary": {
            "candidate_count": coverage_summary["candidate_count"],
            "center_count": len(centers),
            "deliberately_sparse": coverage_summary["deliberately_sparse"],
            "exclusion_rejected": coverage_summary["exclusion_rejected"],
            "failed_blocks": coverage_summary["failed_blocks"],
            "placement_count": len(placement_rows),
            "retail_source_placement_projection_row_count": document["retail_source"][
                "placement_projection_row_count"
            ],
        },
    }
    report["report_identity_sha256"] = _sha(_canonical(report)).hex()
    return report


def write_report(case: Path, output: Path) -> dict[str, Any]:
    report = build_report(case)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(_pretty(report))
    return report


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    report = write_report(args.case, args.output)
    print(json.dumps(report, ensure_ascii=True, sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
