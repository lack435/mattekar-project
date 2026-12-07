"""Volcanic wall and relief candidate generation for the family-dressing baker.

The facade supplies its seed reader, so seed-layout configuration remains in
the same owner as recipe identity and the other candidate generators.
"""
from __future__ import annotations

import struct

from tools.biome import (
    family_dressing_compositions_v1 as compositions,
    contracts_v1 as contracts,
    family_v1 as family,
    production_v1 as production,
    volcanic_corner_v1 as volcanic_corner,
    volcanic_wall_v1 as volcanic_wall,
    volcanic_wall_clusters,
)
from tools.biome.family_dressing_format_v1 import (
    BLOCK_CM,
)
from tools.biome.family_dressing_kits_v1 import (
    KIT_INDEX,
    KIT_VOLCANIC_RELIEF,
    KIT_VOLCANIC_WALL,
    SCENERY_MASK_SIDE,
    SPECIES_INDEX,
    VOLCANIC_RELIEF_DOMAIN,
    VOLCANIC_RELIEF_SPECIES,
    VOLCANIC_RELIEF_TERRAIN_TYPES,
    VOLCANIC_WALL_DOMAIN,
)
from tools.biome.family_dressing_placement_v1 import (
    _admitted,
    _scale_code,
    _volcanic_wall_terrain_types,
)


def volcanic_rows(
    block, neighbours, parent_admitted, scenery_mask, control, fields=None, *, _seed,
) -> tuple[list[tuple], int]:
    """The volcanic corners' two kits over one landblock. Wall: the caldera study's seeded dart
    throws, each member gated at its texel (obsidian or dry ash, off the road feather and the
    water-bank band, semantic keepouts and retained scenery clear at the centre) before its
    draws exactly as the study gates by terrain, fitted per vertex with visible relief, then
    thinned by footprint within the block. Relief: the accepted formation re-rolled per anchor,
    each piece on exposed obsidian, slope-limited and fitted with the corner's ladder. Cluster
    members that land in a neighbouring block are dropped (records are per block; the study
    kept them within its own 25 blocks). A region's `density` keeps a whole wall cluster or relief
    formation with that probability at its centre, and its north-wall outcrop field (ADR 0049 P4)
    is thinned with the wall by fitted footprint. Returns (rows, candidates)."""
    word = block.word
    block_x, block_y = (word >> 8) * BLOCK_CM, (word & 0xFF) * BLOCK_CM
    texels_per_block = control.resolution
    mask_cell = BLOCK_CM // SCENERY_MASK_SIDE
    texel_state: dict[tuple, tuple[bool, family.FamilySample]] = {}
    wall_types = _volcanic_wall_terrain_types(control, word)
    contextual_wall_types = wall_types & set(family.VOLCANIC_CONTEXT_FAMILY)

    def texel(x_cm: int, y_cm: int, types: frozenset) -> tuple[bool, family.FamilySample]:
        key = (x_cm * texels_per_block // BLOCK_CM, y_cm * texels_per_block // BLOCK_CM, types)
        state = texel_state.get(key)
        if state is None:
            raw = production._temperate_control_sample(control, word, key[0], key[1])
            primary, secondary, blend, _road = raw
            needs_context = (
                (blend != 255 and primary in family.VOLCANIC_CONTEXT_FAMILY)
                or (blend != 0 and secondary in family.VOLCANIC_CONTEXT_FAMILY)
            )
            local_volcanic = (
                family.volcanic_texel_context(control, word, key[0], key[1])
                if needs_context else False
            )
            effective_types = (
                types - contextual_wall_types
                if (contextual_wall_types and types is wall_types and not local_volcanic)
                else types
            )
            admitted = (
                (blend == 255 or primary in effective_types)
                and (blend == 0 or secondary in effective_types)
                and not production._coverage_road_masked(control, word, key[0], key[1])
                and not production._coverage_water_bank_masked(control, word, key[0], key[1])
            )
            state = (admitted, family.classify_texel(raw, volcanic_context=local_volcanic))
            texel_state[key] = state
        return state

    def centre_open(x_cm: int, y_cm: int) -> bool:
        """Semantic keepout and retained scenery apply at the piece's centre, as in the
        corners: a shallow plate's edge may meet scenery."""
        return bool(
            parent_admitted.admits(x_cm, y_cm)
            and not scenery_mask & (1 << ((y_cm // mask_cell) * SCENERY_MASK_SIDE + x_cm // mask_cell))
        )

    rows: list[tuple] = []
    candidates = 0
    wall_index = KIT_INDEX[KIT_VOLCANIC_WALL.key]

    def admit_member(target: int, gx: int, gy: int) -> bool:
        if target != word:
            return False
        x_cm, y_cm = gx - block_x, gy - block_y
        return texel(x_cm, y_cm, wall_types)[0] and centre_open(x_cm, y_cm)

    wall_density = compositions.steered(fields, word, "kit/volcanic-wall.density")
    keep_cluster = None if wall_density is None else (
        lambda cx, cy: compositions.field_roll(word, KIT_VOLCANIC_WALL, cx, cy)
        < min(1.0, wall_density(cx - block_x, cy - block_y)))
    fitted, candidates = compositions.outcrop_field_samples(
        block, neighbours, fields,
        lambda x_cm, y_cm: texel(x_cm, y_cm, volcanic_wall.OUTCROP_FIELD_TERRAIN_TYPES)[0] and centre_open(x_cm, y_cm),
    )
    for ordinal, _target, gx, gy, asset, size, yaw, burial in volcanic_wall.caldera_block_candidates(
        block, word, lambda _cx, _cy: True, admit_member, keep_centre=keep_cluster,
    ):
        candidates += 1
        x_cm, y_cm = gx - block_x, gy - block_y
        seed = contracts._domain_hash(
            VOLCANIC_WALL_DOMAIN, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal),
        )
        if not _admitted(_seed(seed, "admission"), KIT_VOLCANIC_WALL, texel(x_cm, y_cm, wall_types)[1]):
            continue
        sample = volcanic_wall.fit_caldera_piece(neighbours, gx, gy, asset, size, yaw, burial)
        if sample is not None:
            fitted.append(sample)
    for sample in volcanic_wall_clusters.refine(fitted, origin=(block_x, -block_y)):
        x_cm = round(sample["position"][0]) - block_x
        y_cm = round(-sample["position"][1]) - block_y
        if not (0 <= x_cm < BLOCK_CM and 0 <= y_cm < BLOCK_CM):
            continue
        rows.append((
            sample.get("kit", wall_index), SPECIES_INDEX["species/volcanic-wall-" + sample["asset"]], x_cm, y_cm,
            round(sample["position"][2]), contracts._turn_i16(-sample["yaw"] / 360),
            _scale_code(sample["uniform_scale"]),
        ))

    relief_index = KIT_INDEX[KIT_VOLCANIC_RELIEF.key]
    relief_density = compositions.steered(fields, word, "kit/volcanic-relief.density")

    def admit_formation(ax: int, ay: int) -> bool:
        return texel(ax, ay, VOLCANIC_RELIEF_TERRAIN_TYPES)[0] and (
            relief_density is None
            or compositions.field_roll(word, KIT_VOLCANIC_RELIEF, ax, ay) < min(1.0, relief_density(ax, ay)))

    for ordinal, x_cm, y_cm, sample, heading in volcanic_corner.formation_stream(word, admit_formation):
        candidates += 1
        admitted, family_sample = texel(x_cm, y_cm, VOLCANIC_RELIEF_TERRAIN_TYPES)
        if not admitted or not centre_open(x_cm, y_cm):
            continue
        seed = contracts._domain_hash(
            VOLCANIC_RELIEF_DOMAIN, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal),
        )
        if not _admitted(_seed(seed, "admission"), KIT_VOLCANIC_RELIEF, family_sample):
            continue
        fit = volcanic_corner.fit_piece(neighbours, word, x_cm, y_cm, sample, heading)
        if fit is None:
            continue
        variant, scale_q16, yaw, _pitch, _roll, z_cm = fit
        rows.append((relief_index, VOLCANIC_RELIEF_SPECIES[variant], x_cm, y_cm, z_cm, yaw,
                     _scale_code(scale_q16 / 65536)))
    return rows, candidates
