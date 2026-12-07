"""ACBD dressing builder and previous-report validation (see production_v1)."""
from __future__ import annotations

from concurrent.futures import ProcessPoolExecutor as _ProcessPoolExecutor
from dataclasses import dataclass as _dataclass
import os as _os
import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401
from tools.biome.production_classify_v1 import *  # noqa: F401,F403
from tools.biome.production_classify_v1 import _components, _global_dry_shoreline_cells, _global_mask_cells, _validate_proof_centers  # noqa: F401
from tools.biome.production_geometry_v1 import *  # noqa: F401,F403
from tools.biome.production_geometry_v1 import _bilinear_position_height, _cell_height, _circle_intersects_cell, _desert_surface_footprint_maximum_gap_numerator, _desert_surface_footprint_supported, _desert_surface_orientation, _mul_q16_round, _point_within_capsule, _position_height, _surface_orientation, _surface_support_sample_offsets, _terrain_gradient, _terrain_split, _wrapped_position_height  # noqa: F401
from tools.biome.production_temperate_v1 import *  # noqa: F401,F403
from tools.biome.production_temperate_v1 import _bank_neighbours_present, _coverage_road_masked, _coverage_water_bank_masked, _fract, _temperate_apply_contrast, _temperate_bank_disc, _temperate_control_sample, _temperate_control_sample_uncached, _temperate_coverage_hash01, _temperate_coverage_masked, _temperate_coverage_noise, _temperate_noise2d, _temperate_terrain_type_coverage, _temperate_value_hash, _temperate_water_bank_plane, _temperate_water_within_bank  # noqa: F401


# Worker processes for the per-landblock dressing (issue #1668); more than four only add
# start-up time and the memory of another terrain-control copy.
DEFAULT_DRESSING_WORKERS = max(1, min(4, (_os.cpu_count() or 1) - 1))


@_dataclass(frozen=True)
class _DressingContext:
    """Everything one landblock's dressing reads; pickled once into each worker."""
    source: SourceDocument
    profiles: dict[str, dict[str, Any]]
    cell_states: dict[tuple[int, int, int], CellState]
    block_status: dict[int, int]
    key_indices: dict[str, int]
    key_bytes: list[bytes]
    fine_scenery_masks_by_side: dict[int, dict[int, int]] | None
    terrain_control: TerrainControl | None
    wall_samples: list[dict[str, Any]]


@_dataclass(frozen=True)
class _BlockDressing:
    status: int
    placements: list[list[Any]]
    candidate_count: int
    rejected_count: int
    sparse_count: int
    profile_counts: dict[str, int]


_WORKER_CONTEXT: _DressingContext | None = None


def _init_dressing_worker(context: _DressingContext) -> None:
    global _WORKER_CONTEXT
    _WORKER_CONTEXT = context


def _dress_block_in_worker(word: int) -> _BlockDressing:
    return _dress_block(_WORKER_CONTEXT, word)


def _dress_blocks(
    context: _DressingContext, words: tuple[int, ...], workers: int,
) -> list[_BlockDressing]:
    """Each word's dressing, in `words` order; byte-identical however many workers run it."""
    workers = min(workers, len(words))
    if workers <= 1:
        return [_dress_block(context, word) for word in words]
    with _ProcessPoolExecutor(
        max_workers=workers, initializer=_init_dressing_worker, initargs=(context,),
    ) as executor:
        futures = {word: executor.submit(_dress_block_in_worker, word) for word in words}
        return [futures[word].result() for word in words]


def _dress_block(context: _DressingContext, word: int) -> _BlockDressing:
    """One proof center's placements (in placement-key order) and coverage counts."""
    source, profiles, cell_states = context.source, context.profiles, context.cell_states
    key_indices, key_bytes = context.key_indices, context.key_bytes
    fine_scenery_masks_by_side = context.fine_scenery_masks_by_side
    terrain_control, wall_samples = context.terrain_control, context.wall_samples
    profile_counts: dict[str, int] = {}
    candidate_count = 0
    rejected_count = 0
    sparse_count = 0
    block_placements: list[list[Any]] = []
    status = context.block_status[word]
    if status != contracts.BlockStatus.COMPLETE:
        dressing_status = contracts.BlockStatus.FAILED_EMPTY
    else:
        dressing_status = contracts.BlockStatus.COMPLETE
        for y in range(8):
            for x in range(8):
                cell = cell_states[(word, x, y)]
                profile_counts[cell.profile] = profile_counts.get(cell.profile, 0) + 1
                # The new study has no accepted legacy dressing. Only its exact
                # Remastered kit is added below; Restored remains source-only here.
                if word in volcanic_corner.LANDBLOCKS or word in volcanic_wall.LANDBLOCKS:
                    candidate_count += 1
                    sparse_count += 1
                    continue
                profile = profiles.get(cell.profile)
                if profile is None:
                    candidate_count += 1
                    sparse_count += 1
                    continue
                seed = contracts._domain_hash(
                    "MattekarBiomeCandidateV1", EXPECTED_SOURCE, cell.zone_id,
                    struct.pack("<IHH", word, x, y),
                )
                layers = [(
                    contracts.Layer.MICRO, profile["micro_species"],
                    contracts.ResponseClass.MICRO_AGGREGATE,
                    PLACEMENT_FLAG_REQUIRED,
                )]
                if seed[0] < 64:
                    layers.append((
                        contracts.Layer.MESO, profile["meso_species"],
                        contracts.ResponseClass.MESO_PLACEMENT, 0,
                    ))
                candidate_count += len(layers)
                if cell.exclusion_bits:
                    rejected_count += len(layers)
                    continue
                for layer, species, response, flags in layers:
                    layer_seed = contracts._domain_hash(
                        "MattekarBiomePlacementCandidateV1", seed,
                        struct.pack("<I", layer), species.encode("ascii"),
                    )
                    salt = int.from_bytes(layer_seed[:8], "little")
                    x_cm = x * CELL_CENTIMETERS + 1200
                    y_cm = y * CELL_CENTIMETERS + 1200
                    scale_value = 0.8 + layer_seed[8] / 255.0 * 0.4
                    scale = contracts._q16_16(scale_value)
                    yaw = contracts._turn_i16(
                        int.from_bytes(layer_seed[9:11], "little") / 65536.0 - 0.5
                    )
                    desert_row = cell.profile == "profile/desert"
                    pitch = 0
                    roll = 0
                    if desert_row:
                        orientation = _desert_surface_orientation(
                            source.blocks[word], x_cm, y_cm, species,
                        )
                        if (orientation is None or not _desert_surface_footprint_supported(
                                source.blocks, word, x_cm, y_cm, species, scale)):
                            sparse_count += 1
                            continue
                        pitch, roll = orientation
                    z_cm = (
                        _position_height(source.blocks[word], x_cm, y_cm)
                        if desert_row
                        else _cell_height(source.blocks[word], x, y)
                    )
                    row_recipe_revision = (
                        RECIPE_REVISION if desert_row else LEGACY_RECIPE_REVISION
                    )
                    preimage = contracts._placement_preimage(
                        EXPECTED_SOURCE, cell.zone_id, word, layer, x, y, 0, salt,
                        cell.profile.encode("ascii"), species.encode("ascii"),
                        x_cm, y_cm, z_cm, scale, yaw, pitch, roll, PROFILE_REVISION,
                        1, row_recipe_revision, PRODUCER_REVISION, SCHEMA_REVISION,
                    )
                    placement_key = contracts._placement_key(preimage)
                    block_placements.append([
                        EXPECTED_SOURCE, cell.zone_id, word, layer, x, y, 0, 0, salt,
                        key_indices[cell.profile], key_indices[species], x_cm, y_cm,
                        z_cm, scale, yaw, pitch, roll, 0, PROFILE_REVISION, 1,
                        row_recipe_revision, PRODUCER_REVISION, SCHEMA_REVISION,
                        placement_key, contracts._quality_rank(placement_key), response,
                        flags,
                    ])
        # ADR 0049 P4: Remastered ground cover is the world tiers steered by region files. A
        # corner keeps only its feature-anchored props: Holtburg's outcrop, the approved
        # volcanic formation and the caldera's authored ledges.
        mask = (fine_scenery_masks_by_side or {}).get(128, {}).get(word)
        props = (
            (word == holtburg_outcrops.WORD, "Holtburg outcrop",
             lambda: holtburg_outcrops.build_rows(source, cell_states, terrain_control, mask, key_indices)),
            (word in volcanic_wall.LANDBLOCKS, "volcanic ledges",
             lambda: volcanic_wall.build_rows(source, cell_states, mask, key_indices, word, wall_samples)),
            (word in volcanic_corner.LANDBLOCKS, "volcanic formation",
             lambda: volcanic_corner.build_rows(source, cell_states, terrain_control, mask, key_indices, word)),
        )
        for applies, name, build in props:
            if not applies or terrain_control is None:
                continue
            if mask is None:
                _fail(f"{name} in 0x{word:04X} requires the 128x128 scenery mask")
            prop_rows = build()
            candidate_count += len(prop_rows)
            block_placements.extend(prop_rows)
        block_placements.sort(
            key=lambda row: contracts._placement_sort_key(row, key_bytes)
        )
    return _BlockDressing(
        dressing_status, block_placements, candidate_count, rejected_count, sparse_count,
        profile_counts)


def build_dressing_for_centers(
    source: SourceDocument,
    profiles: dict[str, dict[str, Any]],
    acbr: bytes,
    acbo: bytes,
    acbx: bytes,
    water_hash: bytes,
    classifier: bytes,
    recipe: bytes,
    producer: bytes,
    cell_states: dict[tuple[int, int, int], CellState],
    block_status: dict[int, int],
    *,
    proof_centers: tuple[int, ...],
    fine_scenery_masks_by_side: dict[int, dict[int, int]] | None = None,
    terrain_control: TerrainControl | None = None,
    workers: int = 1,
) -> tuple[bytes, dict[str, int], list[str], dict[str, int]]:
    _validate_proof_centers(source, proof_centers)
    if set(block_status) != set(proof_centers):
        _fail("dressing proof centers do not match the exclusion block status")
    keys = {
        "profile/unknown", "profile/settlement",
        *snow_corner.SPECIES, *holtburg.SPECIES, *holtburg.GRASSES, *holtburg.AUTHORED_SPECIES,
        *holtburg_outcrops.SPECIES, *volcanic_corner.SPECIES, *volcanic_wall.SPECIES,
    }
    for key, row in profiles.items():
        keys.update((key, row["micro_species"], row["meso_species"]))
    sorted_keys = sorted(keys)
    key_payload, key_indices = contracts._key_table(sorted_keys)
    key_bytes = [key.encode("ascii") for key in sorted_keys]
    placements: list[list[Any]] = []
    blocks: list[list[Any]] = []
    coverage: list[list[Any]] = []
    profile_counts: dict[str, int] = {key: 0 for key in sorted_keys if key.startswith("profile/")}
    placement_identities: list[str] = []
    wall_samples = volcanic_wall.ledge_samples(source) if terrain_control else []

    context = _DressingContext(
        source, profiles, cell_states, block_status, key_indices, key_bytes,
        fine_scenery_masks_by_side, terrain_control, wall_samples)
    for word, block in zip(proof_centers, _dress_blocks(context, proof_centers, workers)):
        placement_start = len(placements)
        for profile, count in block.profile_counts.items():
            profile_counts[profile] += count
        placements.extend(block.placements)
        placement_identities.extend(row[24].hex() for row in block.placements)
        payload = contracts._pack(block.placements, contracts.PLACEMENT_RECORD)
        blocks.append([
            word, block.status,
            contracts._domain_hash(
                "MattekarBiomeDressingBlockV1", EXPECTED_SOURCE,
                struct.pack("<I", word),
            ),
            placement_start, len(block.placements), len(coverage), 0, _sha(payload),
        ])
        coverage.append([
            word, block.candidate_count, block.rejected_count,
            sum(row[3] == contracts.Layer.MICRO for row in block.placements),
            sum(row[3] == contracts.Layer.MESO for row in block.placements),
            block.sparse_count,
            1 if block.status == contracts.BlockStatus.FAILED_EMPTY else 0, 0,
        ])

    identities = contracts.Identities(
        EXPECTED_SOURCE, source.data_sha256, _sha(acbr), _sha(acbo), water_hash,
        _sha(acbx), classifier, recipe, producer,
    )
    artifact = contracts.build_artifact("ACBD", identities, [
        contracts.Section(
            1, contracts._pack(blocks, contracts.DRESSING_BLOCK),
            len(blocks), contracts.DRESSING_BLOCK.size,
        ),
        contracts.Section(
            2, contracts._pack(placements, contracts.PLACEMENT_RECORD),
            len(placements), contracts.PLACEMENT_RECORD.size,
        ),
        contracts.Section(3, key_payload, len(sorted_keys), 0),
        contracts.Section(
            4, contracts._pack(coverage, contracts.COVERAGE_RECORD),
            len(coverage), contracts.COVERAGE_RECORD.size,
        ),
    ])
    coverage_summary = {
        "accepted_meso": sum(row[4] for row in coverage),
        "accepted_micro": sum(row[3] for row in coverage),
        "candidate_count": sum(row[1] for row in coverage),
        "deliberately_sparse": sum(row[5] for row in coverage),
        "exclusion_rejected": sum(row[2] for row in coverage),
        "failed_blocks": sum(row[6] for row in coverage),
    }
    return artifact, profile_counts, placement_identities, coverage_summary



def build_dressing(
    source: SourceDocument,
    profiles: dict[str, dict[str, Any]],
    acbr: bytes,
    acbo: bytes,
    acbx: bytes,
    water_hash: bytes,
    classifier: bytes,
    recipe: bytes,
    producer: bytes,
    cell_states: dict[tuple[int, int, int], CellState],
    block_status: dict[int, int],
    scenery: SceneryFootprints,
    terrain_control: TerrainControl | None = None,
    workers: int = 1,
) -> tuple[bytes, dict[str, int], list[str], dict[str, int]]:
      return build_dressing_for_centers(
        source, profiles, acbr, acbo, acbx, water_hash, classifier, recipe,
          producer, cell_states, block_status, proof_centers=PROOF_CENTERS,
          fine_scenery_masks_by_side=scenery.fine_masks,
            terrain_control=terrain_control,
            workers=workers,
      )


def _validate_previous(
    previous: dict[str, Any], source_sha: str, input_sha: str, water_sha: str,
) -> None:
    identity = previous.get("report_identity_sha256")
    if not isinstance(identity, str) or len(identity) != 64:
        _fail("previous production report identity is missing")
    basis = copy.deepcopy(previous)
    del basis["report_identity_sha256"]
    if _sha(_canonical(basis)).hex() != identity:
        _fail("previous production report identity does not reproduce")
    production = previous.get("production")
    if not isinstance(production, dict) or (
        production.get("source_stream_sha256") != source_sha
        or
        production.get(
            "production_input_sha256", production.get("source_stream_sha256")
        ) != input_sha
        or production.get("acwm_sha256") != water_sha
    ):
        _fail("previous production report belongs to another source generation")
