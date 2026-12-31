import bisect
import collections
import hashlib
import json
import math
from pathlib import Path
import struct
import tempfile
import types
import unittest
from unittest import mock

from tools.biome import compact_coverage_v1 as compact
from tools.biome import contracts_v1 as contracts
from tools.biome import family_dressing_v1 as dressing
from tools.biome import family_v1 as family
from tools.biome import production_v1 as production

FLAT = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
ALL_PARENTS = compact._parent_admitted(FLAT, set())
TEMPERATE = bytes((3, 3, 0, 0))
DESERT = bytes((10, 10, 0, 0))
# The town lawn and its clutter grow where the keepout clears; every other kit keeps out.
LAWN_KITS = {dressing.KIT_INDEX["kit/temperate-lawn"], dressing.KIT_INDEX["kit/temperate-lawn-clutter"]}
# The desert colonies (#4241) leave much of any one test block bare; tests of a kit's own
# admission, spacing and fit run with every position inside a colony.
without_colonies = mock.patch.object(dressing.desert_corner, "in_colony", lambda *_args, **_kwargs: True)


def parents_with_building(cell_x: int, cell_y: int, block=FLAT):
    """The settlement keepout of ``block`` with one building in its parent cell (x, y)."""
    return compact._parent_admitted(
        block, {((block.word >> 8) * 8 + cell_x, (block.word & 0xFF) * 8 + cell_y)},
    )


def control_with(uniform: bytes, words=None) -> production.TerrainControl:
    words = words or {(x << 8) | y for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)}
    return production.TerrainControl(
        b"", 128, {w: production.TerrainControlEntry(0, uniform, 0, 0) for w in words}, bytes(32),
    )


def build_block(uniform: bytes, block=FLAT, parents=ALL_PARENTS, fine_mask=0, neighbours=None,
                scenery_mask=0):
    control = control_with(uniform)
    with mock.patch.object(dressing, "_WORKER_CONTROL", control):
        return dressing._build_block(
            (block.word, block, neighbours or {block.word: block}, parents, fine_mask, scenery_mask),
        )


_DEFAULT_BAKES = {}


def default_block(uniform: bytes):
    """build_block(uniform) with every other argument at its default, baked once per process.

    Call it only where nothing is patched but the colonies: the key carries the recipe hash and
    the colony and height functions the bake calls, so a bake under one of those patches never
    reads another's. The result is shared, so read it (records() copies the rows) and never
    mutate it; a determinism check bakes afresh with build_block."""
    key = (uniform, dressing.recipe_hash(), dressing.desert_corner.in_colony, production._position_height)
    if key not in _DEFAULT_BAKES:
        _DEFAULT_BAKES[key] = build_block(uniform)
    return _DEFAULT_BAKES[key]


def records(result):
    _word, base_z, _frames, record_bytes, _candidates, _per_kit = result
    return [
        (*dressing.RECORD.unpack_from(record_bytes, i * dressing.RECORD.size),)
        for i in range(len(record_bytes) // dressing.RECORD.size)
    ], base_z


def touching_pairs(discs, others=None):
    """Index pairs (i, j) of (x, y, radius) discs that touch or overlap -- squared distance
    <= (ri + rj) ** 2 -- between discs and others, or within discs (i < j) when others is
    None. The all-pairs answer, but each disc is compared only with the others inside its
    reach along x, so a block's few thousand placements check in milliseconds."""
    within = others is None
    others = discs if within else others
    if not others:
        return []
    order = sorted(range(len(others)), key=lambda j: others[j][0])
    xs = [others[j][0] for j in order]
    widest = max(radius for _x, _y, radius in others)
    pairs = []
    for i, (x, y, radius) in enumerate(discs):
        reach = radius + widest
        for j in order[bisect.bisect_left(xs, x - reach):bisect.bisect_right(xs, x + reach)]:
            if within and j <= i:
                continue
            other_x, other_y, other_radius = others[j]
            if (x - other_x) ** 2 + (y - other_y) ** 2 <= (radius + other_radius) ** 2:
                pairs.append((i, j))
    return pairs


def write_actc(path: Path, uniform_by_word: dict[int, bytes]) -> None:
    """A minimal ACTC v3 of uniform (kind 0) entries, as production.read_terrain_control reads."""
    words = sorted(uniform_by_word)
    out = bytearray(struct.pack("<4sIHI", b"ACTC", 3, 128, len(words)))
    for word in words:
        out += production.TERRAIN_CONTROL_ENTRY.pack(word, 0, 0, uniform_by_word[word], 0, 0)
    path.write_bytes(bytes(out))


class TableTests(unittest.TestCase):
    def test_table_round_trips_and_rejects_malformed_rows(self):
        kits, species = dressing.parse_table(dressing.table_bytes())
        self.assertEqual([k[0] for k in kits], [kit.key for kit in dressing.KITS])
        self.assertEqual(species, dressing.SPECIES)
        for row in species:
            self.assertEqual(row.flags & ~contracts.KNOWN_PLACEMENT_FLAGS, 0)
        table = dressing.table_bytes()
        for corrupt in (
            table[:-1],
            table + b"\0",
            table.replace(b"family/desert", b"family/marsss"),
        ):
            with self.assertRaises(dressing.FamilyDressingError):
                dressing.parse_table(corrupt)

    def test_recipe_hash_binds_kit_parameters_and_species_rows(self):
        before = dressing.recipe_hash()
        thinner = dressing.Kit(**{**dressing.KIT_DESERT_FINE.__dict__, "density": 48})
        with mock.patch.object(dressing, "KITS", (dressing.KIT_TEMPERATE_BASE,
                                                  dressing.KIT_TEMPERATE_ACCENT, thinner)):
            self.assertNotEqual(before, dressing.recipe_hash())
        upright = dressing.Species(**{**dressing.SPECIES[4].__dict__,
                                      "alignment": dressing.ALIGN_UPRIGHT})
        with mock.patch.object(dressing, "SPECIES", (*dressing.SPECIES[:4], upright,
                                                     *dressing.SPECIES[5:])):
            self.assertNotEqual(before, dressing.recipe_hash())
        # Every constant that decides which records a bake emits moves the hash too.
        for name, value in (
            ("CANDIDATE_DOMAIN", "MattekarBiomeFamilyCandidateV2"),
            ("TEMPERATE_BASE_DOMAIN", "x"),
            ("TEMPERATE_ACCENT_DOMAIN", "x"),
            ("SEED_LAYOUT", {**dressing.SEED_LAYOUT, "scale": (7, 8)}),
            ("FOREST_VARIANT_THRESHOLD", 64),
            ("FOREST_VARIANTS", {"species/grass-blade": "species/grass-blade"}),
            ("DESERT_TUFT_THRESHOLD", 33),
            ("DESERT_VARIANTS", ((255, "species/desert-shrub"),)),
            ("TEMPERATE_SLOPE_MAX_Q16", 1),
            ("CLEARANCE_RADIUS_CM", 301),
        ):
            with mock.patch.object(dressing, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        # And the emitted records follow the constants the hash binds (the fine kit's rows;
        # the stream kits have their own test class).
        fine = dressing.KIT_INDEX["kit/desert-fine"]
        pure = [r for r in records(default_block(DESERT))[0] if r[0] == fine]
        with mock.patch.object(dressing, "DESERT_TUFT_THRESHOLD", 256):
            tufts = [r for r in records(build_block(DESERT))[0] if r[0] == fine]
        self.assertEqual({r[1] for r in tufts}, {dressing.SPECIES_INDEX["species/dry-tuft"]})
        self.assertNotEqual(pure, tufts)
        # Moving a seed byte re-rolls the bake, so the layout the hash binds is the one read.
        swapped = {**dressing.SEED_LAYOUT, "scale": dressing.SEED_LAYOUT["variant"],
                   "variant": dressing.SEED_LAYOUT["scale"]}
        with mock.patch.object(dressing, "SEED_LAYOUT", swapped):
            rerolled = [r for r in records(build_block(DESERT))[0] if r[0] == fine]
        self.assertNotEqual(pure, rerolled)
        # Compare admission before the site pass, which retires a variant-dependent
        # subset of story sites. Remaining fine positions still share admission.
        with mock.patch.object(dressing.desert_ground, "ground_rows",
                               side_effect=lambda *args: (args[-1], 0)):
            admitted = [r[2:4] for r in records(build_block(DESERT))[0] if r[0] == fine]
            with mock.patch.object(dressing, "SEED_LAYOUT", swapped):
                self.assertEqual(admitted, [r[2:4] for r in records(build_block(DESERT))[0] if r[0] == fine])


class BlockBakeTests(unittest.TestCase):
    def test_the_bounded_caches_never_change_a_bake(self):
        """A tier worker lives for the whole world bake, so its derived caches (decoded control
        planes, noise lattice corners) start over when full. With limits of one entry they start
        over on nearly every lookup, and the bake is still the same."""
        from tools.biome import production_common_v1 as common
        from tools.biome import production_temperate_v1 as temperate
        expected = build_block(TEMPERATE)
        with mock.patch.object(common, "DECODED_PLANE_CACHE_LIMIT", 1), \
                mock.patch.object(temperate, "_NOISE_CORNER_LIMIT", 1):
            temperate._NOISE_CORNERS.clear()
            self.assertEqual(build_block(TEMPERATE), expected)

    def test_pure_temperate_texels_place_clustered_meadow_tufts_and_sparse_accents(self):
        rows, base_z = records(default_block(TEMPERATE))
        tufts = [r for r in rows if r[0] == dressing.KIT_INDEX["kit/temperate-meadow"]]
        accents = [r for r in rows if r[0] == dressing.KIT_INDEX["kit/temperate-meadow-accent"]]
        cells = dressing.LATTICE_SIDE ** 2
        self.assertEqual(len(rows), len(tufts) + len(accents))  # the forest mats are gone
        self.assertTrue(cells * 0.5 < len(tufts) < cells * dressing.MEADOW_TUFTS_MAX)
        self.assertTrue(0.15 < len(accents) / cells < 0.30)  # 56/256 = 0.22
        self.assertEqual(base_z, 0)
        # Flat ground mixes the hill-tint and olive tufts at the olive share; accents are clover,
        # flowers and ferns.
        self.assertEqual({dressing.SPECIES[r[1]].key for r in tufts}, set(dressing.MEADOW_TUFT_SPECIES))
        olive = sum(dressing.SPECIES[r[1]].key == "species/holtburg-fine-grass" for r in tufts) / len(tufts)
        self.assertAlmostEqual(olive, dressing.MEADOW_FLAT_OLIVE_SHARE / 256, delta=.05)
        self.assertTrue({dressing.SPECIES[r[1]].key for r in accents} <= set(dressing.MEADOW_ACCENT_SPECIES))
        self.assertEqual(len({r[1] for r in accents}), 3)
        # Clustered, not a lattice: the cluster field sets single and double cells.
        per_cell = collections.Counter((r[2] // 600, r[3] // 600) for r in tufts)
        # (A tuft's jitter can spill into the neighbouring 6 m square, so counts are by area.)
        self.assertTrue({1, dressing.MEADOW_TUFTS_MAX} <= set(per_cell.values()))
        # The tufts reach the block edge: no bare seam between landblocks.
        self.assertTrue(any(r[2] < 150 for r in tufts) and any(r[3] > dressing.BLOCK_CM - 150 for r in tufts))
        # Records are canonical: sorted by position, then kit, then species.
        self.assertEqual(rows, sorted(rows, key=lambda r: (r[2], r[3], r[0], r[1])))
        for _kit, species, x, y, z, yaw, scale in rows:
            self.assertTrue(0 <= x < dressing.BLOCK_CM and 0 <= y < dressing.BLOCK_CM)
            self.assertEqual(z, 0)
            self.assertTrue(-16384 <= yaw <= 16383)
            low, high = dressing.MEADOW_ACCENT_SCALES.get(
                dressing.SPECIES[species].key,
                (dressing.KIT_TEMPERATE_MEADOW.min_scale, dressing.KIT_TEMPERATE_MEADOW.max_scale))
            self.assertTrue(low - .001 <= scale / dressing.SCALE_UNIT <= high + .001)

    @without_colonies
    def test_pure_desert_texels_place_only_desert_species_at_the_desert_share(self):
        all_rows, _ = records(default_block(DESERT))
        self.assertTrue(all(dressing.KITS[r[0]].family == family.DESERT for r in all_rows))
        rows = [r for r in all_rows if r[0] == dressing.KIT_INDEX["kit/desert-fine"]]
        share = len(rows) / dressing.LATTICE_SIDE ** 2
        self.assertTrue(0.30 < share < 0.45)  # 96/256 = 0.375 on flat, fully supported ground
        desert_species = {dressing.SPECIES_INDEX[key] for key in (
            "species/desert-pebble", "species/desert-shrub",
            "species/dry-tuft", "species/sandstone-shard")}
        self.assertTrue({r[1] for r in rows} <= desert_species)
        self.assertGreaterEqual(len({r[1] for r in rows}), 4)

    @without_colonies
    def test_boundary_texels_thin_the_dominant_kit_and_never_run_the_secondary_kit(self):
        pure, _ = records(default_block(DESERT))
        # Desert primary at 155/255, temperate secondary at 100/255.
        mixed, _ = records(default_block(bytes((10, 3, 100, 0))))
        self.assertTrue(all(dressing.KITS[r[0]].family == family.DESERT for r in mixed))
        # Every kit's admission fades by the secondary weight. The lattice fine kit shows it
        # directly; the greedy streams are ground-limited, so the leading streams thin less
        # and the late sparse baseline may even gain the room they free. The block as a
        # whole still carries fewer desert rows.
        self.assertLess(len(mixed), len(pure) * 0.9)
        for kit, ceiling in ((dressing.KIT_DESERT_FINE, 0.8), (dressing.KIT_DESERT_POCKETS, 0.9),
                             (dressing.KIT_DESERT_BROAD_STROKES, 0.95)):
            index = dressing.KIT_INDEX[kit.key]
            pure_kit = sum(r[0] == index for r in pure)
            mixed_kit = sum(r[0] == index for r in mixed)
            self.assertLess(mixed_kit, pure_kit * ceiling, kit.key)
            self.assertGreater(mixed_kit, pure_kit * 0.4, kit.key)
        # Flip the weights: temperate dominates, desert never runs.
        flipped, _ = records(default_block(bytes((10, 3, 200, 0))))
        self.assertTrue(flipped)
        self.assertNotIn(dressing.KIT_INDEX["kit/desert-fine"], {r[0] for r in flipped})

    def test_water_unknown_road_and_source_flags_place_nothing(self):
        for uniform in (bytes((16, 16, 0, 0)), bytes((31, 31, 0, 0)), bytes((25, 25, 0, 0))):
            rows, _ = records(default_block(uniform))
            self.assertEqual(rows, [], uniform)
        # Road thinning is feathered on purpose (72-90 percent removed), never a hard cut.
        on_road, _ = records(default_block(bytes((3, 3, 0, 255))))
        self.assertLess(len(on_road), dressing.LATTICE_SIDE ** 2 * 0.15)
        self.assertGreater(len(on_road), 0)
        flagged = production.SourceBlock(0xA0A0, 1, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
        word, base_z, frames, record_bytes, candidates, per_kit = build_block(TEMPERATE, flagged)
        self.assertEqual((record_bytes, candidates, per_kit), (b"", 0, {}))
        self.assertEqual(len(frames), dressing.SURFACE_FRAME_BYTES)

    def test_parent_keepouts_statics_and_scenery_clear_their_neighbourhood(self):
        full, _ = records(default_block(TEMPERATE))
        # The long grass (not the town lawn, which grows there) outside any uncut patch.
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            kept, _ = records(build_block(TEMPERATE, parents=parents_with_building(3, 3)))
        kept = [r for r in kept if r[0] not in LAWN_KITS]
        self.assertLess(len(kept), len(full))
        self.assertFalse(any(7200 <= r[2] < 9600 and 7200 <= r[3] < 9600 for r in kept))
        # A 24 m static bit no longer bares its whole cell (regression: bare 24 m squares round
        # every tree); the statics clear through their 150 cm footprints instead.
        static = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 0, 0, 1 << (3 * 8 + 3), 0,
                                        bytes(32))
        self.assertEqual(records(build_block(TEMPERATE, static))[0], full)
        # Occupied 150 cm footprint cells clear every meadow plant whose disc touches them.
        occupied = [(x, y) for x in range(60, 68) for y in range(60, 68)]
        mask = sum(1 << (y * 128 + x) for x, y in occupied)
        scenery, _ = records(build_block(TEMPERATE, scenery_mask=mask))
        self.assertLess(len(scenery), len(full))
        for _kit, _species, x, y, _z, _yaw, scale in scenery:
            radius = round(dressing.MEADOW_TUFT_RADIUS_CM * scale / dressing.SCALE_UNIT)
            self.assertFalse(any(production._circle_intersects_cell(x, y, radius, cx, cy, 150)
                                 for cx, cy in occupied))

    def test_a_building_feathers_the_meadow_instead_of_baring_square_cells(self):
        # Regression: a building's dilated 24 m cells were bared whole, so the meadow stopped on
        # a straight grid line round every town. Now it thins with distance from the building.
        def distance(row):
            return math.hypot(max(7200 - row[2], 0, row[2] - 9600), max(7200 - row[3], 0, row[3] - 9600))

        with mock.patch.object(production, "_temperate_coverage_noise", return_value=.5):
            full, _ = records(build_block(TEMPERATE))
            kept, _ = records(build_block(TEMPERATE, parents=parents_with_building(3, 3)))
        kept = [r for r in kept if r[0] not in LAWN_KITS]
        inner, outer = compact.SETTLEMENT_CLEAR_INNER_CM, compact.SETTLEMENT_CLEAR_OUTER_CM
        self.assertFalse(any(distance(row) < inner for row in kept))
        self.assertEqual([r for r in kept if distance(r) >= outer], [r for r in full if distance(r) >= outer])
        band = [r for r in full if inner <= distance(r) < outer]
        kept_band = [r for r in kept if inner <= distance(r) < outer]
        self.assertGreater(len(kept_band), len(band) * .2)
        self.assertLess(len(kept_band), len(band) * .8)

    def test_coincident_rows_collapse_to_the_strict_order_the_reader_requires(self):
        # Regression: two meadow tufts on one centimetre broke the reader's strictly increasing
        # (x, y, kit, species) rule and the runtime failed the whole landblock empty.
        tuft = (dressing.KIT_INDEX["kit/temperate-meadow"], dressing.SPECIES_INDEX["species/holtburg-fine-grass"],
                300, 300, 0, 0, 4096)
        with mock.patch.object(dressing, "_temperate_rows", return_value=[tuft, tuft]):
            rows, _ = records(build_block(TEMPERATE))
        keys = [r[2] << 32 | r[3] << 16 | r[0] << 8 | r[1] for r in rows]
        self.assertTrue(all(a < b for a, b in zip(keys, keys[1:])))
        self.assertEqual(rows.count(tuft), 1)

    def test_temperate_grass_holds_hillsides_and_leaves_cliffs_bare(self):
        def ramp(rise_per_cell):
            heights = tuple(x * rise_per_cell for x in range(9) for _y in range(9))
            return production.SourceBlock(0xA0A0, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))

        tuft = dressing.KIT_INDEX["kit/temperate-meadow"]
        flat = [r for r in records(default_block(TEMPERATE))[0] if r[0] == tuft]
        # 45 degrees: a steep AC hillside keeps every tuft (regression: such hills sat bare),
        # all in the darker hill tint.
        hill = ramp(2400)
        rows, _ = records(build_block(TEMPERATE, block=hill, neighbours={0xA0A0: hill}))
        tufts = [r for r in rows if r[0] == tuft]
        self.assertEqual(len(tufts), len(flat))
        self.assertEqual({r[1] for r in tufts}, {dressing.SPECIES_INDEX["species/holtburg-hill-grass"]})
        # Slope 2 (63 degrees) is a cliff face.
        cliff = ramp(4800)
        self.assertEqual(records(build_block(TEMPERATE, block=cliff, neighbours={0xA0A0: cliff}))[0], [])

    def test_meadow_plants_sit_on_slopes_and_crests_instead_of_floating(self):
        # Issue #2707: an upright tuft's downhill side floated about radius x gradient over a
        # hillside, and a disc spanning a crest floated over the side that falls away. A ridge:
        # 30 degrees up to a crest along the vertex column x = 4, 30 degrees down beyond it.
        heights = tuple(1386 * (4 - abs(x - 4)) for x in range(9) for _y in range(9))
        ridge = production.SourceBlock(0xA0A0, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))
        rows, base_z = records(build_block(TEMPERATE, block=ridge, neighbours={0xA0A0: ridge}))
        cell = production.CELL_CENTIMETERS
        checked, sunk = collections.Counter(), collections.Counter()
        for kit, species, x, y, z, _yaw, scale in rows:
            if kit not in dressing._MEADOW_KITS:
                continue
            row = dressing.SPECIES[species]
            radius = dressing.MEADOW_BASE_RADII_CM[row.key] * scale / dressing.SCALE_UNIT
            if not (radius < x < dressing.BLOCK_CM - radius and radius < y < dressing.BLOCK_CM - radius):
                continue  # its disc reaches a neighbour this fixture does not load
            surface = row.alignment == dressing.ALIGN_SURFACE
            rise_x, rise_y = production._terrain_gradient(ridge, x, y) if surface else (0, 0)
            root, ground = base_z + z, production._position_height(ridge, x, y)
            for step in range(32):
                dx, dy = radius * math.cos(step * math.tau / 32), radius * math.sin(step * math.tau / 32)
                plane = root + (rise_x * dx + rise_y * dy) / cell
                self.assertLessEqual(plane - production._position_height(ridge, round(x + dx), round(y + dy)),
                                     1.5, (row.key, x, y))
            if radius - 2 <= abs(x - 4 * cell) < radius:
                continue  # grazes the crest by under a centimetre's gap
            spans_crest = abs(x - 4 * cell) < radius
            checked[surface, spans_crest] += 1
            sunk[surface, spans_crest] += root < ground
            if surface and not spans_crest:
                self.assertEqual(root, ground, (row.key, x, y))  # a mat on a plain slope is not buried
        # Surface mats sink only where they span the crest; upright ferns sink on any slope.
        self.assertTrue(checked[True, True] and sunk[True, True] == checked[True, True], (checked, sunk))
        self.assertTrue(checked[False, False] and sunk[False, False] == checked[False, False], (checked, sunk))

    def test_semibarren_rock_is_grass_ground_unless_its_block_is_volcanic(self):
        # Pure SemiBarrenRock (14): the temperate kits, the same rows as pure temperate ground.
        plain, _ = records(default_block(bytes((14, 14, 0, 0))))
        self.assertEqual(plain, records(default_block(TEMPERATE))[0])
        # A trace of dry ash anywhere in the block makes it volcanic: no temperate rows.
        volcanic, _ = records(default_block(bytes((14, 26, 1, 0))))
        self.assertFalse({dressing.KITS[r[0]].family for r in volcanic} & {family.TEMPERATE})

    def test_desert_surface_species_reject_slopes_beyond_their_policy(self):
        # A uniform 45-degree slope along X (2400 cm rise per cell) exceeds every surface
        # species ceiling and the shrub/tuft ceilings, so nothing is placed.
        heights = tuple(x * 2400 for x in range(9) for _y in range(9))
        steep = production.SourceBlock(0xA0A0, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))
        rows, _ = records(build_block(DESERT, steep, neighbours={0xA0A0: steep}))
        self.assertEqual(rows, [])  # the stream kits' 28-degree ceiling rejects it too
        # A gentle 10-degree slope keeps every species and stores the exact triangle height.
        gentle_heights = tuple(x * 423 for x in range(9) for _y in range(9))
        gentle = production.SourceBlock(0xA0A0, 0, (0,) * 81, gentle_heights, 0, 0, 0, 0, bytes(32))
        rows, base_z = records(build_block(DESERT, gentle, neighbours={0xA0A0: gentle}))
        self.assertTrue(rows)
        for _kit, _species, x, _y, z_delta, _yaw, _scale in rows:
            self.assertEqual(base_z + z_delta, production._position_height(gentle, x, _y))


class DesertStreamTests(unittest.TestCase):
    """The corner kit's four streams as world-wide desert kits (issue #1303)."""

    STREAM_KITS = ("kit/desert-pockets", "kit/desert-broad-strokes", "kit/desert-understory",
                   "kit/desert-ground-baseline")

    def setUp(self):
        patcher = without_colonies
        patcher.start()
        self.addCleanup(patcher.stop)

    def stream_rows(self, fresh=False, **kwargs):
        rows, base_z = records(build_block(DESERT, **kwargs) if kwargs or fresh else default_block(DESERT))
        indices = {dressing.KIT_INDEX[key] for key in self.STREAM_KITS}
        return [r for r in rows if r[0] in indices], [r for r in rows if r[0] not in indices], base_z

    def test_stream_species_override_changes_the_recipe_and_emitted_records(self):
        streams, fine, _ = self.stream_rows()
        self.assertGreater(len({row[1] for row in streams}), 1)
        recipe = dressing.recipe_hash()
        replacement = (dressing.DESERT_STREAM_SPECIES[0],) * len(dressing.DESERT_STREAM_SPECIES)
        with mock.patch.object(dressing, "DESERT_STREAM_SPECIES", replacement):
            self.assertNotEqual(recipe, dressing.recipe_hash())
            changed, unchanged_fine, _ = self.stream_rows(fresh=True)
        self.assertEqual(len(changed), len(streams))
        self.assertEqual({row[1] for row in changed}, {replacement[0]})
        self.assertEqual(unchanged_fine, fine)

    def test_pure_desert_runs_every_stream_with_the_corner_species_and_scale_range(self):
        streams, fine, _ = self.stream_rows()
        self.assertTrue(fine)
        by_kit = {key: [r for r in streams if r[0] == dressing.KIT_INDEX[key]] for key in self.STREAM_KITS}
        for key, rows in by_kit.items():
            self.assertGreater(len(rows), 20, key)
        # Roughly the corner's proportions on open ground: pockets carry most of the count,
        # the sparse 5 m baseline the least, and the whole stream set is a few thousand rows.
        self.assertGreater(len(by_kit["kit/desert-pockets"]), len(by_kit["kit/desert-ground-baseline"]))
        self.assertTrue(1000 < len(streams) < 6000, len(streams))
        stream_species = {r[1] for r in streams}
        corner = {dressing.SPECIES_INDEX[key] for key in dressing.desert_corner.SPECIES}
        self.assertTrue(stream_species <= corner)
        # Without retained scenery nearby the sheltered species never place, and every wind
        # grass row stood on the denser patch instead.
        sheltered = {dressing.DESERT_STREAM_SPECIES[i] for i in dressing.desert_corner.SHELTERED_INDICES}
        self.assertFalse(stream_species & sheltered)
        self.assertGreaterEqual(len(stream_species), 10)
        for _kit, _species, x, y, z, yaw, scale in streams:
            self.assertTrue(0 <= x < dressing.BLOCK_CM and 0 <= y < dressing.BLOCK_CM)
            self.assertEqual(z, 0)
            self.assertTrue(-16384 <= yaw <= 16383)
            self.assertTrue(0.8999 <= scale / dressing.SCALE_UNIT <= 1.1001)  # x4096 quantised
        self.assertEqual(streams, self.stream_rows(fresh=True)[0])  # deterministic

    def test_desert_slivers_between_lattice_centres_still_run_the_streams(self):
        # Desert on texel columns 0 and 1 of every four, temperate on 2 and 3: every 6 m fine
        # lattice centre (column 2 of its cell) is temperate, so the fine desert kit never
        # runs, yet the 2 m streams find the 3 m desert strips.
        control = control_with(TEMPERATE)
        side = control.resolution
        index_plane = bytes(
            slot for _y in range(side) for x in range(side)
            for slot in ((10, 10) if x % 4 < 2 else (3, 3))
        )
        control._decoded[0xA0A0] = (index_plane, bytes(side * side * 2))
        with mock.patch.object(dressing, "_WORKER_CONTROL", control):
            rows, _ = records(dressing._build_block(
                (0xA0A0, FLAT, {0xA0A0: FLAT}, ALL_PARENTS, 0, 0),
            ))
        kits = {dressing.KITS[r[0]].key for r in rows}
        self.assertNotIn("kit/desert-fine", kits)
        self.assertIn("kit/desert-pockets", kits)
        self.assertIn("kit/desert-ground-baseline", kits)
        texel = dressing.BLOCK_CM // side
        for r in rows:
            if dressing.KITS[r[0]].key in self.STREAM_KITS:
                self.assertLess((r[2] // texel) % 4, 2)

    def test_streams_keep_the_fine_kit_envelope_and_never_overlap_each_other(self):
        streams, fine, _ = self.stream_rows()
        radii = dressing.DESERT_STREAM_RADII_CM
        corner_index = {dressing.DESERT_STREAM_SPECIES[i]: i for i in range(len(radii))}

        def radius(row):
            scale_q16 = contracts._q16_16(row[6] / dressing.SCALE_UNIT)
            return (radii[corner_index[row[1]]] * scale_q16 + 65535) // 65536

        discs = [(row[2], row[3], radius(row)) for row in streams]
        for x, y, r in discs:
            self.assertTrue(r <= x < dressing.BLOCK_CM - r and r <= y < dressing.BLOCK_CM - r)
        # Check every original fine site, even where the recipe left bare sand.
        # A plant group shares one reserve. Its off-centre shoots have to fit it.
        with mock.patch.object(dressing.desert_ground, "ground_rows",
                               side_effect=lambda *args: (args[-1], 0)):
            _, anchors, _ = self.stream_rows(fresh=True)
        clearance = [(row[2], row[3], dressing.CLEARANCE_RADIUS_CM) for row in anchors]
        for _, species, x, y, *_ in fine:
            if species in dressing.desert_ground._PLANTS:
                self.assertTrue(any(math.hypot(x-u, y-v) + 70 <= r for u, v, r in clearance))
        self.assertEqual(touching_pairs(discs, clearance), [])
        self.assertEqual(touching_pairs(discs), [])

    def test_streams_need_the_scenery_mask_for_sheltered_species_and_avoid_its_cells(self):
        # One occupied 150 cm cell mid-block shelters fronds/litter/roots/myrrh around it
        # and clears the cell itself.
        cell = (64 * 128 + 64)
        streams, _, _ = self.stream_rows(scenery_mask=1 << cell)
        sheltered = {dressing.DESERT_STREAM_SPECIES[i] for i in dressing.desert_corner.SHELTERED_INDICES}
        near = [r for r in streams if r[1] in sheltered]
        self.assertTrue(near)
        reach = dressing.desert_corner.NEAR_SCENERY_CELLS * 150
        for r in near:
            self.assertLessEqual(math.hypot(r[2] - 9675, r[3] - 9675), reach + 150)
        self.assertFalse(any(9600 <= r[2] < 9750 and 9600 <= r[3] < 9750 for r in streams))

    def test_streams_follow_the_family_masks_and_the_two_sided_fit(self):
        stream_indices = {dressing.KIT_INDEX[k] for k in self.STREAM_KITS}
        for uniform in (bytes((16, 16, 0, 0)), bytes((3, 3, 0, 0)), bytes((6, 6, 0, 0))):
            rows, _ = records(default_block(uniform))
            self.assertFalse({r[0] for r in rows} & stream_indices, uniform)
        # Temperate secondary at 200/255 dominates: no desert kit at all.
        rows, _ = records(default_block(bytes((10, 3, 200, 0))))
        self.assertNotIn(family.DESERT, {dressing.KITS[r[0]].family for r in rows})
        # Road texels thin the streams like the fine kit (feathered, never a hard cut).
        streams, _, _ = self.stream_rows()
        on_road, _ = records(default_block(bytes((10, 10, 0, 255))))
        road_streams = [r for r in on_road if r[0] in stream_indices]
        self.assertLess(len(road_streams), len(streams) * 0.3)
        self.assertGreater(len(road_streams), 0)
        # Ground that jumps 50 cm between neighbouring centimetres under a flat triangle frame
        # buries or floats every ground piece somewhere in its footprint ring; upright plants
        # only need their pivot.
        with mock.patch.object(production, "_position_height",
                               side_effect=lambda block, x, y: (x * 31 + y * 17) % 3 * 50):
            rows, _ = records(build_block(DESERT))
        stream_rows = [r for r in rows if r[0] in stream_indices]
        upright = {dressing.DESERT_STREAM_SPECIES[i] for i in dressing.desert_corner.UPRIGHT_INDICES}
        self.assertTrue(stream_rows)
        self.assertTrue({r[1] for r in stream_rows} <= upright)

    def test_recipe_hash_binds_the_stream_rules_and_the_table_grows_by_append(self):
        before = dressing.recipe_hash()
        for name, value in (
            ("DESERT_STREAMS", dressing.DESERT_STREAMS[:1]),
            ("DESERT_STREAM_RADII_CM", (1,) * 17),
            ("DESERT_STREAM_MAX_SLOPE_DEGREES", 10),
            ("DESERT_STREAM_MAX_SUPPORT_GAP_CM", 1),
            ("SCENERY_MASK_SIDE", 64),
            ("_RESERVE_BUCKET_CM", 501),
        ):
            with mock.patch.object(dressing, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        # The corner module's own candidate rules are bound too: salt, ladder, lattice.
        corner = dressing.desert_corner
        for key, value in (("seed_salt", 1), ("species_ladder", ((1.0, 3),)), ("grid_cm", 250),
                           ("ordinal_base", 40000), ("jitter_cm", 1), ("origin_cm", 7)):
            rules = {**corner.STREAM_RULES, "pockets": {**corner.STREAM_RULES["pockets"], key: value}}
            with mock.patch.object(corner, "STREAM_RULES", rules):
                self.assertNotEqual(before, dressing.recipe_hash(), key)
        # And the colony field and patch lattices (#4241).
        for name, value in (
            ("COLONY_SALT", 1), ("COLONY_OCTAVES", ((6000, 1, 0),)), ("COLONY_RAMP", .2),
            ("COLONY_CUTOFFS", {**corner.COLONY_CUTOFFS, "pockets": .1}), ("COLONY_FINE_CUTOFF", .1),
            ("COLONY_CORE_INDICES", frozenset()), ("COLONY_CORE_CUTOFF", .9),
            ("COLONY_FLOORS", {**corner.COLONY_FLOORS, "pockets": .5}), ("COLONY_FINE_FLOOR", .9),
            ("PATCH_LATTICES", ((1400, 0, 0),)),
        ):
            with mock.patch.object(corner, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        # And a salt change re-rolls the emitted stream records.
        streams, _, _ = self.stream_rows()
        rules = {**corner.STREAM_RULES, "pockets": {**corner.STREAM_RULES["pockets"], "seed_salt": 1}}
        with mock.patch.object(corner, "STREAM_RULES", rules):
            rerolled, _, _ = self.stream_rows(fresh=True)
        self.assertNotEqual(streams, rerolled)
        self.assertEqual([k.key for k in dressing.KITS[:3]],
                         ["kit/temperate-fine-base", "kit/temperate-fine-accent", "kit/desert-fine"])
        self.assertEqual(dressing.SPECIES[4].key, "species/desert-pebble")
        self.assertEqual([s.key for s in dressing.SPECIES[9:26]], list(dressing.desert_corner.SPECIES))
        self.assertEqual([k.key for k in dressing.KITS[3:7]], list(self.STREAM_KITS))
        # The streams the hash binds are the streams that run: the baseline alone gains the
        # ground the earlier streams would have claimed.
        streams, _, _ = self.stream_rows()
        with mock.patch.object(dressing, "DESERT_STREAMS", dressing.DESERT_STREAMS[-1:]):
            baseline_only, _, _ = self.stream_rows(fresh=True)
        self.assertEqual({r[0] for r in baseline_only}, {dressing.KIT_INDEX["kit/desert-ground-baseline"]})
        self.assertGreater(len(baseline_only), sum(
            r[0] == dressing.KIT_INDEX["kit/desert-ground-baseline"] for r in streams))


class DesertColonyTests(unittest.TestCase):
    """The shared colony field (#4241): desert growth gathers into colonies with open sand
    between them instead of an even sprinkle over every square metre."""

    def test_colonies_gather_growth_and_keep_large_accents_to_their_core(self):
        corner = dressing.desert_corner
        with without_colonies:
            everywhere, _ = records(default_block(DESERT))
        colonised, _ = records(default_block(DESERT))
        desert = [r for r in colonised if dressing.KITS[r[0]].family == family.DESERT]
        self.assertLess(len(desert), len(everywhere) * 0.75)
        # Colony ground carries several times the rows of the open ground between colonies,
        # and the open ground still carries its sprinkle rather than nothing.
        samples = [(x, y) for x in range(150, 19200, 300) for y in range(150, 19200, 300)]
        colony_share = sum(corner.colony(FLAT.word, x, y) >= .5 for x, y in samples) / len(samples)
        self.assertTrue(.1 < colony_share < .9, colony_share)
        in_colony = sum(corner.colony(FLAT.word, r[2], r[3]) >= .5 for r in desert)
        colony_density = in_colony / colony_share
        open_density = (len(desert) - in_colony) / (1 - colony_share)
        self.assertGreater(open_density, 0)
        self.assertGreater(colony_density, open_density * 2)
        # With no retained scenery to shelter them, the large accents stand only in a core.
        core = {dressing.DESERT_STREAM_SPECIES[i] for i in corner.COLONY_CORE_INDICES}
        accents = [r for r in desert if r[1] in core]
        self.assertTrue(accents)
        for _kit, _species, x, y, *_ in accents:
            self.assertGreaterEqual(corner.colony(FLAT.word, x, y), corner.COLONY_CORE_CUTOFF)

    def test_the_field_runs_across_landblock_edges(self):
        corner = dressing.desert_corner
        for y in range(0, 19200, 600):
            self.assertAlmostEqual(corner.colony(0xA0A0, 19199, y), corner.colony(0xA1A0, 0, y), delta=.01)
            self.assertAlmostEqual(corner.colony(0xA0A0, y, 19199), corner.colony(0xA0A1, y, 0), delta=.01)

    def test_the_ramp_thins_a_colony_toward_its_edge(self):
        corner = dressing.desert_corner
        positions = [(x, y) for x in range(0, 19200, 700) for y in range(0, 19200, 700)]

        def kept(value):
            return sum(corner.in_colony(0xA0A0, x, y, .5, value) for x, y in positions) / len(positions)

        self.assertEqual(kept(.5 - 1e-9), 0)
        # Below the cutoff only the floor share survives: the open-ground sprinkle.
        floor = sum(corner.in_colony(0xA0A0, x, y, .5, 0., .3) for x, y in positions) / len(positions)
        self.assertTrue(.2 < floor < .4, floor)
        self.assertEqual(kept(.5 + corner.COLONY_RAMP), 1)
        self.assertTrue(.3 < kept(.5 + corner.COLONY_RAMP / 2) < .7)


SNOW = bytes((15, 15, 0, 0))
MELT_SEAM = bytes((15, 0, 128, 0))  # snow primary, BarrenRock secondary at 128/255
BARREN_ROCK = bytes((0, 0, 0, 0))


class TundraStreamTests(unittest.TestCase):
    """The snow corner's four open-ground streams as world-wide tundra kits (issue #1303)."""

    STREAM_KITS = ("kit/tundra-shelves", "kit/tundra-herbs", "kit/tundra-grass", "kit/tundra-stones")

    def tundra_rows(self, uniform=SNOW, fresh=False, **kwargs):
        rows, base_z = records(build_block(uniform, **kwargs) if kwargs or fresh else default_block(uniform))
        indices = {dressing.KIT_INDEX[key] for key in self.STREAM_KITS}
        self.assertEqual({r[0] for r in rows} - indices, set(), "only tundra kits on a snow block")
        return rows, base_z

    def species_names(self, rows):
        return {dressing.SPECIES[r[1]].key for r in rows}

    def test_species_override_changes_the_recipe_and_emitted_records(self):
        rows, _ = self.tundra_rows()
        self.assertGreater(len({row[1] for row in rows}), 1)
        recipe = dressing.recipe_hash()
        replacement = (dressing.TUNDRA_SPECIES[0],) * len(dressing.TUNDRA_SPECIES)
        with mock.patch.object(dressing, "TUNDRA_SPECIES", replacement):
            self.assertNotEqual(recipe, dressing.recipe_hash())
            changed, _ = self.tundra_rows(fresh=True)
        self.assertEqual(len(changed), len(rows))
        self.assertEqual({row[1] for row in changed}, {replacement[0]})

    def test_open_snow_places_grass_clusters_and_herb_pockets_within_the_corner_envelopes(self):
        rows, base_z = self.tundra_rows()
        by_kit = {key: [r for r in rows if r[0] == dressing.KIT_INDEX[key]] for key in self.STREAM_KITS}
        self.assertGreater(len(by_kit["kit/tundra-grass"]), 500)
        self.assertGreater(len(by_kit["kit/tundra-herbs"]), 50)
        # Stones and shelves are melt-seam exposures: open snow (rock weight 0) gets none.
        self.assertEqual(by_kit["kit/tundra-stones"], [])
        self.assertEqual(by_kit["kit/tundra-shelves"], [])
        self.assertTrue(600 < len(rows) < 3000, len(rows))
        tundra = {dressing.SPECIES_INDEX[key] for key in dressing.snow_corner.SPECIES}
        self.assertTrue({r[1] for r in rows} <= tundra)
        self.assertGreaterEqual(len({r[1] for r in rows}), 9)
        names = self.species_names(rows)
        self.assertIn("species/tundra-juniper-mat", names)   # kept in snow, rewritten on rock
        self.assertIn("species/tundra-cushion-grass", names)
        self.assertNotIn("species/herb-wormwood", names)     # wormwood needs exposed ground
        self.assertNotIn("species/tundra-conifer-litter", names)  # litter needs retained scenery
        self.assertEqual(base_z, 0)
        for kit, _species, x, y, z, yaw, scale in rows:
            self.assertTrue(0 <= x < dressing.BLOCK_CM and 0 <= y < dressing.BLOCK_CM)
            self.assertEqual(z, 0)
            self.assertTrue(-16384 <= yaw <= 16383)
            kit_row = dressing.KITS[kit]
            self.assertTrue(kit_row.min_scale - 0.001 <= scale / dressing.SCALE_UNIT <= kit_row.max_scale + 0.001, kit_row.key)
        self.assertEqual(rows, self.tundra_rows(fresh=True)[0])  # deterministic

    def test_the_melt_seam_places_stones_and_sunken_shelves_and_bare_rock_stays_undressed(self):
        seam, base_z = self.tundra_rows(MELT_SEAM)
        by_kit = {key: [r for r in seam if r[0] == dressing.KIT_INDEX[key]] for key in self.STREAM_KITS}
        self.assertGreater(len(by_kit["kit/tundra-stones"]), 100)
        self.assertGreater(len(by_kit["kit/tundra-shelves"]), 20)
        slate = dressing.SPECIES_INDEX["species/tundra-embedded-slate"]
        gravel = dressing.SPECIES_INDEX["species/tundra-loose-gravel"]
        self.assertEqual({r[1] for r in by_kit["kit/tundra-stones"]}, {gravel})
        self.assertEqual({r[1] for r in by_kit["kit/tundra-shelves"]}, {slate, gravel})
        # Shelves sink 50 cm into the flat support plane; the block base follows them down.
        self.assertEqual(base_z, -dressing.snow_corner.OPEN_GROUND_BURIAL_CM[9])
        for r in seam:
            self.assertEqual(base_z + r[4], -50 if r[1] == slate else 0)
        # Scale is the corner's surface_variant: slate .78..1.0; gravel on the snow side of
        # the seam (rock weight .5) takes the snow curve 1.45..2.2.
        for r in by_kit["kit/tundra-shelves"]:
            if r[1] == slate:
                self.assertTrue(0.78 <= r[6] / dressing.SCALE_UNIT <= 1.0001)
        for r in by_kit["kit/tundra-stones"]:
            self.assertTrue(1.4499 <= r[6] / dressing.SCALE_UNIT <= 2.2001)  # x4096 quantised
        # Broad BarrenRock: no stone or shelf, fewer plants, and the exposed-ground rewrites
        # (juniper mat -> willow or sedge, cushion grass -> ribbon grass, wormwood appears).
        rock, _ = self.tundra_rows(BARREN_ROCK)
        snow, _ = self.tundra_rows()
        rock_kits = {dressing.KITS[r[0]].key for r in rock}
        self.assertEqual(rock_kits, {"kit/tundra-grass", "kit/tundra-herbs"})
        self.assertLess(len(rock), len(snow) * 0.9)
        names = self.species_names(rock)
        self.assertNotIn("species/tundra-juniper-mat", names)
        self.assertNotIn("species/tundra-cushion-grass", names)
        self.assertIn("species/herb-wormwood", names)
        # SedimentaryRock (13) is exposed rock to the same rules, so it bakes the same rows.
        self.assertEqual(self.tundra_rows(bytes((13, 13, 0, 0)))[0], rock)

    def test_shelves_follow_the_contour_and_keep_their_full_envelope_from_bounds_and_scenery(self):
        # A gentle 8-degree slope along X: every shelf's long axis turns to the contour, with
        # the corner's small wobble, while grass keeps the seed's uniform yaw.
        heights = tuple(x * 337 for x in range(9) for _y in range(9))
        slope = production.SourceBlock(0xA0A0, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))
        rows, base_z = self.tundra_rows(MELT_SEAM, block=slope, neighbours={0xA0A0: slope})
        slate = dressing.SPECIES_INDEX["species/tundra-embedded-slate"]
        shelves = [r for r in rows if r[1] == slate]
        self.assertGreater(len(shelves), 10)
        centre = bytearray(32)
        centre[9] = 128
        contour = dressing.snow_corner.contour_yaw(337, 0, centre, 0.0)
        wobble = dressing.snow_corner.SHELF_CONTOUR_WOBBLE_TURNS / 2 * 65536 + 300
        for r in shelves:
            self.assertLessEqual(abs(r[5] - contour), wobble, r)
        grass = [r for r in rows if r[0] == dressing.KIT_INDEX["kit/tundra-grass"]]
        self.assertGreaterEqual(len({r[5] // 4096 for r in grass}), 7)  # spread across the turn
        for _kit, _species, x, y, z, _yaw, scale in rows:
            self.assertEqual(base_z + z + (dressing.snow_corner.OPEN_GROUND_BURIAL_CM[9] if _species == slate else 0),
                             production._position_height(slope, x, y))
        # The authored 400 cm shelf radius (not the 340 cm admission radius) stays inside the
        # block and away from a retained scenery cell; the clearance disc covers the mask box.
        for r in shelves:
            radius = (dressing.TUNDRA_RADII_CM[9] * contracts._q16_16(r[6] / dressing.SCALE_UNIT) + 65535) // 65536
            self.assertTrue(radius <= r[2] < dressing.BLOCK_CM - radius and radius <= r[3] < dressing.BLOCK_CM - radius)
        flat, _ = self.tundra_rows(MELT_SEAM)
        cell = 64 * 128 + 64  # the 150 cm cell at (9600..9750, 9600..9750)
        masked, _ = self.tundra_rows(MELT_SEAM, scenery_mask=1 << cell)
        self.assertTrue(any(9600 - 400 <= r[2] < 9750 + 400 and 9600 - 400 <= r[3] < 9750 + 400 for r in flat))
        self.assertNotEqual(masked, flat)  # rows near the cell go; litter arrives around it
        for r in masked:
            base = dressing.TUNDRA_RADII_CM[9] if r[1] == slate else dressing.TUNDRA_ADMISSION_RADII_CM[
                dressing.snow_corner.SPECIES.index(dressing.SPECIES[r[1]].key)]
            radius = (base * contracts._q16_16(r[6] / dressing.SCALE_UNIT) + 65535) // 65536
            self.assertFalse(r[2] + radius >= 9600 and r[2] - radius < 9750
                             and r[3] + radius >= 9600 and r[3] - radius < 9750, r)
        # Retained scenery is what admits conifer litter (a grass-ladder species) nearby.
        litter = dressing.SPECIES_INDEX["species/tundra-conifer-litter"]
        near = [r for r in masked if r[1] == litter]
        self.assertTrue(near)
        reach = dressing.desert_corner.NEAR_SCENERY_CELLS * 150
        for r in near:
            self.assertLessEqual(math.hypot(r[2] - 9675, r[3] - 9675), reach + 150)

    def test_streams_never_overlap_and_follow_the_family_masks(self):
        rows, _ = self.tundra_rows(MELT_SEAM)
        corner = dressing.snow_corner
        def spacing(row):
            index = corner.SPECIES.index(dressing.SPECIES[row[1]].key)
            return (corner.ADMISSION_RADII_CM[index] * contracts._q16_16(row[6] / dressing.SCALE_UNIT) + 65535) // 65536
        discs = [(row[2], row[3], spacing(row)) for row in rows]
        for _x, _y, r in discs:
            self.assertLessEqual(r, dressing.TUNDRA_MAX_SPACING_RADIUS_CM)
        self.assertEqual(touching_pairs(discs), [])
        tundra = {dressing.KIT_INDEX[k] for k in self.STREAM_KITS}
        for uniform in (bytes((16, 16, 0, 0)), TEMPERATE, DESERT, bytes((6, 6, 0, 0)), bytes((31, 31, 0, 0))):
            other_rows, _ = records(default_block(uniform))
            self.assertFalse({r[0] for r in other_rows} & tundra, uniform)
        # Temperate secondary at 200/255 dominates: no tundra kit; at 100/255 snow dominates
        # and every tundra kit thins by the secondary weight.
        flipped, _ = records(default_block(bytes((15, 3, 200, 0))))
        self.assertTrue(flipped)
        self.assertFalse({r[0] for r in flipped} & tundra)
        pure, _ = self.tundra_rows()
        mixed, _ = self.tundra_rows(bytes((15, 3, 100, 0)))
        self.assertLess(len(mixed), len(pure) * 0.9)
        self.assertGreater(len(mixed), len(pure) * 0.5)
        # Road texels thin the streams; with every footprint sample on the feathered road a
        # whole-block road bakes (nearly) empty.
        on_road, _ = self.tundra_rows(bytes((15, 15, 0, 255)))
        self.assertLess(len(on_road), len(pure) * 0.1)
        # A 45-degree slope exceeds every tundra species ceiling.
        heights = tuple(x * 2400 for x in range(9) for _y in range(9))
        steep = production.SourceBlock(0xA0A0, 0, (0,) * 81, heights, 0, 0, 0, 0, bytes(32))
        self.assertEqual(records(build_block(MELT_SEAM, steep, neighbours={0xA0A0: steep}))[0], [])

    def test_recipe_hash_binds_the_tundra_rules_and_the_table_grows_by_append(self):
        before = dressing.recipe_hash()
        for name, value in (
            ("TUNDRA_STREAMS", dressing.TUNDRA_STREAMS[:1]),
            ("TUNDRA_ROCK_TERRAIN_TYPES", frozenset((0,))),
            ("TUNDRA_SLOPE_DEGREES", (10,) * 16),
            ("TUNDRA_ADMISSION_RADII_CM", (1,) * 16),
            ("TUNDRA_MAX_SPACING_RADIUS_CM", 341),
        ):
            with mock.patch.object(dressing, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        corner = dressing.snow_corner
        for key, value in (("seed_salt", 1), ("species_ladder", ((1.0, 3),)), ("grid_cm", 700),
                           ("ordinal_base", 40000), ("patch_threshold", .5), ("admission", (.1, .1))):
            rules = {**corner.STREAM_RULES, "grass": {**corner.STREAM_RULES["grass"], key: value}}
            with mock.patch.object(corner, "STREAM_RULES", rules):
                self.assertNotEqual(before, dressing.recipe_hash(), key)
        for name, value in (("OPEN_GROUND_BURIAL_CM", {9: 51, 10: 24}), ("UPRIGHT_INDICES", frozenset((2,)))):
            with mock.patch.object(corner, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        # The corner's REVISION (its clustered-recipe identity) is each tundra kit's revision.
        for kit in dressing.KITS[7:11]:
            self.assertEqual(kit.recipe_revision, corner.REVISION)
        # A salt change re-rolls the emitted rows; the corner's own candidates are the source.
        rows, _ = self.tundra_rows()
        rules = {**corner.STREAM_RULES, "grass": {**corner.STREAM_RULES["grass"], "seed_salt": 1}}
        with mock.patch.object(corner, "STREAM_RULES", rules):
            rerolled, _ = self.tundra_rows(fresh=True)
        self.assertNotEqual(rows, rerolled)
        # Append-only tables: the desert rows keep their codes, the tundra rows follow in the
        # corner's index order minus the wormwood row the desert corner already placed.
        self.assertEqual([k.key for k in dressing.KITS[7:11]], list(self.STREAM_KITS))
        self.assertEqual([s.key for s in dressing.SPECIES[26:41]],
                         [key for key in corner.SPECIES if key != "species/herb-wormwood"])
        self.assertEqual(dressing.SPECIES[dressing.SPECIES_INDEX["species/herb-wormwood"]].alignment,
                         dressing.ALIGN_UPRIGHT)
        for index in corner.UPRIGHT_INDICES:
            self.assertEqual(dressing.SPECIES[dressing.TUNDRA_SPECIES[index]].alignment, dressing.ALIGN_UPRIGHT)
        self.assertEqual(dressing.SPECIES[dressing.TUNDRA_SPECIES[9]].alignment, dressing.ALIGN_SURFACE)


OBSIDIAN = bytes((6, 6, 0, 0))
STEEP_HEIGHTS = tuple(round(x * 2400 * .8) for x in range(9) for _y in range(9))  # slope .8, 38.7 deg
STEEP = production.SourceBlock(0xA0A0, 0, (0,) * 81, STEEP_HEIGHTS, 0, 0, 0, 0, bytes(32))


class VolcanicStreamTests(unittest.TestCase):
    """The volcanic corners as world-wide kits (issue #1303): the caldera wall's per-block
    dart-thrown plate clusters on steep faces and the fracture-relief formation on gentle
    exposed obsidian."""

    def volcanic_rows(self, uniform=OBSIDIAN, fresh=False, **kwargs):
        rows, base_z = records(build_block(uniform, **kwargs) if kwargs or fresh else default_block(uniform))
        for r in rows:
            self.assertEqual(dressing.KITS[r[0]].family, family.OBSIDIAN)
        wall = [r for r in rows if r[0] == dressing.KIT_INDEX["kit/volcanic-wall"]]
        relief = [r for r in rows if r[0] == dressing.KIT_INDEX["kit/volcanic-relief"]]
        return wall, relief, base_z

    def test_volcanic_admission_uses_the_facade_seed_reader(self):
        self.assertTrue(self.volcanic_rows()[1])
        # The upper boundary rejects every admission without changing the kit recipe.
        with mock.patch.object(dressing, "_seed", return_value=256):
            wall, relief, _base_z = self.volcanic_rows(fresh=True)
        self.assertEqual((wall, relief), ([], []))

    def test_gentle_obsidian_places_whole_buried_formations_and_no_wall(self):
        wall, relief, base_z = self.volcanic_rows()
        self.assertEqual(wall, [])  # the wall needs a slope of at least .65
        self.assertTrue(100 < len(relief) < 800, len(relief))
        pieces = {dressing.SPECIES_INDEX[key] for key in dressing.volcanic_corner.SPECIES}
        self.assertTrue({r[1] for r in relief} <= pieces)
        self.assertEqual(len({r[1] for r in relief}), 5)
        # Every piece sinks below the flat ground by the corner's fitted burial (2 cm or more),
        # scale stays inside the sample recipe times its retry ladder, and the formations sit
        # well inside the block (the anchor jitter keeps a whole formation in one block).
        for _kit, _species, x, y, z, yaw, scale in relief:
            self.assertLessEqual(base_z + z, -2)
            self.assertTrue(0.19 <= scale / dressing.SCALE_UNIT <= 0.90)
            self.assertTrue(1200 <= x < dressing.BLOCK_CM - 1200 and 1200 <= y < dressing.BLOCK_CM - 1200)
            self.assertTrue(-16384 <= yaw <= 16383)
        # Pieces group by anchor: at most the four cells of the 2x2 anchor lattice.
        groups = {(x // 9600, y // 9600) for _k, _s, x, y, *_ in relief}
        self.assertLessEqual(len(groups), 4)
        self.assertEqual(relief, self.volcanic_rows(fresh=True)[1])  # deterministic

    def test_steep_obsidian_and_ash_place_fitted_wall_plates(self):
        wall, relief, base_z = self.volcanic_rows(block=STEEP, neighbours={0xA0A0: STEEP})
        self.assertTrue(20 < len(wall) < 200, len(wall))
        self.assertTrue(relief)  # 38.7 degrees is under the relief's 43-degree ceiling
        plates = {dressing.SPECIES_INDEX[key] for key in dressing.VOLCANIC_WALL_SPECIES}
        self.assertTrue({r[1] for r in wall} <= plates)
        self.assertGreaterEqual(len({r[1] for r in wall}), 3)
        for _kit, _species, x, y, z, yaw, scale in wall:
            self.assertTrue(0.35 <= scale / dressing.SCALE_UNIT <= 1.2001)
            self.assertTrue(0 <= x < dressing.BLOCK_CM and 0 <= y < dressing.BLOCK_CM)
            # A plate sits at most its burial below the plane, never above it.
            plane = production._position_height(STEEP, x, y)
            self.assertTrue(-40 <= base_z + z - plane <= 1, (base_z + z, plane))
        # Dry ash, and transition rock (14) in a volcanic block, carry the wall and nothing else
        # (14 with a 1/255 trace of ash: the block is volcanic, every texel wall ground).
        for uniform in (bytes((26, 26, 0, 0)), bytes((14, 26, 1, 0))):
            other_wall, other_relief, _ = self.volcanic_rows(uniform, block=STEEP, neighbours={0xA0A0: STEEP})
            self.assertEqual(other_wall, wall, uniform)  # same seeded throws, same fits
            self.assertEqual(other_relief, [], uniform)
        # Outside a volcanic block 14 is grass ground: no wall plates.
        plain, _ = records(build_block(bytes((14, 14, 0, 0)), block=STEEP, neighbours={0xA0A0: STEEP}))
        self.assertTrue(plain)
        self.assertFalse({dressing.KITS[r[0]].family for r in plain} & {family.OBSIDIAN})
        # Lava carries nothing.
        self.assertEqual(records(build_block(bytes((25, 25, 0, 0)), block=STEEP, neighbours={0xA0A0: STEEP}))[0], [])
        # A cliff beyond the wall's slope band (slope 4) and the relief's ceiling carries nothing.
        cliff_heights = tuple(x * 2400 * 4 for x in range(9) for _y in range(9))
        cliff = production.SourceBlock(0xA0A0, 0, (0,) * 81, cliff_heights, 0, 0, 0, 0, bytes(32))
        self.assertEqual(records(build_block(OBSIDIAN, block=cliff, neighbours={0xA0A0: cliff}))[0], [])

    def test_volcanic_kits_follow_the_texel_rules_masks_and_scenery(self):
        # Both corners admit only their own blend types, so a texel blended with another
        # family is not dressed however the weights fall; other families never run the kits.
        for uniform in (bytes((6, 3, 100, 0)), bytes((3, 6, 100, 0)),
                        TEMPERATE, DESERT, SNOW, bytes((16, 16, 0, 0))):
            rows, _ = records(build_block(uniform, block=STEEP, neighbours={0xA0A0: STEEP}))
            self.assertFalse({dressing.KITS[r[0]].family for r in rows} & {family.OBSIDIAN}, uniform)
        # An obsidian/ash blend is wall ground (both types are the study's) but not relief ground.
        blend_wall, blend_relief, _ = self.volcanic_rows(bytes((6, 26, 128, 0)), block=STEEP, neighbours={0xA0A0: STEEP})
        self.assertTrue(blend_wall)
        self.assertEqual(blend_relief, [])
        # Road texels thin both kits; every occupied scenery cell clears every centre.
        _, relief, _ = self.volcanic_rows()
        wall, _, _ = self.volcanic_rows(block=STEEP, neighbours={0xA0A0: STEEP})
        _, road_relief, _ = self.volcanic_rows(bytes((6, 6, 0, 255)))
        road_wall, _, _ = self.volcanic_rows(bytes((6, 6, 0, 255)), block=STEEP, neighbours={0xA0A0: STEEP})
        self.assertLess(len(road_relief), len(relief) * 0.5)
        self.assertLess(len(road_wall), len(wall) * 0.5)
        full = (1 << (128 * 128)) - 1
        self.assertEqual(records(build_block(OBSIDIAN, scenery_mask=full))[0], [])
        self.assertEqual(records(build_block(OBSIDIAN, block=STEEP, neighbours={0xA0A0: STEEP}, scenery_mask=full))[0], [])
        # A semantic keepout on one parent cell clears the pieces whose centre falls in it.
        cell_x, cell_y = relief[0][2] // 2400, relief[0][3] // 2400
        kept, _ = records(build_block(OBSIDIAN, parents=parents_with_building(cell_x, cell_y)))
        self.assertLess(len(kept), len(relief))
        self.assertFalse(any(r[2] // 2400 == cell_x and r[3] // 2400 == cell_y for r in kept))

    def test_recipe_hash_binds_the_volcanic_rules_and_the_table_grows_by_append(self):
        before = dressing.recipe_hash()
        for name, value in (
            ("VOLCANIC_WALL_TERRAIN_TYPES", frozenset((6, 26))),
            ("VOLCANIC_RELIEF_TERRAIN_TYPES", frozenset((6, 26))),
            ("VOLCANIC_WALL_DOMAIN", "x"),
            ("VOLCANIC_RELIEF_DOMAIN", "x"),
        ):
            with mock.patch.object(dressing, name, value):
                self.assertNotEqual(before, dressing.recipe_hash(), name)
        wall, corner = dressing.volcanic_wall, dressing.volcanic_corner
        for key, value in (("throws", 16), ("seed_base", 1), ("slope_range", (.5, 3.8)), ("members", (2, 3))):
            with mock.patch.object(wall, "CALDERA_RULES", {**wall.CALDERA_RULES, key: value}):
                self.assertNotEqual(before, dressing.recipe_hash(), key)
        for key, value in (("grid_cm", 4800), ("seed_salt", 1), ("patch_threshold", .1), ("jitter_cm", 1)):
            with mock.patch.object(corner, "FORMATION_RULES", {**corner.FORMATION_RULES, key: value}):
                self.assertNotEqual(before, dressing.recipe_hash(), key)
        with mock.patch.object(corner, "MAX_SLOPE_DEGREES", 10):
            self.assertNotEqual(before, dressing.recipe_hash())
        # A salt change re-rolls the formations; a seed change re-rolls the wall.
        _, relief, _ = self.volcanic_rows()
        with mock.patch.object(corner, "FORMATION_RULES", {**corner.FORMATION_RULES, "seed_salt": 1}):
            self.assertNotEqual(self.volcanic_rows(fresh=True)[1], relief)
        wall_rows, _, _ = self.volcanic_rows(block=STEEP, neighbours={0xA0A0: STEEP})
        with mock.patch.object(wall, "CALDERA_RULES", {**wall.CALDERA_RULES, "seed_base": 1}):
            self.assertNotEqual(self.volcanic_rows(block=STEEP, neighbours={0xA0A0: STEEP})[0], wall_rows)
        self.assertEqual([k.key for k in dressing.KITS[11:13]], ["kit/volcanic-wall", "kit/volcanic-relief"])
        self.assertEqual([s.key for s in dressing.SPECIES[41:45]], list(dressing.VOLCANIC_WALL_SPECIES))
        self.assertEqual([s.key for s in dressing.SPECIES[45:50]], list(corner.SPECIES))
        for row in dressing.SPECIES[41:50]:
            self.assertEqual(row.alignment, dressing.ALIGN_SURFACE)
        # The meadow kits and their Holtburg species append after the volcanic rows.
        self.assertEqual([k.key for k in dressing.KITS[13:16]],
                         ["kit/temperate-meadow", "kit/temperate-meadow-accent", "kit/temperate-lawn"])
        self.assertEqual([s.key for s in dressing.SPECIES[50:57]],
                         [*dressing.MEADOW_TUFT_SPECIES, *dressing.MEADOW_ACCENT_SPECIES])
        # The composition kits, forest species, and hillside outcrop kit follow.
        self.assertEqual(dressing.KITS[22].key, "kit/desert-ground")
        self.assertEqual(dressing.SPECIES[71].key, "species/desert-fallen-limb-00")
        self.assertEqual(dressing.KITS[21].key, "kit/temperate-hillside-outcrop")
        self.assertEqual([s.key for s in dressing.SPECIES[66:71]], list(dressing.temperate_outcrop.SPECIES))
        self.assertEqual(dressing.KIT_VOLCANIC_WALL.recipe_revision, wall.REVISION)
        self.assertEqual(dressing.KIT_VOLCANIC_RELIEF.recipe_revision, corner.REVISION)


def golden_fixture() -> bytes:
    """One block at 0xA0A0, base -120, a grass row and a pebble row. This regenerates the
    committed golden artifact tests/biome/p0/family_dressing_v1/golden_v1.acbk, which the C++
    test Mattekar.Biome.FamilyDressingRuntime loads from disk alongside golden_v1.json."""
    word, base_z = 0xA0A0, -120
    rows = [(0, 0, 1447, 8072, 0, -15752, 4504), (2, 4, 9000, 9000, 321, 100, 3072)]
    payload = bytes(dressing.SURFACE_FRAME_BYTES) + b"".join(dressing.RECORD.pack(*r) for r in rows)
    digest = hashlib.sha256(struct.pack("<IiI", word, base_z, len(rows)) + payload).digest()
    entry = dressing.ENTRY.pack(word, base_z, len(rows), 0, len(payload), dressing.ENTRY_FLAG_COMPLETE,
                                digest, 0)
    table = dressing.table_bytes()
    payload_offset = dressing.HEADER.size + len(table) + dressing.ENTRY.size
    header = dressing.HEADER.pack(
        dressing.MAGIC, dressing.VERSION, dressing.HEADER.size, payload_offset + len(payload), word, 1, 1,
        dressing.ENTRY.size, dressing.HEADER.size, len(table), payload_offset,
        bytes([0x11]) * 32, bytes([0x22]) * 32, bytes([0x33]) * 32, bytes([0x44]) * 32, bytes([0x55]) * 32,
        hashlib.sha256(payload).digest(),
    )
    return header + table + entry + payload


class RuntimeContractTests(unittest.TestCase):
    """The C++ reader and this producer share one format. Numeric layout constants are a
    mirror check (two hand-maintained copies of one value); the golden artifact and its
    expected identities live in tests/biome/p0/family_dressing_v1 and both suites load them."""

    REPO = Path(__file__).resolve().parents[2]
    CPP_HEADER = REPO / "ue/Plugins/AcBridge/Source/AcBridge/Public/AcBiomeFamilyDressingArtifact.h"
    CPP_READER = REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcBiomeFamilyDressingArtifact.cpp"
    GOLDEN = REPO / "tests/biome/p0/family_dressing_v1"

    def test_format_constants_mirror_the_cpp_reader(self):
        import re
        header = self.CPP_HEADER.read_text(encoding="ascii")

        def constant(name):
            return int(re.search(rf"\b{name} = ([0-9]+);", header).group(1))

        self.assertEqual(constant("HeaderBytes"), dressing.HEADER.size)
        self.assertEqual(constant("EntryBytes"), dressing.ENTRY.size)
        self.assertEqual(constant("RecordBytes"), dressing.RECORD.size)
        self.assertEqual(constant("ScaleUnit"), dressing.SCALE_UNIT)
        self.assertEqual(constant("SurfaceSplitBytes"), compact.SPLIT_BYTES)
        self.assertEqual(
            int(re.search(r"MaximumRecordsPerBlock = 1u << ([0-9]+);", header).group(1)),
            dressing.MAX_RECORDS_PER_BLOCK.bit_length() - 1,
        )
        reader = self.CPP_READER.read_text(encoding="ascii")
        known = re.search(r"KnownFamilies\[5\] = \{(.*?)\};", reader, re.S).group(1)
        self.assertEqual(
            sorted(re.findall(r'TEXT\("(family/[a-z]+)"\)', known)),
            sorted(family.FAMILY_TERRAIN_TYPES),
        )

    def test_golden_artifact_is_reproducible_and_its_identities_hold(self):
        artifact = (self.GOLDEN / "golden_v1.acbk").read_bytes()
        expected = json.loads((self.GOLDEN / "golden_v1.json").read_text(encoding="ascii"))
        self.assertEqual(golden_fixture(), artifact, "regenerate the fixture from golden_fixture()")
        identity = hashlib.sha256(artifact).digest()
        self.assertEqual(identity.hex(), expected["file_sha256"])
        _metadata, blocks = dressing.parse(self.GOLDEN / "golden_v1.acbk")
        self.assertEqual(len(blocks[0].placements), expected["record_count"])
        first = blocks[0].placements[0]
        record = expected["first_record"]
        self.assertEqual(
            (first.kit, first.species, first.x_cm, first.y_cm, first.z_cm, first.yaw_turn_i16,
             round(first.scale * dressing.SCALE_UNIT)),
            (record["kit"], record["species"], record["x_cm"], record["y_cm"], record["z_cm"],
             record["yaw_turn_i16"], record["scale_x4096"]),
        )
        key = contracts._domain_hash(
            "MattekarBiomeFamilyPlacementV1", identity, struct.pack("<I", 0xA0A0), struct.pack("<I", 0),
        )
        zone = contracts._domain_hash(
            "MattekarBiomeFamilyZoneV1", identity, struct.pack("<I", 0xA0A0), b"family/temperate",
        )
        self.assertEqual(key.hex(), expected["first_placement_key"])
        self.assertEqual(zone.hex(), expected["temperate_zone_id"])

    def test_parser_matches_the_reader_on_strings_flags_and_bounds(self):
        table = dressing.table_bytes()
        # Control characters are not table strings, on either side.
        with self.assertRaises(dressing.FamilyDressingError):
            dressing.parse_table(table.replace(b"kit/desert-fine", b"kit/desert\x01fine"))
        # Flags must satisfy the placement contract, not merely be known bits.
        micro, meso = contracts.Layer.MICRO, contracts.Layer.MESO
        fine, town, remastered = (contracts.PLACEMENT_FLAG_FINE_STATIC_CLEARANCE,
                                  contracts.PLACEMENT_FLAG_FINE_TOWN_CLEARANCE,
                                  contracts.PLACEMENT_FLAG_REMASTERED_ONLY)
        self.assertTrue(dressing.flags_valid(fine | remastered, micro))
        self.assertTrue(dressing.flags_valid(0, meso))
        self.assertFalse(dressing.flags_valid(fine, micro))            # fine without remastered
        self.assertFalse(dressing.flags_valid(remastered, micro))      # remastered without clearance
        self.assertFalse(dressing.flags_valid(fine | remastered, meso))  # fine on Meso
        self.assertFalse(dressing.flags_valid(fine | town | remastered, micro))
        self.assertFalse(dressing.flags_valid(1 << 7, micro))
        bad_row = dressing.Species("species/x", meso, contracts.ResponseClass.MESO_PLACEMENT,
                                   dressing.ALIGN_UPRIGHT, fine | remastered)
        with mock.patch.object(dressing, "SPECIES", (*dressing.SPECIES, bad_row)):
            malformed = dressing.table_bytes()
        with self.assertRaises(dressing.FamilyDressingError):
            dressing.parse_table(malformed)
        # A table the runtime would not keep resident is refused before it reaches the runtime.
        oversized = dressing.Species("species/" + "x" * 240, micro, contracts.ResponseClass.MICRO_AGGREGATE,
                                     dressing.ALIGN_UPRIGHT, fine | remastered)
        with mock.patch.object(dressing, "SPECIES", (*dressing.SPECIES, *([oversized] * 270))):
            with self.assertRaises(dressing.FamilyDressingError):
                dressing.table_bytes()
        # A base height that could overflow the runtime's int32 with a full delta is refused.
        fixture = bytearray(golden_fixture())
        entry = dressing.HEADER.size + len(table)
        word, base_z, count, offset, length, flags, _digest, reserved = dressing.ENTRY.unpack_from(fixture, entry)
        payload_offset = dressing.HEADER.unpack_from(fixture)[10]
        payload = bytes(fixture[payload_offset:payload_offset + length])
        for bad_base, bad_count in ((dressing.MAX_BASE_Z + 1, count), (base_z, dressing.MAX_RECORDS_PER_BLOCK + 1)):
            mutated = bytearray(fixture)
            digest = hashlib.sha256(struct.pack("<IiI", word, bad_base, bad_count) + payload).digest()
            mutated[entry:entry + dressing.ENTRY.size] = dressing.ENTRY.pack(
                word, bad_base, bad_count, offset, length, flags, digest, reserved)
            with tempfile.TemporaryDirectory() as temporary:
                path = Path(temporary) / "bad.acbk"
                path.write_bytes(bytes(mutated))
                with self.assertRaises(dressing.FamilyDressingError):
                    dressing.parse(path)


class RegionAndParseTests(unittest.TestCase):
    def build_region(self, directory: Path, failed=frozenset()):
        words = {(x << 8) | y for x in range(0x9F, 0xA3) for y in range(0x9F, 0xA3)}
        blocks = {
            word: production.SourceBlock(word, 0, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
            for word in words
        }
        source = production.SourceDocument(
            bytes.fromhex("11" * 32), bytes(32), bytes(32), 1, blocks, (),
        )
        control_path = directory / "terrain_control.bin"
        uniform = {word: (DESERT if word & 0xFF == 0xA1 else TEMPERATE) for word in words}
        write_actc(control_path, uniform)
        scenery = types.SimpleNamespace(
            fine_masks={side: {word: 0 for word in words if word not in failed}
                        for side in (32, 128)},
            failed_words=frozenset(failed), report_sha256=bytes.fromhex("22" * 32),
        )
        inputs = types.SimpleNamespace(
            source=source, scenery=scenery, control=production.read_terrain_control(control_path),
            control_path=control_path, building_cells=set(), care_destinations={},
            fields_bytes=b"",
        )
        return dressing._build_region(
            inputs, directory / "out", origin_word=0xA0A0, side=2, workers=1, write_report=False,
        )

    def test_region_bake_parses_strictly_and_marks_failed_footprints_incomplete(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            report = self.build_region(directory, failed={0xA1A1})
            path = directory / "out" / "biome_family_dressing.acbk"
            metadata, blocks = dressing.parse(path)
            self.assertEqual([b.word for b in blocks], [0xA0A0, 0xA0A1, 0xA1A0, 0xA1A1])
            self.assertEqual(metadata["family_classifier_sha256"], family.classifier_hash().hex())
            self.assertEqual(metadata["recipe_sha256"], dressing.recipe_hash().hex())
            by_word = {b.word: b for b in blocks}
            self.assertEqual(by_word[0xA1A1].flags, dressing.ENTRY_FLAG_INCOMPLETE)
            self.assertEqual(by_word[0xA1A1].placements, ())
            self.assertEqual(len(by_word[0xA1A1].frames), dressing.SURFACE_FRAME_BYTES)
            desert_kits = {p.kit for p in by_word[0xA0A1].placements}
            self.assertIn("kit/desert-fine", desert_kits)
            self.assertIn("kit/desert-pockets", desert_kits)
            self.assertTrue(all(k.startswith("kit/desert") for k in desert_kits))
            self.assertIn("kit/desert-pockets", report["accepted_by_kit"])
            self.assertTrue(all(p.kit.startswith("kit/temperate") for p in by_word[0xA0A0].placements))
            self.assertEqual(report["accepted_placements"], sum(len(b.placements) for b in blocks))
            self.assertEqual(report["footprint_failed_blocks"], ["0xA1A1"])
            self.assertEqual(report["raw_bytes"], path.stat().st_size)
            self.assertGreater(report["zlib_6_bytes"], 0)

            data = bytearray(path.read_bytes())
            header = dressing.HEADER.unpack_from(data)
            payload_offset = header[10]
            corrupt = path.with_suffix(".bad")

            def expect_rejected(mutated: bytes):
                corrupt.write_bytes(mutated)
                with self.assertRaises(dressing.FamilyDressingError):
                    dressing.parse(corrupt)

            expect_rejected(bytes(data) + b"\0")
            expect_rejected(b"ACBC" + bytes(data[4:]))
            flipped = bytearray(data)
            flipped[payload_offset + dressing.SURFACE_FRAME_BYTES + 2] ^= 0x01  # first record x
            expect_rejected(bytes(flipped))  # digest no longer matches
            # Re-sign a block whose first two records are swapped: order is part of the contract.
            entries_start = dressing.HEADER.size + header[9]
            word, base_z, count, offset, length, flags, _digest, reserved = dressing.ENTRY.unpack_from(
                data, entries_start,
            )
            self.assertGreater(count, 1)
            start = payload_offset + offset + dressing.SURFACE_FRAME_BYTES
            swapped = bytearray(data)
            first = bytes(data[start:start + dressing.RECORD.size])
            second = bytes(data[start + dressing.RECORD.size:start + 2 * dressing.RECORD.size])
            swapped[start:start + dressing.RECORD.size] = second
            swapped[start + dressing.RECORD.size:start + 2 * dressing.RECORD.size] = first
            block_payload = bytes(swapped[payload_offset + offset:payload_offset + offset + length])
            digest = hashlib.sha256(struct.pack("<IiI", word, base_z, count) + block_payload).digest()
            swapped[entries_start:entries_start + dressing.ENTRY.size] = dressing.ENTRY.pack(
                word, base_z, count, offset, length, flags, digest, reserved,
            )
            swapped[dressing.HEADER.size - 32:dressing.HEADER.size] = hashlib.sha256(
                bytes(swapped[payload_offset:]),
            ).digest()
            expect_rejected(bytes(swapped))


if __name__ == "__main__":
    unittest.main()
