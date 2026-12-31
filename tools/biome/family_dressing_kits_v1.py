"""The family dressing producer's kit and species tables (ADR 0030 section 14).

Moved verbatim out of `family_dressing_v1` (which re-exports every name) so the producer
stays a readable size: the on-disk species and kit codes, the stream tables the corner
modules feed, and the rule constants and seed layout the recipe document binds.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import contracts_v1 as contracts
from tools.biome import corner_accents_v1 as corner_accents
from tools.biome import desert_corner_v1 as desert_corner
from tools.biome import snow_corner_v1 as snow_corner
from tools.biome import temperate_outcrop_v1 as temperate_outcrop
from tools.biome import volcanic_corner_v1 as volcanic_corner
from tools.biome import volcanic_wall_v1 as volcanic_wall
from tools.biome import family_v1 as family
from tools.biome import production_v1 as production
from tools.biome.family_dressing_format_v1 import ALIGN_SURFACE, ALIGN_UPRIGHT, BLOCK_CM, Species

CLEARANCE_RADIUS_CM = production.REMASTERED_FINE_CLEARANCE_RADIUS_CM


@dataclass(frozen=True)
class Kit:
    key: str
    family: str
    recipe_revision: int
    density: int  # admitted share out of 256 on a pure texel; interpolates to 0 at a boundary
    jitter_max_cm: int
    min_scale: float
    max_scale: float


_FINE_FLAGS = (
    contracts.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE | contracts.PLACEMENT_FLAG_REMASTERED_ONLY
)
_MICRO = contracts.Layer.MICRO
_AGGREGATE = contracts.ResponseClass.MICRO_AGGREGATE

# Index order is the on-disk species code; append, never reorder.
SPECIES: tuple[Species, ...] = (
    # The forest grass is a ~4 m multi-card mat, not a point-rooted plant: upright, it floats
    # downhill and buries uphill on any slope, so it follows the terrain triangle.
    Species("species/grass-blade", _MICRO, _AGGREGATE, ALIGN_SURFACE,
            _FINE_FLAGS | contracts.PLACEMENT_FLAG_REQUIRED),
    Species("species/grass-blade-b", _MICRO, _AGGREGATE, ALIGN_SURFACE,
            _FINE_FLAGS | contracts.PLACEMENT_FLAG_REQUIRED),
    Species("species/fern-clump", _MICRO, _AGGREGATE, ALIGN_UPRIGHT, _FINE_FLAGS),
    Species("species/fern-clump-b", _MICRO, _AGGREGATE, ALIGN_UPRIGHT, _FINE_FLAGS),
    Species("species/desert-pebble", _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS),
    Species("species/desert-shrub", _MICRO, _AGGREGATE, ALIGN_UPRIGHT, _FINE_FLAGS),
    Species("species/desert-story-scatter", _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS),
    Species("species/dry-tuft", _MICRO, _AGGREGATE, ALIGN_UPRIGHT, _FINE_FLAGS),
    Species("species/sandstone-shard", _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS),
    # The desert stream kits (issue #1303): the Local corner's 17 species in its own index
    # order, upright or surface-following as the corner places them.
    *(
        Species(
            key, _MICRO, _AGGREGATE,
            ALIGN_UPRIGHT if index in desert_corner.UPRIGHT_INDICES else ALIGN_SURFACE,
            _FINE_FLAGS,
        )
        for index, key in enumerate(desert_corner.SPECIES)
    ),
)
# The tundra kits (issue #1303): the snow corner's species in its own index order, minus the
# one row the desert corner already placed (herb-wormwood is upright in both).
SPECIES = (
    *SPECIES,
    *(
        Species(
            key, _MICRO, _AGGREGATE,
            ALIGN_UPRIGHT if index in snow_corner.UPRIGHT_INDICES else ALIGN_SURFACE,
            _FINE_FLAGS,
        )
        for index, key in enumerate(snow_corner.SPECIES)
        if key not in {row.key for row in SPECIES}
    ),
)
# The volcanic kits (issue #1303): the wall's four fitted plates and the relief formation's five
# fracture pieces, all surface-following (both corners store the terrain plane's pitch/roll).
VOLCANIC_WALL_SPECIES = tuple("species/volcanic-wall-" + asset for asset in volcanic_wall.ASSETS)
SPECIES = (
    *SPECIES,
    *(Species(key, _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS) for key in VOLCANIC_WALL_SPECIES),
    *(Species(key, _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS) for key in volcanic_corner.SPECIES),
)
# The temperate meadow kits: Holtburg's accepted ground cover, taken world-wide over the
# authored turf. Small upright tufts in noise-driven clusters replace the 4 m forest-floor mats,
# which read as dark blotches on slopes and spiky rows on the flats. The fine grass carries the
# flats, the darker hill tint carries slopes; clover, white flowers and ferns are accents.
MEADOW_TUFT_SPECIES = ("species/holtburg-fine-grass", "species/holtburg-hill-grass")
MEADOW_ACCENT_SPECIES = (
    "species/holtburg-creeping-weed", "species/holtburg-white-flowers", "species/holtburg-hill-fern",
    "species/holtburg-dry-grass", "species/holtburg-hillside-scrub",
)
# Issue #2707: the low, wide meadow mats root their blades across a disc nearly as wide as the
# plant (the tuft's is 46 cm, the clover's 21 cm, at scale 1), so upright on a slope they float
# downhill by about radius x gradient, more than their own height on a hillside. They follow the
# terrain triangle, as the forest grass mats do. The fern and the scrub stand on a narrow base and
# stay upright; the root sink (MEADOW_BASE_RADII_CM) seats them.
MEADOW_SURFACE_SPECIES = frozenset((
    *MEADOW_TUFT_SPECIES, "species/holtburg-creeping-weed", "species/holtburg-white-flowers",
    "species/holtburg-dry-grass",
))
SPECIES = (
    *SPECIES,
    *(Species(key, _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS | contracts.PLACEMENT_FLAG_REQUIRED)
      for key in MEADOW_TUFT_SPECIES),
    *(Species(key, _MICRO, _AGGREGATE,
              ALIGN_SURFACE if key in MEADOW_SURFACE_SPECIES else ALIGN_UPRIGHT, _FINE_FLAGS)
      for key in MEADOW_ACCENT_SPECIES),
)
# The forest accents (ADR 0049 P4): the temperate corner's accent species in its own index
# order, minus yarrow, which the tundra rows already placed (upright in both). The fern and
# the herbs stand upright; rock, mushrooms and twigs follow the ground.
SPECIES = (
    *SPECIES,
    *(
        Species(key, _MICRO, _AGGREGATE,
                ALIGN_UPRIGHT if corner_accents.upright(index) else ALIGN_SURFACE, _FINE_FLAGS)
        for index, key in enumerate(corner_accents.SPECIES)
        if key not in {row.key for row in SPECIES}
    ),
    *(
        Species(key, _MICRO, _AGGREGATE, ALIGN_SURFACE, _FINE_FLAGS)
        for key in temperate_outcrop.SPECIES
        if key not in {row.key for row in SPECIES}
    ),
)
# Preserve the original candidate codes (including story scatter and roots)
# so older tiers keep working and neighbouring streams keep their clearances.
DESERT_GROUND_VARIANTS = {
    "fallen-limb": 1, "broken-branch": 1, "layered-slab": 3,
    "clay-pan": 3, "cushion": 3, "succulent": 3, "pavement": 16,
    "dry-frond": 6,
}
# The matching edges make a single field. Thinning individual tiles at lower
# quality leaves square holes and cuts off the transition to bare sand.
SPECIES += tuple(
    Species(f"species/desert-{name}-{i:02d}", _MICRO, _AGGREGATE, ALIGN_SURFACE,
            _FINE_FLAGS | contracts.PLACEMENT_FLAG_REQUIRED if name == "pavement" else _FINE_FLAGS)
    for name, count in DESERT_GROUND_VARIANTS.items() for i in range(count)
)
SPECIES_INDEX = {row.key: index for index, row in enumerate(SPECIES)}

# Index order is the on-disk kit code; append, never reorder. The two temperate kits share
# one candidate seed, as the Local fine recipe's base and accent rows do.
KIT_TEMPERATE_BASE = Kit(
    "kit/temperate-fine-base", family.TEMPERATE, production.FINE_FOREST_RECIPE_REVISION,
    256, production.REMASTERED_FINE_FOREST_JITTER_MAX_CM,
    production.REMASTERED_FINE_FOREST_BASE_MIN_SCALE,
    production.REMASTERED_FINE_FOREST_BASE_MAX_SCALE,
)
KIT_TEMPERATE_ACCENT = Kit(
    "kit/temperate-fine-accent", family.TEMPERATE, production.FINE_FOREST_RECIPE_REVISION,
    production.REMASTERED_FINE_FERN_THRESHOLD, production.REMASTERED_FINE_FOREST_JITTER_MAX_CM,
    production.REMASTERED_FINE_MIN_SCALE, production.REMASTERED_FINE_MAX_SCALE,
)
KIT_DESERT_FINE = Kit(
    "kit/desert-fine", family.DESERT, production.RECIPE_REVISION,
    production.REMASTERED_FINE_DESERT_ADMISSION_THRESHOLD, production.REMASTERED_FINE_JITTER_MAX_CM,
    production.REMASTERED_FINE_MIN_SCALE, production.REMASTERED_FINE_MAX_SCALE,
)
# The desert corner's four candidate streams as world-wide kits (issue #1303). Density 256:
# a pure desert texel admits every candidate its stream's patch noise keeps, and the share
# fades to zero across a family boundary like every other kit. The stream itself jitters
# the candidate, so jitter_max_cm records the stream's own reach.
KIT_DESERT_POCKETS = Kit(
    "kit/desert-pockets", family.DESERT, desert_corner.REVISION, 256,
    desert_corner.STREAM_RULES["pockets"]["jitter_cm"],
    desert_corner.SCALE_MIN, desert_corner.SCALE_MIN + desert_corner.SCALE_RANGE,
)
KIT_DESERT_BROAD_STROKES = Kit(
    "kit/desert-broad-strokes", family.DESERT, desert_corner.BROAD_STROKES_REVISION, 256,
    desert_corner.STREAM_RULES["broad_strokes"]["jitter_cm"],
    desert_corner.SCALE_MIN, desert_corner.SCALE_MIN + desert_corner.SCALE_RANGE,
)
KIT_DESERT_UNDERSTORY = Kit(
    "kit/desert-understory", family.DESERT, desert_corner.UNDERSTORY_REVISION, 256,
    desert_corner.STREAM_RULES["understory"]["jitter_cm"],
    desert_corner.SCALE_MIN, desert_corner.SCALE_MIN + desert_corner.SCALE_RANGE,
)
KIT_DESERT_GROUND_BASELINE = Kit(
    "kit/desert-ground-baseline", family.DESERT, desert_corner.GROUND_BASELINE_REVISION, 256,
    desert_corner.STREAM_RULES["ground_baseline"]["jitter_cm"],
    desert_corner.SCALE_MIN, desert_corner.SCALE_MIN + desert_corner.SCALE_RANGE,
)
# The snow corner's four open-ground streams as world-wide tundra kits (issue #1303): slate
# shelves with their band and chips, lore-plant pockets, grass clusters and melt-seam stones.
# The curated foreground composition (contact anchors, dry cushions, the mixed evergreen
# ribbon and its juniper pool) stays hero-only. Scale is decided per species and per texel by
# the corner's surface_variant, so the kit range below is that rule's envelope, not a roll.
KIT_TUNDRA_SHELVES = Kit(
    "kit/tundra-shelves", family.SNOW, snow_corner.REVISION, 256,
    snow_corner.STREAM_RULES["shelves"]["grid_cm"] // 2, .78, 2.20,
)
KIT_TUNDRA_HERBS = Kit(
    "kit/tundra-herbs", family.SNOW, snow_corner.REVISION, 256,
    snow_corner.STREAM_RULES["herbs"]["grid_cm"] // 2, .68, 1.30,
)
KIT_TUNDRA_GRASS = Kit(
    "kit/tundra-grass", family.SNOW, snow_corner.REVISION, 256,
    snow_corner.STREAM_RULES["grass"]["grid_cm"] // 2, .85, 2.30,
)
KIT_TUNDRA_STONES = Kit(
    "kit/tundra-stones", family.SNOW, snow_corner.REVISION, 256,
    snow_corner.STREAM_RULES["stones"]["grid_cm"] // 2, .90, 2.20,
)
# The volcanic corners as world-wide kits (issue #1303). The wall is the caldera study's
# per-landblock seeded dart-throw of contour-aligned plate clusters on steep faces, fitted per
# vertex and thinned by footprint; the relief is the accepted fracture formation re-rolled per
# 96 m anchor on gentle exposed obsidian. The north-wall composition and the JSON ledges stay
# hero-only. Scale is the fit's own (the wall's uniform size ladder, the relief's sample scale
# times its retry ladder), so the kit range below is that rule's envelope, not a roll.
KIT_VOLCANIC_WALL = Kit(
    "kit/volcanic-wall", family.OBSIDIAN, volcanic_wall.REVISION, 256, BLOCK_CM // 2, .35, 1.20,
)
KIT_VOLCANIC_RELIEF = Kit(
    "kit/volcanic-relief", family.OBSIDIAN, volcanic_corner.REVISION, 256,
    volcanic_corner.FORMATION_RULES["jitter_cm"], .19, .90,
)
# The meadow kits replace the two fine-forest kits above, which stay in the table only so
# the on-disk kit codes do not move. Tufts: a 6 m lattice cell holds MEADOW_TUFTS_MIN..MAX
# tufts by a world-absolute cluster field. Accents: one roll per cell at the kit density.
MEADOW_REVISION = 1
KIT_TEMPERATE_MEADOW = Kit("kit/temperate-meadow", family.TEMPERATE, MEADOW_REVISION, 256, 0, .80, 1.30)
KIT_TEMPERATE_MEADOW_ACCENT = Kit(
    "kit/temperate-meadow-accent", family.TEMPERATE, MEADOW_REVISION, 56, 0, .45, 2.30,
)
# The lawn (ADR 0049): a region-only carpet of small fine-grass roots on a jittered sub-lattice
# of each 6 m meadow cell, as Holtburg's town lawn was. Its recipe density is 0, so it places
# nothing until a region raises `kit/temperate-lawn.density` (the admission probability).
LAWN_REVISION = 1
KIT_TEMPERATE_LAWN = Kit("kit/temperate-lawn", family.TEMPERATE, LAWN_REVISION, 0, 0, .40, .55)
# The corners' hero compositions as region-only kits (ADR 0049 P4). Each recipe density is 0:
# a kit places nothing until a region raises its `density`, which is then the probability that a
# colony, cluster or candidate of its stream is planted. Forest accents: the temperate corner's
# fern, moss rock, mushroom, twig and herb colonies. Tundra foreground: the snow corner's dry
# cushions and embedded slate shelves. Tundra ribbon: its evergreen ribbon and juniper pool.
# Volcanic outcrop field: the caldera's north-wall outcrop clusters. Scale is each rule's own,
# so the kit range below is that rule's envelope, not a roll.
FOREST_ACCENT_REVISION = 1
KIT_TEMPERATE_FOREST_ACCENT = Kit(
    "kit/temperate-forest-accent", family.TEMPERATE, FOREST_ACCENT_REVISION, 0, 0, .65, 1.18,
)
KIT_TUNDRA_FOREGROUND = Kit(
    "kit/tundra-foreground", family.SNOW, snow_corner.COMPOSITION_REVISION, 0,
    snow_corner.COMPOSITION_RULES["cushions"]["jitter_cm"], .58, 2.20,
)
KIT_TUNDRA_RIBBON = Kit(
    "kit/tundra-ribbon", family.SNOW, snow_corner.COMPOSITION_REVISION, 0,
    snow_corner.COMPOSITION_RULES["ribbon"]["jitter_cm"], .82, 2.10,
)
KIT_VOLCANIC_OUTCROP_FIELD = Kit(
    "kit/volcanic-outcrop-field", family.OBSIDIAN, volcanic_wall.REVISION, 0, BLOCK_CM // 2, .35, 1.35,
)
# The lawn's clutter (LAWN_CLUTTER_SHARE): lawn roots drawn as weeds, crabgrass, flowers or a
# twig. A kit of its own, so the lawn's shape fields (a region's lawn height) leave it its own size
# and the lawn stays the rows that ignore the settlement keepout. Its scale is per species.
KIT_TEMPERATE_LAWN_CLUTTER = Kit("kit/temperate-lawn-clutter", family.TEMPERATE, LAWN_REVISION, 0, 0, .55, 1.80)
KIT_TEMPERATE_HILLSIDE_OUTCROP = Kit(
    "kit/temperate-hillside-outcrop", family.TEMPERATE, temperate_outcrop.REVISION, 256, 0, .35, 1.25,
)
KIT_DESERT_GROUND = Kit("kit/desert-ground", family.DESERT, 5, 256, 0, .50, 1.10)
KITS: tuple[Kit, ...] = (
    KIT_TEMPERATE_BASE, KIT_TEMPERATE_ACCENT, KIT_DESERT_FINE, KIT_DESERT_POCKETS,
    KIT_DESERT_BROAD_STROKES, KIT_DESERT_UNDERSTORY, KIT_DESERT_GROUND_BASELINE,
    KIT_TUNDRA_SHELVES, KIT_TUNDRA_HERBS, KIT_TUNDRA_GRASS, KIT_TUNDRA_STONES,
    KIT_VOLCANIC_WALL, KIT_VOLCANIC_RELIEF, KIT_TEMPERATE_MEADOW, KIT_TEMPERATE_MEADOW_ACCENT,
    KIT_TEMPERATE_LAWN, KIT_TEMPERATE_FOREST_ACCENT, KIT_TUNDRA_FOREGROUND, KIT_TUNDRA_RIBBON,
    KIT_VOLCANIC_OUTCROP_FIELD, KIT_TEMPERATE_LAWN_CLUTTER, KIT_TEMPERATE_HILLSIDE_OUTCROP,
    KIT_DESERT_GROUND,
)
KIT_INDEX = {kit.key: index for index, kit in enumerate(KITS)}
VOLCANIC_WALL_DOMAIN = "MattekarBiomeFamilyVolcanicWallV1"
VOLCANIC_RELIEF_DOMAIN = "MattekarBiomeFamilyVolcanicReliefV1"
# Texel blend types each volcanic kit dresses world-wide. The wall keeps the caldera study's
# set: obsidian, transition rock (14) and dry ash. SemiBarrenRock (14) carries the wall only in
# a volcanic landblock (family_v1.VOLCANIC_CONTEXT_FAMILY); some 7,100 blocks hold it with no
# obsidian, lava or ash, and there it is grass-and-rock hillside that the temperate kit dresses
# (_volcanic_wall_terrain_types). The relief keeps the corner's exposed-obsidian-only rule.
# Cooling lava (25) is never dressed by either.
VOLCANIC_WALL_TERRAIN_TYPES = volcanic_wall.CALDERA_TERRAIN_TYPES
VOLCANIC_RELIEF_TERRAIN_TYPES = volcanic_corner.TERRAIN_TYPES
VOLCANIC_RELIEF_SPECIES = tuple(SPECIES_INDEX[key] for key in volcanic_corner.SPECIES)
# Stream order is placement order: earlier streams claim ground first, as in the corner.
# (kit, desert_corner.STREAM_RULES key, seed domain, patch salt, patch cutoff or None).
DESERT_STREAMS: tuple[tuple[Kit, str, str, int | None, float | None], ...] = (
    (KIT_DESERT_POCKETS, "pockets", "MattekarBiomeFamilyDesertPocketsV1",
     desert_corner.POCKET_PATCH_SALT, desert_corner.POCKET_PATCH_THRESHOLD),
    (KIT_DESERT_BROAD_STROKES, "broad_strokes", "MattekarBiomeFamilyDesertBroadStrokesV1",
     desert_corner.BROAD_STROKES_PATCH_SALT, desert_corner.BROAD_STROKES_PATCH_THRESHOLD),
    (KIT_DESERT_UNDERSTORY, "understory", "MattekarBiomeFamilyDesertUnderstoryV1",
     desert_corner.UNDERSTORY_PATCH_SALT, desert_corner.UNDERSTORY_PATCH_THRESHOLD),
    (KIT_DESERT_GROUND_BASELINE, "ground_baseline", "MattekarBiomeFamilyDesertGroundBaselineV1",
     None, None),
)
DESERT_STREAM_SPECIES = tuple(SPECIES_INDEX[key] for key in desert_corner.SPECIES)
DESERT_STREAM_RADII_CM = desert_corner.RADII_CM
DESERT_STREAM_MAX_SLOPE_DEGREES = desert_corner.MAX_SLOPE_DEGREES
DESERT_STREAM_MAX_SUPPORT_GAP_CM = desert_corner.MAX_SUPPORT_GAP_CM
# Stream order is placement order, as in the corner: shelves claim ground first, stones last.
# (kit, snow_corner stream function, snow_corner.STREAM_RULES key, seed domain).
TUNDRA_STREAMS: tuple[tuple[Kit, object, str, str], ...] = (
    (KIT_TUNDRA_SHELVES, snow_corner.shelf_stream, "shelves", "MattekarBiomeFamilyTundraShelvesV1"),
    (KIT_TUNDRA_HERBS, snow_corner.herb_stream, "herbs", "MattekarBiomeFamilyTundraHerbsV1"),
    (KIT_TUNDRA_GRASS, snow_corner.grass_stream, "grass", "MattekarBiomeFamilyTundraGrassV1"),
    (KIT_TUNDRA_STONES, snow_corner.stone_stream, "stones", "MattekarBiomeFamilyTundraStonesV1"),
)
TUNDRA_SPECIES = tuple(SPECIES_INDEX[key] for key in snow_corner.SPECIES)
TUNDRA_RADII_CM = snow_corner.RADII_CM
TUNDRA_ADMISSION_RADII_CM = snow_corner.ADMISSION_RADII_CM
TUNDRA_SLOPE_DEGREES = snow_corner.SLOPE_DEGREES
# The exposed-ground blend the corner's surface_variant and melt-seam gates read. The corner
# knows only BarrenRock (0) because its study admits types 0, 2 and 15; world-wide the snow
# family also owns SedimentaryRock (13), which is exposed rock to the same rules.
TUNDRA_ROCK_TERRAIN_TYPES = frozenset((0, 13))
# The largest spacing radius a tundra row can reserve: the slate shelf's 340 cm admission
# radius at its 1.0 ceiling (surface_variant scales every other species below that reach).
TUNDRA_MAX_SPACING_RADIUS_CM = 340
SCENERY_MASK_SIDE = 128  # the 150 cm footprint mask the stream kits read, as the corner does
# Reserved footprints are bucketed at this pitch. One ring of neighbour buckets covers every
# overlap only while the pitch exceeds the largest reach: two stream footprints at their
# maximum scale, or one against the fine kit's clearance radius; the check keeps a retune honest.
_RESERVE_BUCKET_CM = 700
_MAX_STREAM_RADIUS_CM = max(
    -(-max(DESERT_STREAM_RADII_CM) * contracts._q16_16(KIT_DESERT_POCKETS.max_scale) // 65536),
    TUNDRA_MAX_SPACING_RADIUS_CM,
)
_MAX_RESERVE_REACH_CM = max(_MAX_STREAM_RADIUS_CM + CLEARANCE_RADIUS_CM, 2 * _MAX_STREAM_RADIUS_CM)
if _RESERVE_BUCKET_CM <= _MAX_RESERVE_REACH_CM:
    raise AssertionError("family dressing reserve bucket does not cover the largest footprint reach")
# tan(50 deg) in Q16. The grass mats follow the terrain triangle, so they hold any AC hillside;
# only cliff faces stay bare. (Compact coverage keeps its own 42 deg ceiling.)
TEMPERATE_SLOPE_MAX_Q16 = 78103
# Meadow rules. The short-grass coverage carries the ground; the meadow is a light scatter
# with accents (a denser kit doubled the shipped tier for little visible gain). Cluster
# field: tufts per 6 m cell rise from MIN to MAX with a world-absolute
# noise sampled at MEADOW_FIELD_SCALE times the coverage noise's frequency (~30 m patches),
# so the ground reads as clumped meadow, not a lattice. Above MEADOW_HILL_SLOPE_Q16 (20 deg)
# a tuft always takes the darker hill tint. A tuft clears scenery through the 150 cm footprint mask
# over its own disc, as the stream kits do, so a tree costs its footprint, not a 24 m cell.
MEADOW_TUFTS_MIN = 0
MEADOW_TUFTS_MAX = 2
# ADR 0049: a `density` field above 1 fills a cell past MAX up to this many tuft slots (the
# meadow density's ceiling of 16 times MAX; about a lawn's worth of clumps per 6 m cell).
# Slots beyond the recipe's count are only reached when a region raises density, so the
# placement records at density <= 1 do not depend on it.
MEADOW_TUFTS_CAPACITY = 32
MEADOW_FIELD_SCALE = 3
MEADOW_FIELD_OFFSET_CM = (7_000_003, -5_000_011)
MEADOW_FLOWER_FIELD_OFFSET_CM = (-3_100_007, 9_400_013)
MEADOW_FLOWER_THRESHOLD = .62
MEADOW_HILL_SLOPE_Q16 = 23853  # tan(20 deg)
# Flat tufts are mostly the darker green hill tint, as Holtburg's read in town; this share
# of 256 keeps the lighter olive fine grass for variation. Slopes are all hill tint.
MEADOW_FLAT_OLIVE_SHARE = 77
MEADOW_TUFT_RADIUS_CM = 60
MEADOW_ACCENT_JITTER_CM = 250
# Accent choice per admitted cell, as cumulative shares of 256: clover, then fern; white
# flowers replace clover where the flower field is high. Scale ranges are per species.
MEADOW_ACCENT_CLOVER_SHARE = 160
# Region-only accents (ADR 0049): a cell takes dry grass, then hillside scrub, by these
# shares of 256 of its own seed byte before the clover/fern choice. Both are 0 in the recipe,
# so they appear only where a region raises their share.
MEADOW_ACCENT_DRY_GRASS_SHARE = 0
MEADOW_ACCENT_SCRUB_SHARE = 0
MEADOW_ACCENT_SCALES = {
    "species/holtburg-creeping-weed": (1.40, 2.30),
    "species/holtburg-white-flowers": (.80, 1.20),
    "species/holtburg-hill-fern": (.45, .75),
    "species/holtburg-dry-grass": (.85, 1.15),
    "species/holtburg-hillside-scrub": (.78, .94),
}
# A meadow plant's clearance radius at scale 1 is MEADOW_TUFT_RADIUS_CM unless its mesh reaches
# further: the hillside scrub's 1.87 x 1.78 m bounds reach about 141 cm from the root, and a lawn
# clutter twig keeps the forest accents' placement radius (corner_accents_v1.RADII_CM).
MEADOW_RADII_CM = {
    "species/holtburg-hillside-scrub": 142,
    "species/forest-fallen-twigs": corner_accents.RADII_CM[corner_accents.SPECIES.index("species/forest-fallen-twigs")],
}
# Issue #2707: the radius at scale 1 over which each meadow and lawn plant's mesh meets the ground
# (its lowest 2 cm of vertices; the tufts' covers the lawn clumps that replace them at runtime).
# Its root sinks by the largest gap between its plane (the triangle's, or level when upright) and
# the AC terrain under that disc: on a plain slope a surface mat sinks nothing, while a crest, a
# triangle split, or an upright plant's downhill side seats the plant on the ground.
MEADOW_BASE_RADII_CM = {
    "species/holtburg-fine-grass": 50, "species/holtburg-hill-grass": 50,
    "species/holtburg-creeping-weed": 22, "species/holtburg-white-flowers": 33,
    "species/holtburg-dry-grass": 31, "species/holtburg-hill-fern": 10,
    "species/holtburg-hillside-scrub": 21, "species/forest-fallen-twigs": 72,
}
MEADOW_TUFT_DOMAIN = "MattekarBiomeFamilyMeadowTuftV1"
MEADOW_ACCENT_DOMAIN = "MattekarBiomeFamilyMeadowAccentV1"
# Lawn roots: a LAWN_SIDE x LAWN_SIDE sub-lattice of each 6 m cell (50 cm pitch, about 4 roots
# per square metre at density 1, the old town carpet's 2.7 at 0.7), jittered within its square.
LAWN_SIDE = 12
LAWN_JITTER_CM = 20
LAWN_DOMAIN = "MattekarBiomeFamilyLawnRootV1"
# Town care's lawn (compact.ParentAdmission.care): the density by a building, before uncut
# patches thin it; a region may set more (Holtburg's common).
TOWN_LAWN_DENSITY = 0.8
# Lawn clutter: kept ground in a town is not a putting green. This share of admitted lawn roots
# draws low clutter instead of grass: weeds, crabgrass, a few flowers, the odd stick. It is the
# neutral of the `kit/temperate-lawn.clutter_share` field, so a region tunes it per town. The
# clutter draws under KIT_TEMPERATE_LAWN_CLUTTER.
LAWN_CLUTTER_SHARE = 0.1015625
# Town care keeps its paving clear: a lawn root where the runtime lays paving stones (road
# coverage at or above LAWN_PAVED_COVERAGE, where AcRoadPaving's stone support starts) survives
# only as the odd weed coming up between stones, LAWN_PAVED_WEED_SHARE of them (#2708). The
# meadow outside town keeps the looser feathered road thinning.
LAWN_PAVED_COVERAGE = 0.15
LAWN_PAVED_WEED_SHARE = 1 / 32
# (species, cumulative share of 256 of the species byte, scale range). The dry grass is flattened
# at runtime (FAcBiomeDressingPlacement::MakeLocalTransform), so it reads as a crabgrass patch.
LAWN_CLUTTER_SPECIES = (
    ("species/holtburg-creeping-weed", 120, (1.10, 1.80)),
    ("species/holtburg-dry-grass", 210, (.70, 1.00)),
    ("species/holtburg-white-flowers", 248, (.70, 1.00)),
    # Kept ground is swept: only the odd stick survives.
    ("species/forest-fallen-twigs", 256, (.55, .80)),
)

# ADR 0049 P4 field steering. A world stream kit's `density` (neutral 1; values above 1 act as
# 1) thins its candidates, so a region can clear ground for a prop or a composition. Where a
# density gates a colony, cluster or candidate, its probability is compared with a roll hashed
# from the field-roll domain, the landblock and the candidate, never a stream's own RNG, and the
# stream's draws are all taken first, so a field moves no other candidate.
FIELD_ROLL_DOMAIN = "MattekarBiomeFamilyFieldRollV1"
FOREST_ACCENT_DOMAIN = "MattekarBiomeFamilyForestAccentV1"
TUNDRA_FOREGROUND_DOMAIN = "MattekarBiomeFamilyTundraForegroundV1"
TUNDRA_RIBBON_DOMAIN = "MattekarBiomeFamilyTundraRibbonV1"
VOLCANIC_OUTCROP_DOMAIN = "MattekarBiomeFamilyVolcanicOutcropV1"
# Forest accents keep the corner's rules: rigid pieces follow the plane up to this slope and
# sit within this two-sided support gap; a mushroom colony needs this many surviving caps.
FOREST_ACCENT_MAX_SLOPE_DEGREES = 28
FOREST_ACCENT_MAX_SUPPORT_GAP_CM = 8
FOREST_ACCENT_MIN_MUSHROOMS = 5
FOREST_ACCENT_SPECIES = tuple(SPECIES_INDEX[key] for key in corner_accents.SPECIES)
# Tundra composition streams, in placement order (cushions and shelves before the ribbon, as
# the corner's foreground claimed its space): (kit, stream name, snow_corner stream function).
TUNDRA_COMPOSITION_STREAMS = (
    (KIT_TUNDRA_FOREGROUND, "cushions", snow_corner.cushion_stream),
    (KIT_TUNDRA_FOREGROUND, "shelves", snow_corner.shelf_stream),
    (KIT_TUNDRA_RIBBON, "ribbon", snow_corner.ribbon_stream),
    (KIT_TUNDRA_RIBBON, "juniper_pool", snow_corner.juniper_pool_stream),
)


TEMPERATE_BASE_DOMAIN = "MattekarBiomeFamilyTemperateBaseV1"
TEMPERATE_ACCENT_DOMAIN = "MattekarBiomeFamilyTemperateAccentV1"
FOREST_VARIANT_THRESHOLD = production.REMASTERED_FINE_FOREST_VARIANT_THRESHOLD
FOREST_VARIANTS = production.REMASTERED_FINE_FOREST_VARIANT_BY_BASE_SPECIES
DESERT_TUFT_THRESHOLD = production.REMASTERED_FINE_DESERT_TUFT_THRESHOLD
DESERT_VARIANTS = production.REMASTERED_FINE_DESERT_MICRO_VARIANTS
# Which seed bytes each rule reads, as [start, stop) slices of the 32-byte seed. Every
# producer read goes through _seed(); the layout is part of the recipe identity because
# moving a byte re-rolls every record just as changing a threshold does.
SEED_LAYOUT: dict[str, tuple[int, int]] = {
    "admission": (0, 1), "desert_tuft": (1, 2), "variant": (2, 3), "region_accent": (3, 4),
    "temperate_base_admission": (4, 5), "lawn_clutter": (5, 6), "lawn_clutter_species": (6, 7),
    "lawn_paved_weed": (7, 8), "scale": (8, 9), "yaw": (9, 11),
    "jitter_x": (11, 13), "jitter_y": (13, 15),
}
