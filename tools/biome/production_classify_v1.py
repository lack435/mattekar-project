"""Coarse classification and ACBX exclusion builder (see production_v1)."""
from __future__ import annotations

import sys
from pathlib import Path as _Path
if str(_Path(__file__).resolve().parents[2]) not in sys.path:
    sys.path.insert(0, str(_Path(__file__).resolve().parents[2]))

from tools.biome.production_common_v1 import *  # noqa: F401,F403
from tools.biome.production_common_v1 import _canonical, _cell_vertices, _fail, _load_object, _load_signed_object, _pretty, _read_limited, _sha, _terrain_type  # noqa: F401


def _global_mask_cells(
    source: SourceDocument, attribute: str, dilation_cells: int,
) -> set[tuple[int, int]]:
    result: set[tuple[int, int]] = set()
    for word, block in source.blocks.items():
        mask = getattr(block, attribute)
        block_x = (word >> 8) * GRID_SIDE
        block_y = (word & 0xFF) * GRID_SIDE
        for y in range(GRID_SIDE):
            for x in range(GRID_SIDE):
                if not mask & (1 << (y * GRID_SIDE + x)):
                    continue
                for dy in range(-dilation_cells, dilation_cells + 1):
                    for dx in range(-dilation_cells, dilation_cells + 1):
                        result.add((block_x + x + dx, block_y + y + dy))
    return result


def coarse_classification_cells(
    source: SourceDocument,
    scenery_masks: dict[int, int] | None = None,
) -> tuple[set[tuple[int, int]], set[tuple[int, int]], set[tuple[int, int]]]:
    road_cells = _global_mask_cells(source, "road_mask", ROAD_DILATION_CELLS)
    static_cells = _global_mask_cells(
        source, "static_mask", STATIC_DILATION_CELLS,
    )
    for word, mask in (scenery_masks or {}).items():
        block_x = (word >> 8) * GRID_SIDE
        block_y = (word & 0xFF) * GRID_SIDE
        for y in range(GRID_SIDE):
            for x in range(GRID_SIDE):
                if mask & (1 << (y * GRID_SIDE + x)):
                    static_cells.add((block_x + x, block_y + y))
    semantic_cells = _global_mask_cells(
        source, "building_mask", BUILDING_DILATION_CELLS,
    )
    return road_cells, static_cells, semantic_cells


def _global_dry_shoreline_cells(
    water: dict[tuple[int, int, int], tuple[int, bool]],
) -> set[tuple[int, int]]:
    wet: set[tuple[int, int]] = set()
    for (word, x, y), (coverage, _bank) in water.items():
        if coverage <= 0:
            continue
        wet.add(((word >> 8) * GRID_SIDE + x, (word & 0xFF) * GRID_SIDE + y))
    expanded: set[tuple[int, int]] = set()
    for x, y in wet:
        for dy in range(-SHORELINE_DILATION_CELLS, SHORELINE_DILATION_CELLS + 1):
            for dx in range(-SHORELINE_DILATION_CELLS, SHORELINE_DILATION_CELLS + 1):
                expanded.add((x + dx, y + dy))
    return expanded - wet


def classify_block(
    block: SourceBlock,
    terrain_map: dict[int, str],
    water: dict[tuple[int, int, int], tuple[int, bool]],
    road_cells: set[tuple[int, int]],
    static_cells: set[tuple[int, int]],
    semantic_cells: set[tuple[int, int]],
    shoreline_cells: set[tuple[int, int]] | None = None,
) -> tuple[list[CellState], bool]:
    cells: list[CellState] = []
    incomplete = bool(block.flags)
    shoreline_cells = shoreline_cells or set()
    block_x = (block.word >> 8) * GRID_SIDE
    block_y = (block.word & 0xFF) * GRID_SIDE
    for y in range(8):
        for x in range(8):
            bit = 1 << (y * GRID_SIDE + x)
            global_cell = (block_x + x, block_y + y)
            road = global_cell in road_cells
            static = global_cell in static_cells
            semantic = global_cell in semantic_cells
            types = {_terrain_type(block.terrain[index]) for index in _cell_vertices(x, y)}
            profiles = {terrain_map.get(value, "profile/unknown") for value in types}
            if block.word in volcanic_wall.LANDBLOCKS and types <= volcanic_wall.TERRAIN_TYPES:
                profiles = {"profile/obsidian"}
            if road or semantic:
                profile = "profile/settlement"
            elif len(profiles) == 1:
                profile = next(iter(profiles))
            else:
                profile = "profile/unknown"
            coverage, bank = water.get((block.word, x, y), (0, False))
            dry_shoreline = not coverage and global_cell in shoreline_cells
            if block.raw_water_mask & bit and coverage == 0:
                incomplete = True
            bits = 0
            if road:
                bits |= 1 << contracts.MaskClass.ROAD
            if static:
                bits |= 1 << contracts.MaskClass.STATIC
            if coverage:
                bits |= 1 << contracts.MaskClass.WATER
            if bank or dry_shoreline:
                bits |= 1 << contracts.MaskClass.BANK
            if semantic:
                bits |= 1 << contracts.MaskClass.SEMANTIC
            cells.append(CellState(x, y, profile, bits, coverage, dry_shoreline))
    return cells, incomplete


def water_word_sets(
    water_cells: dict[tuple[int, int, int], tuple[int, bool]],
) -> tuple[set[int], set[int]]:
    """(the landblocks whose ACWM evidence is invalid, the landblocks ACWM covers with water)."""
    invalid = set(getattr(water_cells, "invalid_words", set()))
    covered = {word for (word, _x, _y), (coverage, _bank) in water_cells.items() if coverage}
    return invalid, covered


def exclusion_dependencies_incomplete(
    source: SourceDocument, word: int, water_words: tuple[set[int], set[int]],
) -> bool:
    """Whether a block's exclusion evidence fails closed through itself or its Moore ring: a
    flagged source block, invalid water evidence, or raw DAT water ACWM does not cover. ACBX
    and the town wear producer share this rule."""
    invalid, covered = water_words
    dependency_words = [word] + [
        neighbor for neighbor in contracts._neighbor_landblocks(word)
        if neighbor != contracts.WORLD_BOUNDARY_LANDBLOCK
    ]
    return any(
        source.blocks[neighbor].flags or neighbor in invalid
        or (source.blocks[neighbor].raw_water_mask and neighbor not in covered)
        for neighbor in dependency_words
    )


def _components(cells: list[CellState]) -> list[list[CellState]]:
    by_key = {(cell.x, cell.y): cell for cell in cells}
    remaining = set(by_key)
    result: list[list[CellState]] = []
    while remaining:
        seed = min(remaining, key=lambda item: (item[1], item[0]))
        profile = by_key[seed].profile
        stack = [seed]
        remaining.remove(seed)
        component: list[CellState] = []
        while stack:
            key = stack.pop()
            component.append(by_key[key])
            for neighbor in (
                (key[0] - 1, key[1]), (key[0] + 1, key[1]),
                (key[0], key[1] - 1), (key[0], key[1] + 1),
            ):
                if neighbor in remaining and by_key[neighbor].profile == profile:
                    remaining.remove(neighbor)
                    stack.append(neighbor)
        component.sort(key=lambda cell: (cell.y, cell.x))
        result.append(component)
    result.sort(key=lambda row: (row[0].y, row[0].x, row[0].profile))
    return result


def _validate_proof_centers(
    source: SourceDocument, proof_centers: tuple[int, ...],
) -> None:
    if not proof_centers or tuple(sorted(set(proof_centers))) != proof_centers:
        _fail("proof centers must be nonempty, unique, and sorted")
    for center in proof_centers:
        if (center >> 8) > 0xFE or (center & 0xFF) > 0xFE:
            _fail("proof centers must remain inside the retail world")
        if center not in source.blocks:
            _fail(f"proof center 0x{center:04X} is absent from the source")
        for neighbor in contracts._neighbor_landblocks(center):
            if (
                neighbor != contracts.WORLD_BOUNDARY_LANDBLOCK
                and neighbor not in source.blocks
            ):
                _fail(f"proof center 0x{center:04X} lacks its Moore ring")


def build_exclusion_for_centers(
    source: SourceDocument,
    terrain_map: dict[int, str],
    water_cells: dict[tuple[int, int, int], tuple[int, bool]],
    acbr: bytes,
    acbo: bytes,
    water_hash: bytes,
    classifier: bytes,
    recipe: bytes,
    producer: bytes,
    *,
    proof_centers: tuple[int, ...],
    scenery_masks: dict[int, int] | None = None,
    scenery_failed_words: frozenset[int] = frozenset(),
) -> tuple[bytes, dict[tuple[int, int, int], CellState], dict[int, int]]:
    _validate_proof_centers(source, proof_centers)
    profile_keys = sorted(
        {"profile/unknown", "profile/settlement"} | set(terrain_map.values())
    )
    key_payload, key_indices = contracts._key_table(profile_keys)
    zones: list[list[Any]] = []
    cells: list[list[Any]] = []
    masks: list[list[Any]] = []
    blocks: list[list[Any]] = []
    neighbors: list[list[Any]] = []
    cell_states: dict[tuple[int, int, int], CellState] = {}
    block_status: dict[int, int] = {}
    road_cells, static_cells, semantic_cells = coarse_classification_cells(
        source, scenery_masks,
    )
    shoreline_cells = _global_dry_shoreline_cells(water_cells)
    water_words = water_word_sets(water_cells)

    for word in proof_centers:
        source_cells, incomplete = classify_block(
            source.blocks[word], terrain_map, water_cells,
            road_cells, static_cells, semantic_cells, shoreline_cells,
        )
        # A footprint target the producer failed closed has no scenery evidence for
        # its closure, so the block fails closed too instead of hiding the run.
        incomplete = incomplete or word in scenery_failed_words
        incomplete = incomplete or exclusion_dependencies_incomplete(source, word, water_words)
        zone_start = len(zones)
        mask_start = len(masks)
        if incomplete:
            status = contracts.BlockStatus.EXCLUSION_INCOMPLETE
            blocks.append([
                word, status,
                contracts._domain_hash(
                    "MattekarBiomeExclusionBlockV1", EXPECTED_SOURCE,
                    struct.pack("<I", word),
                ),
                zone_start, 0, mask_start, 0, _sha(b""),
            ])
        else:
            status = contracts.BlockStatus.COMPLETE
            components = _components(source_cells)
            block_zone_rows: list[list[Any]] = []
            block_mask_rows: list[list[Any]] = []
            for component in components:
                zone_index = len(zones) + len(block_zone_rows)
                first_cell = len(cells)
                span: list[list[Any]] = []
                for cell in component:
                    cell.zone_index = zone_index
                    row = [
                        word, cell.x, cell.y, zone_index, cell.exclusion_bits,
                        cell.water_coverage, cell.flags,
                    ]
                    span.append(row)
                    cells.append(row)
                    cell_states[(word, cell.x, cell.y)] = cell
                packed_span = contracts._pack(span, contracts.EXCLUSION_CELL)
                zone_id = contracts._zone_id(
                    EXPECTED_SOURCE, classifier, word,
                    component[0].profile.encode("ascii"), PROFILE_REVISION, span,
                )
                for cell in component:
                    cell.zone_id = zone_id
                block_zone_rows.append([
                    word, zone_id, key_indices[component[0].profile], PROFILE_REVISION,
                    _sha(packed_span), first_cell, len(span), status, 0,
                ])
            zones.extend(block_zone_rows)
            for cell_index in range(
                min(row[5] for row in block_zone_rows),
                max(row[5] + row[6] for row in block_zone_rows),
            ):
                row = cells[cell_index]
                for mask_class in contracts.MaskClass:
                    if not row[4] & (1 << mask_class):
                        continue
                    source_digest = water_hash if mask_class in (
                        contracts.MaskClass.WATER, contracts.MaskClass.BANK,
                    ) else EXPECTED_SOURCE
                    block_mask_rows.append([
                        word, mask_class, contracts.Disposition.EXACT, source_digest,
                        cell_index, 1, _sha(contracts.EXCLUSION_CELL.pack(*row)),
                    ])
            block_mask_rows.sort(key=lambda row: (row[4], row[1]))
            masks.extend(block_mask_rows)
            zone_payload = contracts._pack(block_zone_rows, contracts.EXCLUSION_ZONE)
            mask_payload = contracts._pack(block_mask_rows, contracts.EXCLUSION_MASK)
            blocks.append([
                word, status,
                contracts._domain_hash(
                    "MattekarBiomeExclusionBlockV1", EXPECTED_SOURCE,
                    struct.pack("<I", word),
                ),
                zone_start, len(block_zone_rows), mask_start, len(block_mask_rows),
                _sha(zone_payload + mask_payload),
            ])
        block_status[word] = status
        for neighbor in contracts._neighbor_landblocks(word):
            neighbor_status = (
                contracts.NeighborStatus.WORLD_BOUNDARY
                if neighbor == contracts.WORLD_BOUNDARY_LANDBLOCK
                else contracts.NeighborStatus.PRESENT
            )
            neighbors.append([
                word, neighbor, neighbor_status,
                contracts._domain_hash(
                    "MattekarBiomeNeighborV1", EXPECTED_SOURCE,
                    struct.pack("<III", word, neighbor, neighbor_status),
                ),
            ])

    identities = contracts.Identities(
        EXPECTED_SOURCE, source.data_sha256, _sha(acbr), _sha(acbo), water_hash,
        contracts.ZERO_HASH, classifier, recipe, producer,
    )
    artifact = contracts.build_artifact("ACBX", identities, [
        contracts.Section(
            1, contracts._pack(blocks, contracts.EXCLUSION_BLOCK),
            len(blocks), contracts.EXCLUSION_BLOCK.size,
        ),
        contracts.Section(
            2, contracts._pack(zones, contracts.EXCLUSION_ZONE),
            len(zones), contracts.EXCLUSION_ZONE.size,
        ),
        contracts.Section(
            3, contracts._pack(masks, contracts.EXCLUSION_MASK),
            len(masks), contracts.EXCLUSION_MASK.size,
        ),
        contracts.Section(
            4, contracts._pack(cells, contracts.EXCLUSION_CELL),
            len(cells), contracts.EXCLUSION_CELL.size,
        ),
        contracts.Section(
            5, contracts._pack(neighbors, contracts.EXCLUSION_NEIGHBOR),
            len(neighbors), contracts.EXCLUSION_NEIGHBOR.size,
        ),
        contracts.Section(6, key_payload, len(profile_keys), 0),
    ])
    return artifact, cell_states, block_status


def build_exclusion(
    source: SourceDocument,
    terrain_map: dict[int, str],
    water_cells: dict[tuple[int, int, int], tuple[int, bool]],
    acbr: bytes,
    acbo: bytes,
    water_hash: bytes,
    classifier: bytes,
    recipe: bytes,
    producer: bytes,
    scenery_masks: dict[int, int] | None = None,
    scenery_failed_words: frozenset[int] = frozenset(),
) -> tuple[bytes, dict[tuple[int, int, int], CellState], dict[int, int]]:
    return build_exclusion_for_centers(
        source, terrain_map, water_cells, acbr, acbo, water_hash, classifier,
        recipe, producer, proof_centers=PROOF_CENTERS,
        scenery_masks=scenery_masks, scenery_failed_words=scenery_failed_words,
    )
