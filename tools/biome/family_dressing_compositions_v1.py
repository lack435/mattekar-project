"""The corners' hero compositions as region-only family kits (ADR 0049 P4).

Each kit runs a corner's composition stream world-wide, but only where a ground-cover region
raises its `density` (neutral 0); there the density is the probability that a colony, cluster
or candidate is planted. The streams and their placement rules are the corners' own:

- `kit/temperate-forest-accent`: the temperate corner's fern, moss-rock, mushroom, twig and
  herb colonies (corner_accents_v1.macro_stream), with their habitat, support and spacing rules
  and the grass openings that cut the meadow around them.
- `kit/tundra-foreground` and `kit/tundra-ribbon`: the snow corner's dry cushions and embedded
  slate shelves, and its evergreen ribbon and juniper pool (snow_corner_v1 composition streams
  and composition_treatment). They run before the world tundra streams and share their reserve.
- `kit/volcanic-outcrop-field`: the caldera's north-wall outcrop clusters
  (volcanic_wall_v1.outcrop_field_candidates), thinned with the wall by fitted footprint.

The producer's helpers are read through a deferred import of family_dressing_v1, which imports
this module.
"""

from __future__ import annotations

import collections
import math
import struct

from tools.biome import compact_coverage_v1 as compact
from tools.biome import contracts_v1 as contracts
from tools.biome import corner_accents_v1 as corner_accents
from tools.biome import family_v1 as family
from tools.biome import production_v1 as production
from tools.biome import snow_corner_v1 as snow_corner
from tools.biome import volcanic_wall_v1 as volcanic_wall
from tools.biome.family_dressing_format_v1 import BLOCK_CM
from tools.biome.family_dressing_kits_v1 import (
    FIELD_ROLL_DOMAIN, FOREST_ACCENT_DOMAIN, FOREST_ACCENT_MAX_SLOPE_DEGREES,
    FOREST_ACCENT_MAX_SUPPORT_GAP_CM, FOREST_ACCENT_MIN_MUSHROOMS, FOREST_ACCENT_SPECIES, KIT_INDEX,
    KIT_TEMPERATE_FOREST_ACCENT, KIT_TUNDRA_FOREGROUND, KIT_TUNDRA_RIBBON,
    KIT_VOLCANIC_OUTCROP_FIELD, TUNDRA_COMPOSITION_STREAMS, TUNDRA_FOREGROUND_DOMAIN,
    TUNDRA_RIBBON_DOMAIN, VOLCANIC_OUTCROP_DOMAIN, Kit,
)

FOREST_ACCENT_CHANNEL = "kit/temperate-forest-accent.density"
TUNDRA_COMPOSITION_CHANNELS = ("kit/tundra-foreground.density", "kit/tundra-ribbon.density")
OUTCROP_FIELD_CHANNEL = "kit/volcanic-outcrop-field.density"
_MUSHROOMS = 2  # corner_accents species index


def field_roll(word: int, kit: Kit, *key: int) -> float:
    """A uniform roll in [0, 1) for one colony, cluster or candidate of `kit`, independent of
    every stream RNG, so a density field moves nothing it does not gate."""
    digest = contracts._domain_hash(
        FIELD_ROLL_DOMAIN, production.EXPECTED_SOURCE, kit.key.encode("ascii"),
        struct.pack(f"<I{len(key)}i", word, *key),
    )
    return int.from_bytes(digest[:4], "little") / 2 ** 32


def steered(fields, word: int, channel: str):
    """A sampler of `channel` over block-local centimetres, or None where the block stores none
    of it (the channel is neutral there)."""
    if fields is None or not fields.stores_any(word, (channel,)):
        return None
    origin_x, origin_y = (word >> 8) * BLOCK_CM, (word & 0xFF) * BLOCK_CM
    return lambda x_cm, y_cm: fields.sample(channel, origin_x + x_cm, origin_y + y_cm)


def recipe_section() -> dict[str, object]:
    """The composition kits' rules, bound into family_dressing_v1.recipe_document()."""
    return {
        "field_roll_domain": FIELD_ROLL_DOMAIN,
        "forest_accent": {
            "kit": KIT_TEMPERATE_FOREST_ACCENT.key, "domain": FOREST_ACCENT_DOMAIN,
            "species": list(FOREST_ACCENT_SPECIES),
            "pocket_attempts": list(corner_accents.MACRO_POCKET_ATTEMPTS),
            "ordinal_base": corner_accents.MACRO_ORDINAL_BASE,
            "species_stride": corner_accents.MACRO_SPECIES_STRIDE,
            "radii_cm": list(corner_accents.RADII_CM),
            "grass_clearing_radii_cm": list(corner_accents.GRASS_CLEARING_RADII_CM),
            "max_slope_degrees": FOREST_ACCENT_MAX_SLOPE_DEGREES,
            "max_support_gap_cm": FOREST_ACCENT_MAX_SUPPORT_GAP_CM,
            "min_mushrooms": FOREST_ACCENT_MIN_MUSHROOMS,
        },
        "tundra_composition": {
            "streams": [[kit.key, name] for kit, name, _function in TUNDRA_COMPOSITION_STREAMS],
            "domains": [TUNDRA_FOREGROUND_DOMAIN, TUNDRA_RIBBON_DOMAIN],
            "rules": {
                name: {key: (list(value) if isinstance(value, tuple) else value)
                       for key, value in sorted(rules.items())}
                for name, rules in sorted(snow_corner.COMPOSITION_RULES.items())
            },
        },
        "volcanic_outcrop_field": {
            "kit": KIT_VOLCANIC_OUTCROP_FIELD.key, "domain": VOLCANIC_OUTCROP_DOMAIN,
            "rules": {key: (list(value) if isinstance(value, tuple) else value)
                      for key, value in sorted(volcanic_wall.OUTCROP_FIELD_RULES.items())},
        },
    }


# ---------------------------------------------------------------------------------------
# Forest accents
# ---------------------------------------------------------------------------------------

def forest_accent_rows(block, parent_admitted, scenery_mask, control, fields) -> tuple[list[tuple], tuple, int]:
    """The forest-accent colonies over one landblock: (rows, grass clearings, candidates).
    The stream runs whole, so its colonies, their spacing and every member's draws are the same
    whatever the field; a piece is then kept when its colony's roll is under the density at the
    piece. Each kept piece keeps the corner's rules: a temperate-dominant texel,
    the corner's habitat (shelter near scenery, comfrey by water or in a hollow), its slope
    ceiling, every support sample inside the block, off the keepout, on fine-grass terrain, clear
    of scenery and the road and water masks, and a rigid piece's two-sided support fit. A
    mushroom colony that keeps fewer than FOREST_ACCENT_MIN_MUSHROOMS caps is dropped whole."""
    from tools.biome import family_dressing_v1 as dressing

    density = steered(fields, block.word, FOREST_ACCENT_CHANNEL)
    if density is None:
        return [], (), 0
    word = block.word
    kit = KIT_INDEX[KIT_TEMPERATE_FOREST_ACCENT.key]
    resolution = control.resolution
    max_rise = production.CELL_CENTIMETERS * math.tan(math.radians(FOREST_ACCENT_MAX_SLOPE_DEGREES))
    placed: list[tuple[int, int, tuple]] = []
    candidates = 0
    for ordinal, species, x_cm, y_cm in corner_accents.macro_stream(word):
        candidates += 1
        # A colony's pieces share one roll (ordinals step by 16 per colony).
        if field_roll(word, KIT_TEMPERATE_FOREST_ACCENT, ordinal // 16) >= density(x_cm, y_cm):
            continue
        if family.classify(control, word, x_cm * resolution // BLOCK_CM, y_cm * resolution // BLOCK_CM).dominant != family.TEMPERATE:
            continue
        if not corner_accents._macro_habitat_admitted(species, block, word, x_cm, y_cm, control, scenery_mask):
            continue
        seed = contracts._domain_hash(FOREST_ACCENT_DOMAIN, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal))
        scale = (.65 + seed[8] / 255 * .53) if species == _MUSHROOMS else (.92 + seed[8] / 255 * .16)
        radius = (corner_accents.RADII_CM[species] * contracts._q16_16(scale) + 65535) // 65536
        rise_x, rise_y = production._terrain_gradient(block, x_cm, y_cm)
        if rise_x * rise_x + rise_y * rise_y > max_rise * max_rise:
            continue
        z_cm = production._position_height(block, x_cm, y_cm)
        upright = corner_accents.upright(species)
        safe = True
        for dx, dy in ((0, 0), *production._surface_support_sample_offsets(x_cm, y_cm, radius)):
            sample_x, sample_y = x_cm + dx, y_cm + dy
            if not (0 <= sample_x < BLOCK_CM and 0 <= sample_y < BLOCK_CM) or not parent_admitted.admits(sample_x, sample_y):
                safe = False
                break
            control_x, control_y = sample_x * resolution // BLOCK_CM, sample_y * resolution // BLOCK_CM
            if (
                not compact._fine_terrain_admitted(
                    production._temperate_control_sample(control, word, control_x, control_y),
                    lambda: family.volcanic_texel_context(control, word, control_x, control_y),
                )
                or scenery_mask & (1 << ((sample_y // 150) * 128 + sample_x // 150))
                or production._temperate_coverage_masked(control, word, control_x, control_y)
            ):
                safe = False
                break
            # A rigid piece neither hangs nor buries at a terrain crease.
            if not upright and abs(
                z_cm + (rise_x * dx + rise_y * dy) / production.CELL_CENTIMETERS
                - production._position_height(block, sample_x, sample_y)
            ) > FOREST_ACCENT_MAX_SUPPORT_GAP_CM:
                safe = False
                break
        if not safe:
            continue
        row = (kit, FOREST_ACCENT_SPECIES[species], x_cm, y_cm, z_cm, dressing._yaw(seed), dressing._scale_code(scale))
        placed.append((ordinal, species, row))
    colonies = collections.Counter(ordinal // 16 for ordinal, species, _row in placed if species == _MUSHROOMS)
    kept = [(ordinal, species, row) for ordinal, species, row in placed
            if species != _MUSHROOMS or colonies[ordinal // 16] >= FOREST_ACCENT_MIN_MUSHROOMS]
    clearings = tuple((ordinal, species, row[2], row[3]) for ordinal, species, row in kept)
    return [row for _ordinal, _species, row in kept], clearings, candidates


def clear_meadow(rows: list[tuple], clearings: tuple, meadow_kits: frozenset) -> list[tuple]:
    """The meadow, its accents and the lawn give way inside the accents' grass openings, as the
    corner's short grass did."""
    if not clearings:
        return rows
    return [row for row in rows
            if row[0] not in meadow_kits or not corner_accents.in_clearing(row[2], row[3], clearings)]


# ---------------------------------------------------------------------------------------
# Tundra foreground and ribbon
# ---------------------------------------------------------------------------------------

def tundra_composition_rows(block, parent_admitted, scenery_mask, texel, reserved, fields) -> tuple[list[tuple], int]:
    """The snow corner's foreground composition over one landblock, ahead of the world tundra
    streams in their shared reserve: (rows, candidates). The streams run whole, so every draw is
    the same whatever the field; a candidate is then planted with its kit's density at its
    position and takes the corner's foreground treatment; the shelf stream's gravel chips take
    the open-ground rules."""
    from tools.biome import family_dressing_v1 as dressing

    word = block.word
    densities = {kit.key: steered(fields, word, f"{kit.key}.density")
                 for kit in (KIT_TUNDRA_FOREGROUND, KIT_TUNDRA_RIBBON)}
    rows: list[tuple] = []
    candidates = 0
    for kit, stream, function in TUNDRA_COMPOSITION_STREAMS:
        density = densities[kit.key]
        if density is None:
            continue
        domain = TUNDRA_FOREGROUND_DOMAIN if kit is KIT_TUNDRA_FOREGROUND else TUNDRA_RIBBON_DOMAIN
        kit_index = KIT_INDEX[kit.key]
        for ordinal, index, x_cm, y_cm in function(word, lambda _x, _y, _ordinal: True):
            candidates += 1
            if not (0 <= x_cm < BLOCK_CM and 0 <= y_cm < BLOCK_CM) or field_roll(word, kit, ordinal) >= density(x_cm, y_cm):
                continue
            admitted, rock, sample = texel(x_cm, y_cm)
            if not admitted:
                continue
            seed = contracts._domain_hash(domain, production.EXPECTED_SOURCE, struct.pack("<II", word, ordinal))
            # The secondary family fades the composition as it fades every kit.
            if dressing._seed(seed, "admission") >= family.interpolate(256.0, 0.0, sample):
                continue
            if stream == "shelves" and index != snow_corner.STREAM_RULES["shelves"]["species"]:
                placed = dressing._tundra_open_ground(
                    block, parent_admitted, scenery_mask, texel, reserved, seed, index, rock, x_cm, y_cm)
            else:
                treatment = snow_corner.composition_treatment(stream, index, ordinal, rock, seed, scenery_mask, x_cm, y_cm)
                if treatment is None:
                    continue
                cap, floor, percent = treatment["spacing"]
                size = treatment["size"]
                scale_q16 = contracts._q16_16(size)
                spacing_scale = scale_q16 if cap is None else min(scale_q16, contracts._q16_16(cap))
                spacing_base = (dressing.TUNDRA_ADMISSION_RADII_CM[treatment["index"]] * spacing_scale + 65535) // 65536
                placed = dressing._tundra_place(
                    block, parent_admitted, scenery_mask, texel, reserved, seed, treatment["index"], size,
                    x_cm, y_cm, max(floor, spacing_base * percent // 100), treatment["tolerance_cm"],
                    treatment["burial_cm"], treatment["wobble"])
            if placed is not None:
                species, z_cm, yaw, scale_code = placed
                rows.append((kit_index, species, x_cm, y_cm, z_cm, yaw, scale_code))
    return rows, candidates


# ---------------------------------------------------------------------------------------
# Volcanic outcrop field
# ---------------------------------------------------------------------------------------

def outcrop_field_samples(block, neighbours, fields, member_open) -> tuple[list[dict], int]:
    """The north-wall outcrop clusters over one landblock, fitted but not yet thinned:
    (samples tagged with their kit, candidates). A cluster is planted with the region's density
    at its centre; ``member_open(x_cm, y_cm)`` is the block-local member gate (terrain, keepout,
    scenery)."""
    word = block.word
    density = steered(fields, word, OUTCROP_FIELD_CHANNEL)
    if density is None:
        return [], 0
    block_x, block_y = (word >> 8) * BLOCK_CM, (word & 0xFF) * BLOCK_CM
    kit = KIT_INDEX[KIT_VOLCANIC_OUTCROP_FIELD.key]
    samples: list[dict] = []
    candidates = 0
    for _ordinal, _target, gx, gy, asset, uniform, yaw, burial in volcanic_wall.outcrop_field_candidates(
        word,
        lambda cx, cy: field_roll(word, KIT_VOLCANIC_OUTCROP_FIELD, cx, cy) < density(cx - block_x, cy - block_y),
        lambda target, gx, gy: target == word and member_open(gx - block_x, gy - block_y),
    ):
        candidates += 1
        sample = volcanic_wall.fit_outcrop_piece(neighbours, gx, gy, asset, uniform, yaw, burial)
        if sample is not None:
            sample["kit"] = kit
            samples.append(sample)
    return samples, candidates
