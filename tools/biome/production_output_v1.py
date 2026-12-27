"""Top-level production orchestration and report writer (see production_v1)."""
from __future__ import annotations

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401
from tools.biome.production_source_v1 import *  # noqa: F401,F403
from tools.biome.production_source_v1 import _DEFAULT_EXPECTED_SOURCE_STREAM  # noqa: F401
from tools.biome.production_artifacts_v1 import *  # noqa: F401,F403
from tools.biome.production_classify_v1 import *  # noqa: F401,F403
from tools.biome.production_classify_v1 import _components, _global_dry_shoreline_cells, _global_mask_cells, _validate_proof_centers  # noqa: F401
from tools.biome.production_dressing_v1 import *  # noqa: F401,F403
from tools.biome.production_dressing_v1 import _validate_previous  # noqa: F401


def _build_classifier_config(profile_identity, scenery, scenery_footprints):
    classifier_config: dict[str, Any] = {
        "building_dilation_cells": BUILDING_DILATION_CELLS,
        "cell_terrain_policy": "four-corner-conservative-union",
        "connectivity": "four-neighbor-equal-profile-class",
        "profile_identity_sha256": profile_identity.hex(),
        "proof_centers": [f"0x{word:04X}" for word in PROOF_CENTERS],
        "revision": 2,
        "road_dilation_cells": ROAD_DILATION_CELLS,
        "shoreline_dilation_cells": SHORELINE_DILATION_CELLS,
        "static_dilation_cells": STATIC_DILATION_CELLS,
        "unknown_policy": "Unclassified-no-added-placement",
    }
    if scenery_footprints is not None:
        classifier_config.update({
            "scenery_footprint_input_sha256": scenery.input_sha256.hex(),
            "scenery_footprint_report_sha256": scenery.report_sha256.hex(),
        })
    return classifier_config


def _build_recipe_config(terrain_control):
    recipe_config = {
        # 2: Holtburg's ground cover moved to the world tiers and its region file (ADR 0049).
        "holtburg_composition_revision": 2,
        # 3: Hand-placed volcanic rock formations retired (#9829); world volcanic kits stay procedural.
        "corner_props_revision": 3,
        "volcanic_wall_revision": volcanic_wall.REVISION,
        "volcanic_wall_import_scale": volcanic_wall.IMPORT_SCALE,
        "candidate_order": "landblock-zone-layer-species-placement-key",
        "exclusion_first": True,
        "desert_height_policy": "exact-source-triangle-split-all-rows",
        "desert_slope_policies": [
            {
                "alignment": alignment,
                "max_gradient_q16": max_gradient_q16,
                "max_slope_degrees": max_slope_degrees,
                "species": species,
            }
            for species, (alignment, max_slope_degrees, max_gradient_q16)
            in sorted(DESERT_SLOPE_POLICIES.items())
        ],
        "desert_surface_support_policies": [
            {
                "maximum_gap_cm": maximum_gap_cm,
                "species": species,
                "support_radius_cm": support_radius_cm,
            }
            for species, (support_radius_cm, maximum_gap_cm)
            in sorted(DESERT_SURFACE_SUPPORT_POLICIES.items())
        ],
        "desert_surface_support_ring_q16": [
            [x_q16, y_q16] for x_q16, y_q16 in SURFACE_SUPPORT_RING_Q16
        ],
        "desert_surface_support_interior_policy": (
            "terrain-grid-vertices-inside-scaled-radius"
        ),
        "meso_admission": "candidate-sha256-first-byte-less-than-64",
        "micro_admission": "one-stratified-candidate-per-supported-cell",
        "revision": RECIPE_REVISION,
    }
    if terrain_control is not None:
        recipe_config.update({
            "terrain_control_sha256": terrain_control.identity.hex(),
            "snow_corner_revision": snow_corner.REVISION,
            "snow_corner_radii_cm": snow_corner.RADII_CM,
            "snow_corner_slope_degrees": snow_corner.SLOPE_DEGREES,
        })
    return recipe_config


def _build_producer_config(source):
    producer_config = {
        "extractor_sha256": source.extractor_sha256.hex(),
        "projection_revision": source.projection_revision,
        "revision": PRODUCER_REVISION,
        "source": "datpipe-biome-production-source-v1",
    }
    return producer_config


def _validate_species_bindings(profiles, acbd):
    species_bindings = _load_object(
        SPECIES_BINDINGS_PATH, MAX_PREVIOUS_REPORT_BYTES)
    if (
        set(species_bindings) != {"records", "revision", "schema", "source", "omitted_species"}
        or species_bindings.get("schema") != "mattekar.biome-species-bindings.v1"
        or species_bindings.get("revision") != 1
        or not isinstance(species_bindings.get("source"), str)
        or not species_bindings["source"]
        or not isinstance(species_bindings.get("records"), list)
    ):
        _fail("biome species binding document is invalid")
    species_rows = species_bindings["records"]
    profile_species = {
        profile[layer]
        for profile in profiles.values()
        for layer in ("micro_species", "meso_species")
    }
    omitted = species_bindings.get("omitted_species")
    if (not isinstance(omitted, list)
            or any(not isinstance(key, str) for key in omitted)
            or len(omitted) != len(set(omitted)) or not set(omitted) <= profile_species):
        _fail("biome species omissions are invalid")
    restored_species = profile_species - set(omitted)
    remastered_variant_species = {
        *snow_corner.SPECIES, *volcanic_corner.SPECIES, *volcanic_wall.SPECIES,
        *holtburg.SPECIES, *holtburg.GRASSES, *holtburg.AUTHORED_SPECIES, *holtburg_outcrops.SPECIES}
    emitted_species = profile_species | remastered_variant_species
    seen_species: set[str] = set()
    for row in species_rows:
        if (
            not isinstance(row, dict)
            or set(row) != {"cast_shadow", "lod_policy", "setup_did", "species_key"}
            or not isinstance(row.get("cast_shadow"), bool)
            or not isinstance(row.get("lod_policy"), str)
            or not row["lod_policy"]
            or not isinstance(row.get("species_key"), str)
            or not isinstance(row.get("setup_did"), str)
        ):
            _fail("biome species binding row is invalid")
        try:
            setup_did = int(row["setup_did"], 16)
        except ValueError as error:
            raise ProductionError("biome species Setup DID is invalid") from error
        if (
            row["species_key"] in seen_species
            or row["species_key"] not in restored_species
            or not 0x02000000 <= setup_did <= 0x02FFFFFF
            or f"0x{setup_did:08X}" != row["setup_did"]
            or setup_did not in SOURCE_BOUND_SPECIES_SETUPS
        ):
            _fail("biome species binding is duplicate, unrequired, or outside the reviewed source bounds")
        seen_species.add(row["species_key"])
    if seen_species != restored_species:
        _fail("biome species bindings and declared omissions do not close every profile species")
    parsed_acbd = contracts.parse_artifact(acbd, "ACBD")
    key_section = next(section for section in parsed_acbd.sections if section.kind == 3)
    emitted_keys = contracts._parse_key_table(key_section.payload, key_section.count)
    for placement in contracts._records(
            parsed_acbd, 2, contracts.PLACEMENT_RECORD):
        species = emitted_keys[placement[10]].decode("ascii")
        b_remastered_only = bool(
            placement[27] & PLACEMENT_FLAG_REMASTERED_ONLY)
        if species not in emitted_species:
            _fail("biome placement emitted a species outside the configured closure")
        if species in remastered_variant_species and not b_remastered_only:
            _fail("Remastered variant species escaped its admission gate")
        if not b_remastered_only and species not in profile_species:
            _fail("Restored-admitted placement lacks a source-bound species or declared omission")
    return species_bindings, species_rows


def write_output(
    source_path: Path,
    water_path: Path,
    output: Path,
    *,
    previous_report: Path | None = None,
    scenery_footprints: Path | None = None,
    terrain_control_path: Path | None = None,
    provider_inputs: bool = False,
    workers: int = 1,
) -> dict[str, Any]:
    started = time.perf_counter()
    # Setup exports the player's DATs. The reader still verifies payload integrity,
    # the extractor and the proof rings, including flagged rows for missing terrain.
    source = read_source(
        source_path,
        expected_stream=None if provider_inputs else _DEFAULT_EXPECTED_SOURCE_STREAM,
    )
    source_stream_hash = source.data_sha256
    scenery = (
        read_scenery_footprints(scenery_footprints)
        if scenery_footprints is not None
        else SceneryFootprints(
            {}, {}, frozenset(), {}, contracts.ZERO_HASH, contracts.ZERO_HASH,
        )
    )
    terrain_control = (
        read_terrain_control(terrain_control_path)
        if terrain_control_path is not None else None
    )
    if terrain_control is not None and scenery_footprints is None:
        _fail("temperate coverage baking requires scene/scenery footprint evidence")
    if terrain_control is not None:
        production_input = _sha(
            b"MattekarBiomeProductionInputsV2\0" + source_stream_hash
            + scenery.report_sha256 + terrain_control.identity
        )
        source = replace(source, data_sha256=production_input)
    elif scenery_footprints is not None:
        production_input = _sha(
            b"MattekarBiomeProductionInputsV1\0" + source_stream_hash
            + scenery.report_sha256
        )
        source = replace(source, data_sha256=production_input)
    terrain_map, profiles, profile_identity = load_profiles(ROOT / PROFILE_PATH)
    classifier_config = _build_classifier_config(
        profile_identity, scenery, scenery_footprints)
    recipe_config = _build_recipe_config(terrain_control)
    producer_config = _build_producer_config(source)
    classifier = contracts._config_hash(
        "MattekarBiomeProductionClassifierV1", classifier_config,
    )
    recipe = contracts._config_hash("MattekarBiomeProductionRecipeV1", recipe_config)
    producer = contracts._config_hash("MattekarBiomeProductionProducerV1", producer_config)
    acbr = build_acbr(
        PROVIDER_CLEARANCE_PATH if provider_inputs else CLEARANCE_PATH,
        source.data_sha256, classifier, recipe, producer,
    )
    acbo = build_acbo(source)
    water_cells, water_hash = read_water_cells(water_path, allow_custom_source=provider_inputs)
    acbx, cell_states, block_status = build_exclusion(
        source, terrain_map, water_cells, acbr, acbo, water_hash,
        classifier, recipe, producer, scenery.masks, scenery.failed_words,
    )
    acbd, profile_counts, placement_ids, coverage_summary = build_dressing(
        source, profiles, acbr, acbo, acbx, water_hash, classifier, recipe,
        producer, cell_states, block_status, scenery, terrain_control, workers=workers,
      )
    blobs = {"ACBR": acbr, "ACBO": acbo, "ACBX": acbx, "ACBD": acbd}
    semantics = contracts.validate_semantics(
        blobs, accepted_water_identity=water_hash,
    )
    elapsed = time.perf_counter() - started
    if elapsed > 1800:
        _fail("biome generation exceeds the 1800-second safety cap")
    if sum(len(value) for value in blobs.values()) > contracts.MAX_FILE_BYTES:
        _fail("biome artifact group exceeds the 512 MiB safety cap")

    current_identities = sorted(
        [source.blocks[word].digest.hex() for word in PROOF_CENTERS]
        + placement_ids
        + ([scenery.report_sha256.hex()] if scenery_footprints is not None else [])
    )
    regeneration = {
        "added_count": len(current_identities),
        "removed_count": 0,
        "unchanged_count": 0,
        "previous": "none-first-production-generation",
    }
    if previous_report is not None:
        previous = _load_object(previous_report, MAX_PREVIOUS_REPORT_BYTES)
        _validate_previous(
            previous, source_stream_hash.hex(), source.data_sha256.hex(), water_hash.hex(),
        )
        old = set(previous["production"]["identity_records"])
        new = set(current_identities)
        regeneration = {
            "added_count": len(new - old),
            "removed_count": len(old - new),
            "unchanged_count": len(old & new),
            "previous": previous["report_identity_sha256"],
        }

    dry_shoreline_profiles: dict[str, int] = {}
    for cell in cell_states.values():
        if cell.dry_shoreline:
            dry_shoreline_profiles[cell.profile] = (
                dry_shoreline_profiles.get(cell.profile, 0) + 1
            )
    production = {
        "acwm_sha256": water_hash.hex(),
        "artifact_bytes": {name: len(value) for name, value in sorted(blobs.items())},
        "artifact_sha256": {name: _sha(value).hex() for name, value in sorted(blobs.items())},
        "block_status": {
            f"0x{word:04X}": contracts.BlockStatus(status).name
            for word, status in sorted(block_status.items())
        },
        "classifier_config_sha256": classifier.hex(),
        "identity_records": current_identities,
        "mesh_bound_count": len(source.bounds),
        "profile_cell_counts": dict(sorted(profile_counts.items())),
        "dry_shoreline_cell_count": sum(
            cell.dry_shoreline for cell in cell_states.values()
        ),
        "dry_shoreline_profile_counts": dict(sorted(dry_shoreline_profiles.items())),
        "production_status": (
            "offline-production-with-v3-scene-scenery-terrain-control-and-dry-shoreline-clearance"
            if terrain_control is not None
            else "offline-production-with-v3-scene-scenery-and-dry-shoreline-clearance"
            if scenery_footprints is not None
            else "offline-production-with-p1b-dry-shoreline-clearance"
        ),
        "proof_centers": [f"0x{word:04X}" for word in PROOF_CENTERS],
        "recipe_config_sha256": recipe.hex(),
        "regeneration_report": regeneration,
        "semantic_counts": semantics,
        "source_block_count": len(source.blocks),
        "source_stream_sha256": source_stream_hash.hex(),
        "production_input_sha256": source.data_sha256.hex(),
        "terrain_control_sha256": (
            terrain_control.identity.hex() if terrain_control is not None else None
        ),
        "scenery_footprint_input_sha256": scenery.input_sha256.hex(),
        "scenery_footprint_report_sha256": scenery.report_sha256.hex(),
        "scenery_footprint_failed_blocks": [
            f"0x{word:04X}" for word in sorted(scenery.failed_words)
        ],
        "scenery_footprint_cell_count": sum(
            mask.bit_count() for mask in scenery.masks.values()
        ),
        "scenery_fine_footprint_counts": {
            str(side): sum(mask.bit_count() for mask in rows.values())
            for side, rows in sorted(scenery.fine_masks.items())
        },
        "static_clearance_policy": (
            "transformed-current-tree-scene-and-scenery-certified-footprints"
            if scenery_footprints is not None
            else "transformed-source-triangle-footprints"
        ),
        "shoreline_clearance_policy": "ACWM-water-one-cell-dry-side-dilation",
        "unsupported_runtime_scope": [
            "not-modelled-by-this-offline-producer: ADR0028 runtime resolution",
            "not-modelled-by-this-offline-producer: HISM realization",
            "not-modelled-by-this-offline-producer: dynamic object culling and teleport reveal",
            "not-modelled-by-this-offline-producer: dynamic runtime object observation",
            "not-modelled-by-this-offline-producer: weather snow wind and contact response",
        ],
    }
    species_bindings = None
    species_rows: list[dict[str, Any]] = []
    if provider_inputs:
        species_bindings, species_rows = _validate_species_bindings(profiles, acbd)

    output.mkdir(parents=True, exist_ok=True)
    source_coverage: dict[str, Any] = {
        "building_footprint_cell_count": sum(
            block.building_mask.bit_count() for block in source.blocks.values()
        ),
        "mesh_bound_count": len(source.bounds),
        "raw_water_cell_count": sum(
            block.raw_water_mask.bit_count() for block in source.blocks.values()
        ),
        "road_cell_count": sum(
            block.road_mask.bit_count() for block in source.blocks.values()
        ),
        "schema": "mattekar.biome-source-coverage.v1",
        "source_block_count": len(source.blocks),
        "source_stream_sha256": source_stream_hash.hex(),
        "production_input_sha256": source.data_sha256.hex(),
        "scenery_footprint_cell_count": production["scenery_footprint_cell_count"],
        "scenery_footprint_report_sha256": scenery.report_sha256.hex(),
        "static_footprint_cell_count": sum(
            block.static_mask.bit_count() for block in source.blocks.values()
        ),
    }
    source_coverage["report_identity_sha256"] = _sha(_canonical(source_coverage)).hex()
    authored_coverage: dict[str, Any] = {
        "acwm_sha256": water_hash.hex(),
        "block_status": production["block_status"],
        "classifier_config_sha256": classifier.hex(),
        "counts": coverage_summary,
        "profile_cell_counts": production["profile_cell_counts"],
        "recipe_config_sha256": recipe.hex(),
        "schema": "mattekar.biome-authored-coverage.v1",
    }
    authored_coverage["report_identity_sha256"] = _sha(_canonical(authored_coverage)).hex()
    source_coverage_path = output / "source_coverage_v1.json"
    authored_coverage_path = output / "authored_coverage_v1.json"
    source_coverage_path.write_bytes(_pretty(source_coverage))
    authored_coverage_path.write_bytes(_pretty(authored_coverage))
    paths = ARTIFACT_PATHS
    for name, data in blobs.items():
        (output / paths[name]).write_bytes(data)
    species_path = None
    if species_bindings is not None:
        species_path = output / "biome_species_bindings.json"
        species_path.write_bytes(_pretty(species_bindings))
    report: dict[str, Any] = {
        "artifacts": {
            name: {"bytes": len(data), "path": paths[name], "sha256": _sha(data).hex()}
            for name, data in sorted(blobs.items())
        },
        "coverage_reports": {
            "authored": {
                "path": authored_coverage_path.name,
                "report_identity_sha256": authored_coverage["report_identity_sha256"],
                "sha256": _sha(authored_coverage_path.read_bytes()).hex(),
            },
            "source": {
                "path": source_coverage_path.name,
                "report_identity_sha256": source_coverage["report_identity_sha256"],
                "sha256": _sha(source_coverage_path.read_bytes()).hex(),
            },
        },
        **({
            "species_bindings": {
                "count": len(species_rows),
                "path": species_path.name,
                "sha256": _sha(species_path.read_bytes()).hex(),
            },
        } if species_path is not None else {}),
        "production": production,
        "schema": SCHEMA,
        "source_path": source_path.name,
          "scenery_footprints_path": (
              scenery_footprints.name if scenery_footprints is not None else None
          ),
          "terrain_control_path": (
              terrain_control_path.name if terrain_control_path is not None else None
          ),
        "water_path": water_path.name,
    }
    report["report_identity_sha256"] = _sha(_canonical(report)).hex()
    (output / "production_report_v1.json").write_bytes(_pretty(report))
    return report
