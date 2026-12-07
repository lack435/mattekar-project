"""Dressing family vocabulary and per-texel family classification (ADR 0030
section 14).

This module is the family authority for the world-wide compact family dressing bake. It
is additive: the Local sparse producer (``production_v1``), its profile document, ACBX
zones and ACBD placement identities do not read it and are byte-stable regardless of it.

A dressing family is a presentation taxonomy, not the source terrain census in
``TERRAIN_CLASSES``. Where the two disagree the deviation is listed in
``INVENTORY_DEVIATIONS`` with its reason, and the test suite refuses any unlisted drift.

Classification is per ACTC texel from the top-two terrain blend the terrain baker writes
(primary type, secondary type, blend byte): a family's weight is the sum of the weights of
its terrain types. Weights are ``k/255`` and ``(255-k)/255``, so two contributing families
can never tie exactly and the dominant family is always well defined. The dominant family
owns the rules that must not interpolate (slope ceilings, surface support, layer, response
class); density and species mix interpolate by the secondary family's weight.
"""

from __future__ import annotations

from dataclasses import dataclass
from fractions import Fraction
import math
import weakref
from typing import Final

from tools.biome import contracts_v1 as contracts
from tools.biome import production_v1 as production

SCHEMA: Final = "mattekar.biome-dressing-family.v1"
REVISION: Final = 1
HASH_DOMAIN: Final = "MattekarBiomeDressingFamilyV1"

TEMPERATE: Final = "family/temperate"
DESERT: Final = "family/desert"
SNOW: Final = "family/snow"
OBSIDIAN: Final = "family/obsidian"
SWAMP: Final = "family/swamp"

# Family -> source terrain types, in family-key order. Every type in 0..31 appears exactly
# once across FAMILY_TERRAIN_TYPES, WATER_TERRAIN_TYPES and UNCLASSIFIED_TERRAIN_TYPES.
FAMILY_TERRAIN_TYPES: Final[dict[str, frozenset[int]]] = {
    DESERT: frozenset((10, 11, 12)),
    OBSIDIAN: frozenset((6, 25, 26)),
    SNOW: frozenset((0, 2, 13, 15, 27)),
    SWAMP: frozenset((4, 23)),
    TEMPERATE: frozenset((1, 3, 5, 9, 14, 21, 28, 29)),
}
# Terrain types whose family depends on nearby active volcanic ground: type -> the family it
# takes inside the volcanic island study (Aerlinthe) or within VOLCANIC_CONTEXT_RADIUS_METERS
# of active lava/ash (VOLCANIC_CONTEXT_TERRAIN_TYPES). Everywhere else -- including dry
# ObsidianPlain (6) fields with no lava or ash -- it keeps its FAMILY_TERRAIN_TYPES family.
# SemiBarrenRock (14) is grass-and-rock hillside across most of the world, but on Aerlinthe or
# beside active lava/ash it is the volcanic transition rock the ground shader and wall kit own.
VOLCANIC_CONTEXT_TERRAIN_TYPES: Final = frozenset((25, 26))
VOLCANIC_CONTEXT_RADIUS_METERS: Final = 48
VOLCANIC_CONTEXT_FAMILY: Final[dict[int, str]] = {14: OBSIDIAN}
# Aerlinthe volcanic study island (123 landblocks inside 0xB3-0xBF x 0xE8-0xF4).
# Mirrors VolcanicIslandRows in AcWorldStreamerHelpers.h and ISLAND_ROWS in
# ue/Tools/volcanic_ground_manifest.py (verified by test_volcanic_ground_manifest.py).
VOLCANIC_STUDY_MIN_X: Final = 0xB3
VOLCANIC_STUDY_MAX_X: Final = 0xBF
VOLCANIC_STUDY_MIN_Y: Final = 0xE8
VOLCANIC_STUDY_MAX_Y: Final = 0xF4
VOLCANIC_STUDY_ISLAND_ROWS: Final[tuple[int, ...]] = (
    0x07BC, 0x07BC, 0x0FBF, 0x1FBF, 0x1E0F, 0x1FFF, 0x1FFF,
    0x1FFF, 0x1FFE, 0x07FC, 0x07F8, 0x03F8, 0x0040,
)
# ADR 0031: 0x10..0x14 and 0x16 are water. A texel with any weight on water is never
# dressed, whichever family owns the rest of it.
WATER_TERRAIN_TYPES: Final = frozenset((16, 17, 18, 19, 20, 22))
UNCLASSIFIED_TERRAIN_TYPES: Final = frozenset((7, 8, 24, 30, 31))

# The ADR 0030 source terrain census: each of the 32 terrain types in its landscape class.
TERRAIN_CLASSES: Final[dict[str, tuple[int, ...]]] = {
    "temperate": (1, 3, 9, 21, 28, 29),
    "desert": (10, 11, 12),
    "obsidian": (6,),
    "volcanic": (25, 26),
    "snow": (2, 15, 27),
    "swamp": (4, 23),
    "coast": (16, 17, 18, 19, 20, 22),
    "alpine": (0, 13, 14),
    "settlement": (),
    "unknown": (5, 7, 8, 24, 30, 31),
}

# Where the presentation taxonomy departs from TERRAIN_CLASSES:
# terrain type -> (census class, dressing family or None, reason).
INVENTORY_DEVIATIONS: Final[dict[int, tuple[str, str | None, str]]] = {
    0: ("alpine", SNOW, "alpine rock dresses with the tundra kit (maintainer, 2026-09-09)"),
    13: ("alpine", SNOW, "alpine rock dresses with the tundra kit (maintainer, 2026-09-09)"),
    14: ("alpine", TEMPERATE,
         "SemiBarrenRock hillsides dress with temperate grass; on Aerlinthe or beside active "
         "lava/ash it is obsidian transition rock (VOLCANIC_CONTEXT_FAMILY; #1295, #7327)"),
    25: ("volcanic", OBSIDIAN, "volcanic dresses with the obsidian kit (maintainer, 2026-09-09)"),
    26: ("volcanic", OBSIDIAN, "volcanic dresses with the obsidian kit (maintainer, 2026-09-09)"),
    5: ("unknown", TEMPERATE,
        "MudRichDirt shore soil; compact coverage already admits it and the water mask "
        "owns its bank clearance"),
    16: ("coast", None, "ADR 0031 water"),
    17: ("coast", None, "ADR 0031 water"),
    18: ("coast", None, "ADR 0031 water"),
    19: ("coast", None, "ADR 0031 water"),
    20: ("coast", None, "ADR 0031 water"),
    22: ("coast", None, "ADR 0031 water"),
}

# The blend contract. A kit parameter named here interpolates linearly between the
# dominant and secondary family values by the secondary weight; every other parameter is
# owned by the dominant family outright.
INTERPOLATED_PARAMETERS: Final = frozenset(("density", "species_mix"))
DOMINANT_OWNED_PARAMETERS: Final = frozenset(
    ("slope_ceiling", "surface_support", "layer", "response_class"),
)

_OUTSIDE_WORLD_TYPE: Final = 0xFF


class FamilyError(ValueError):
    pass


def _fail(message: str) -> None:
    raise FamilyError(message)


def _terrain_family() -> dict[int, str]:
    mapping: dict[int, str] = {}
    for family, types in FAMILY_TERRAIN_TYPES.items():
        for terrain_type in types:
            if terrain_type in mapping:
                _fail(f"terrain type {terrain_type} belongs to two dressing families")
            mapping[terrain_type] = family
    return mapping


TERRAIN_FAMILY: Final[dict[int, str]] = _terrain_family()


def validate_vocabulary() -> None:
    """Every terrain identity is claimed exactly once; every inventory deviation is listed."""
    claimed = sorted(set(TERRAIN_FAMILY) | WATER_TERRAIN_TYPES | UNCLASSIFIED_TERRAIN_TYPES)
    if claimed != list(range(32)):
        _fail("dressing families do not classify every terrain identity exactly once")
    if (set(TERRAIN_FAMILY) & WATER_TERRAIN_TYPES) or (
        set(TERRAIN_FAMILY) & UNCLASSIFIED_TERRAIN_TYPES
    ) or (WATER_TERRAIN_TYPES & UNCLASSIFIED_TERRAIN_TYPES):
        _fail("a terrain identity is both dressable and water/unclassified")
    if not VOLCANIC_CONTEXT_TERRAIN_TYPES <= set(TERRAIN_FAMILY):
        _fail("a volcanic context type is not a dressable terrain identity")
    for terrain_type, context_family in VOLCANIC_CONTEXT_FAMILY.items():
        if terrain_type not in TERRAIN_FAMILY or terrain_type in VOLCANIC_CONTEXT_TERRAIN_TYPES:
            _fail(f"contextual terrain type {terrain_type} is not a dressable non-context identity")
        if context_family not in FAMILY_TERRAIN_TYPES:
            _fail(f"contextual terrain type {terrain_type} names an unknown family")
    for terrain_type, row in INVENTORY_DEVIATIONS.items():
        if type(terrain_type) is not int or not 0 <= terrain_type <= 31:
            _fail(f"deviation row {terrain_type!r} is not a terrain identity")
        if (
            not isinstance(row, tuple) or len(row) != 3
            or not isinstance(row[0], str) or row[0] not in TERRAIN_CLASSES
            or not (row[1] is None
                    or (isinstance(row[1], str) and row[1] in FAMILY_TERRAIN_TYPES))
            or not isinstance(row[2], str) or not row[2].strip() or not row[2].isascii()
        ):
            _fail(f"deviation row for terrain type {terrain_type} is malformed")
    inventory_class = {
        terrain_type: name
        for name, types in TERRAIN_CLASSES.items()
        for terrain_type in types
    }
    for terrain_type in range(32):
        expected = inventory_class[terrain_type]
        actual = TERRAIN_FAMILY.get(terrain_type)
        agrees = (
            actual == f"family/{expected}"
            or (actual is None and expected == "unknown"
                and terrain_type in UNCLASSIFIED_TERRAIN_TYPES)
        )
        deviation = INVENTORY_DEVIATIONS.get(terrain_type)
        if agrees and deviation is not None:
            _fail(f"terrain type {terrain_type} lists a deviation but agrees with the inventory")
        if not agrees:
            if deviation is None:
                _fail(f"terrain type {terrain_type} departs from the inventory without a listed reason")
            if deviation[0] != expected or deviation[1] != actual:
                _fail(f"terrain type {terrain_type} deviation row is stale")


validate_vocabulary()


def vocabulary_document() -> dict[str, object]:
    return {
        "schema": SCHEMA,
        "revision": REVISION,
        "families": {
            family: sorted(types) for family, types in sorted(FAMILY_TERRAIN_TYPES.items())
        },
        "volcanic_context_terrain_types": sorted(VOLCANIC_CONTEXT_TERRAIN_TYPES),
        "volcanic_context_radius_meters": VOLCANIC_CONTEXT_RADIUS_METERS,
        "volcanic_context_family": {
            str(terrain_type): context_family
            for terrain_type, context_family in sorted(VOLCANIC_CONTEXT_FAMILY.items())
        },
        "volcanic_study_island_rows": list(VOLCANIC_STUDY_ISLAND_ROWS),
        "volcanic_context_rule": (
            "volcanic-study-island-or-within-radius-of-nonzero-active-volcanic-texel"
        ),
        "water_terrain_types": sorted(WATER_TERRAIN_TYPES),
        "unclassified_terrain_types": sorted(UNCLASSIFIED_TERRAIN_TYPES),
        "interpolated_parameters": sorted(INTERPOLATED_PARAMETERS),
        "dominant_owned_parameters": sorted(DOMINANT_OWNED_PARAMETERS),
        "texel_rule": "top-two-blend-family-weight-sum; any water or unclassified weight "
                      "is Unclassified; zero weight is not evidence",
    }


def classifier_hash() -> bytes:
    """Identity a family artifact binds so a taxonomy or rule change re-keys its placements."""
    return contracts._config_hash(HASH_DOMAIN, vocabulary_document())


@dataclass(frozen=True)
class FamilySample:
    """One texel's family classification.

    ``dominant`` is None for an Unclassified texel. ``secondary`` is the other contributing
    family, or None when both blended types belong to the dominant family. ``blend`` is the
    secondary family's weight, exact, in [0, 127/255]; it is the interpolation fraction for
    INTERPOLATED_PARAMETERS and nothing else.
    """

    dominant: str | None
    secondary: str | None
    blend: Fraction

    @property
    def classified(self) -> bool:
        return self.dominant is not None


UNCLASSIFIED: Final = FamilySample(None, None, Fraction(0))


# control -> {word: bool}. Weakly keyed so the cache never keeps a control (and its decoded
# planes) alive: a strong cache over many test controls exhausts a CI worker's memory.
_BLOCK_HAS_ACTIVE_VOLCANIC_CACHE: Final = weakref.WeakKeyDictionary()
# control -> {word: bool | bytearray}. Bounded per control for bytearray masks.
_VOLCANIC_MASK_CACHE: Final = weakref.WeakKeyDictionary()
_VOLCANIC_MASK_ARRAY_LIMIT: Final = 128


def is_volcanic_study_landblock(word: int) -> bool:
    """Whether ``word`` is one of the 123 Aerlinthe volcanic island study landblocks."""
    block_x = (word >> 8) & 0xFF
    block_y = word & 0xFF
    if not (VOLCANIC_STUDY_MIN_X <= block_x <= VOLCANIC_STUDY_MAX_X
            and VOLCANIC_STUDY_MIN_Y <= block_y <= VOLCANIC_STUDY_MAX_Y):
        return False
    return bool((VOLCANIC_STUDY_ISLAND_ROWS[block_y - VOLCANIC_STUDY_MIN_Y]
                 >> (block_x - VOLCANIC_STUDY_MIN_X)) & 1)


def _block_has_active_volcanic(control, word: int) -> bool:
    """Whether landblock ``word`` holds nonzero weight on any active volcanic type (25/26)."""
    by_word = _BLOCK_HAS_ACTIVE_VOLCANIC_CACHE.setdefault(control, {})
    cached = by_word.get(word)
    if cached is not None:
        return cached
    entries = getattr(control, "entries", None)
    if entries is not None:
        entry = entries.get(word)
        if entry is None:
            by_word[word] = False
            return False
        if entry.kind == 0:
            primary, secondary, blend, _road = entry.uniform
            has_volcanic = (
                (blend != 255 and primary in VOLCANIC_CONTEXT_TERRAIN_TYPES)
                or (blend != 0 and secondary in VOLCANIC_CONTEXT_TERRAIN_TYPES)
            )
            by_word[word] = has_volcanic
            return has_volcanic
    index_plane, weight_plane = control.decode(word)
    has_volcanic = False
    for texel in range(len(index_plane) // 2):
        blend = weight_plane[texel * 2]
        if (blend != 255 and index_plane[texel * 2] in VOLCANIC_CONTEXT_TERRAIN_TYPES) or (
            blend != 0 and index_plane[texel * 2 + 1] in VOLCANIC_CONTEXT_TERRAIN_TYPES
        ):
            has_volcanic = True
            break
    by_word[word] = has_volcanic
    return has_volcanic


def _edt_1d(values: list[int], length: int, inf: int) -> list[int]:
    """Exact 1D squared Euclidean distance transform (Felzenszwalb-Huttenlocher)."""
    v = [0] * length
    z = [0.0] * (length + 1)
    k = 0
    z[0] = -1e18
    z[1] = 1e18
    for q in range(1, length):
        fq = values[q]
        if fq >= inf:
            continue
        while True:
            vk = v[k]
            fvk = values[vk]
            if fvk >= inf:
                # Replace sentinel parabola at v[0] with the first finite sample.
                v[0] = q
                z[0] = -1e18
                z[1] = 1e18
                break
            s = ((fq + q * q) - (fvk + vk * vk)) / (2.0 * (q - vk))
            if s <= z[k]:
                k -= 1
                if k < 0:
                    k = 0
                    v[0] = q
                    z[0] = -1e18
                    z[1] = 1e18
                    break
            else:
                k += 1
                v[k] = q
                z[k] = s
                z[k + 1] = 1e18
                break
    if values[v[0]] >= inf:
        return [inf] * length
    out = [inf] * length
    k = 0
    for q in range(length):
        while z[k + 1] < q:
            k += 1
        d = q - v[k]
        out[q] = d * d + values[v[k]]
    return out


def _volcanic_block_mask(control, word: int) -> bool | bytearray:
    """Cached per-block volcanic ground mask for ``word``.

    Returns True when the whole block is volcanic (Aerlinthe study island, or every texel
    lies within VOLCANIC_CONTEXT_RADIUS_METERS of active lava/ash), False when no texel of
    ``word`` is within that radius, or a ``resolution * resolution`` bytearray of 0/1 flags.
    """
    if is_volcanic_study_landblock(word):
        return True
    by_word = _VOLCANIC_MASK_CACHE.setdefault(control, {})
    cached = by_word.get(word)
    if cached is not None:
        return cached
    entries = getattr(control, "entries", None)
    if entries is not None and word in entries and entries[word].kind == 0:
        if _block_has_active_volcanic(control, word):
            by_word[word] = True
            return True
    block_x = (word >> 8) & 0xFF
    block_y = word & 0xFF
    active_neighbours: list[tuple[int, int, int]] = []
    for dy in (-1, 0, 1):
        ny = block_y + dy
        if not 0 <= ny <= 0xFE:
            continue
        for dx in (-1, 0, 1):
            nx = block_x + dx
            if not 0 <= nx <= 0xFE:
                continue
            nb_word = (nx << 8) | ny
            if entries is not None and nb_word not in entries:
                continue
            if _block_has_active_volcanic(control, nb_word):
                active_neighbours.append((dx, dy, nb_word))
    if not active_neighbours:
        by_word[word] = False
        return False
    res = control.resolution
    radius_texels = VOLCANIC_CONTEXT_RADIUS_METERS * res / 192.0
    pad = math.ceil(radius_texels)
    size = res + 2 * pad
    inf = 1 << 28
    grid = [inf] * (size * size)
    any_seed = False
    for dx, dy, nb_word in active_neighbours:
        x_lo = max(0, pad + dx * res)
        x_hi = min(size, pad + (dx + 1) * res)
        y_lo = max(0, pad + dy * res)
        y_hi = min(size, pad + (dy + 1) * res)
        if x_lo >= x_hi or y_lo >= y_hi:
            continue
        if entries is not None and entries[nb_word].kind == 0:
            # Uniform active volcanic neighbour: every overlapping texel is a seed.
            any_seed = True
            for gy in range(y_lo, y_hi):
                row_off = gy * size
                for gx in range(x_lo, x_hi):
                    grid[row_off + gx] = 0
            continue
        index_plane, weight_plane = control.decode(nb_word)
        ox = pad + dx * res
        oy = pad + dy * res
        for gy in range(y_lo, y_hi):
            ly = gy - oy
            src_row = ly * res
            dst_row = gy * size
            for gx in range(x_lo, x_hi):
                lx = gx - ox
                off = (src_row + lx) * 2
                blend = weight_plane[off]
                if (blend != 255 and index_plane[off] in VOLCANIC_CONTEXT_TERRAIN_TYPES) or (
                    blend != 0 and index_plane[off + 1] in VOLCANIC_CONTEXT_TERRAIN_TYPES
                ):
                    grid[dst_row + gx] = 0
                    any_seed = True
    if not any_seed:
        by_word[word] = False
        return False
    # Exact 2D squared Euclidean distance transform over the padded window.
    temp = [inf] * (size * size)
    for gy in range(size):
        row_off = gy * size
        row_dist = _edt_1d(grid[row_off:row_off + size], size, inf)
        temp[row_off:row_off + size] = row_dist
    radius_sq = radius_texels * radius_texels
    mask = bytearray(res * res)
    count_on = 0
    for lx in range(res):
        gx = pad + lx
        col_in = [temp[gy * size + gx] for gy in range(size)]
        col_dist = _edt_1d(col_in, size, inf)
        for ly in range(res):
            if col_dist[pad + ly] <= radius_sq:
                mask[ly * res + lx] = 1
                count_on += 1
    result: bool | bytearray
    if count_on == 0:
        result = False
    elif count_on == res * res:
        result = True
    else:
        if sum(1 for v in by_word.values() if isinstance(v, bytearray)) >= _VOLCANIC_MASK_ARRAY_LIMIT:
            for k in [k for k, v in by_word.items() if isinstance(v, bytearray)]:
                del by_word[k]
        result = mask
    by_word[word] = result
    return result


def volcanic_context(control, word: int) -> bool:
    """Whether landblock ``word`` holds any volcanic ground texel (Aerlinthe study island
    or within VOLCANIC_CONTEXT_RADIUS_METERS of active lava/ash)."""
    return bool(_volcanic_block_mask(control, word))


def volcanic_texel_context(control, word: int, x: int, y: int) -> bool:
    """Whether texel ``(x, y)`` of ``word`` (wrapping into neighbours) lies on volcanic
    ground: inside Aerlinthe or within VOLCANIC_CONTEXT_RADIUS_METERS of active lava/ash."""
    side = control.resolution
    block_x = (word >> 8) & 0xFF
    block_y = word & 0xFF
    while x < 0:
        block_x -= 1
        x += side
    while x >= side:
        block_x += 1
        x -= side
    while y < 0:
        block_y -= 1
        y += side
    while y >= side:
        block_y += 1
        y -= side
    if not (0 <= block_x <= 0xFE and 0 <= block_y <= 0xFE):
        return False
    target_word = (block_x << 8) | block_y
    mask = _volcanic_block_mask(control, target_word)
    if isinstance(mask, bool):
        return mask
    return bool(mask[y * side + x])


def classify_texel(
    sample: tuple[int, int, int, int], *, volcanic_context: bool = False,
) -> FamilySample:
    """Classify one ACTC control sample ``(primary, secondary, blend_byte, road)``.

    As in the compact producer, a zero-weight type is not evidence and an unsupported
    contributing type fails this texel only, never its 24 m cell. The family rule is
    deliberately stricter about water: compact coverage admits type 16 as a contributing
    type and lets the water/bank masks clear it, whereas any nonzero water weight here is
    Unclassified. ``volcanic_context`` (see volcanic_context()) moves the
    VOLCANIC_CONTEXT_FAMILY types to their volcanic family.
    """
    primary, secondary, blend_byte, _road = sample
    if not 0 <= blend_byte <= 255:
        _fail("ACTC blend byte is out of range")
    weights: dict[str, Fraction] = {}
    for terrain_type, numerator in ((primary, 255 - blend_byte), (secondary, blend_byte)):
        if numerator == 0:
            continue
        family = (
            VOLCANIC_CONTEXT_FAMILY.get(terrain_type) if volcanic_context else None
        ) or TERRAIN_FAMILY.get(terrain_type)
        if family is None:
            # Water, unclassified, an identity above 31, or the 0xFF outside-world sample.
            return UNCLASSIFIED
        weights[family] = weights.get(family, Fraction(0)) + Fraction(numerator, 255)
    if len(weights) == 1:
        (dominant,) = weights
        return FamilySample(dominant, None, Fraction(0))
    (first, first_weight), (second, second_weight) = weights.items()
    if first_weight == second_weight:
        # Unreachable with k/255 and (255-k)/255 weights; kept so a future encoding
        # cannot silently pick a winner.
        _fail("two dressing families tie exactly on one texel")
    if first_weight > second_weight:
        return FamilySample(first, second, second_weight)
    return FamilySample(second, first, first_weight)


def classify(control, word: int, x: int, y: int) -> FamilySample:
    """Classify the texel at landblock-local ``(x, y)`` of ``word``, wrapping into neighbours
    as the compact producer does. Outside the finite world is Unclassified. Contextual types
    (SemiBarrenRock) consult volcanic_texel_context at the same wrapped texel."""
    sample = production._temperate_control_sample(control, word, x, y)
    primary, secondary, blend_byte, _road = sample
    needs_context = (
        (blend_byte != 255 and primary in VOLCANIC_CONTEXT_FAMILY)
        or (blend_byte != 0 and secondary in VOLCANIC_CONTEXT_FAMILY)
    )
    return classify_texel(
        sample,
        volcanic_context=volcanic_texel_context(control, word, x, y) if needs_context else False,
    )


def interpolate(dominant_value: float, secondary_value: float, sample: FamilySample) -> float:
    """Blend an INTERPOLATED_PARAMETERS value between the dominant and secondary family."""
    if sample.secondary is None:
        return dominant_value
    fraction = float(sample.blend)
    return dominant_value * (1.0 - fraction) + secondary_value * fraction
