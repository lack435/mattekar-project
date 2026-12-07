"""ADR 0049 P1b: the world producers read the ground-cover bake channels, and a tier binds
the fields it was baked against."""
import collections
import types
import unittest
from unittest import mock

from tools.biome import compact_coverage_v1 as compact
from tools.biome import family_dressing_v1 as dressing
from tools.biome import ground_cover_fields_v1 as ground_fields
from tools.biome import ground_cover_regions_v1 as regions
from tools.biome import production_v1 as production
from tools.biome import town_index_v1 as town_index
from tools.harness.test_biome_family_dressing_v1 import FLAT, TEMPERATE, build_block, records
from tools.harness.fixture_regions import fixture_regions
from tools.rendition import artifact_v1 as artifact
from tools.rendition import biome_coverage_tier_v1 as coverage_tier
from tools.rendition import biome_family_dressing_tier_v1 as family_tier


def fields(*operations, shape=None):
    """Fields from one region: `operations` over the whole of block 0xA0A0 unless `shape`. An
    operation given as (channel, value, shape) keeps a shape of its own."""
    whole_block = {"kind": "rectangle", "min": [-1000, -1000], "max": [20200, 20200]}
    layers = {}
    for channel, value, *own in operations:
        layer_shape = own[0] if own else shape or whole_block
        layers.setdefault(repr(layer_shape), (layer_shape, []))[1].append(
            {"channel": channel, "op": "set", "value": value})
    document = {
        "schema": regions.SCHEMA, "id": "test", "priority": 0, "reason": "test", "revision": 1,
        "review": "pending",
        "layers": [{
            "id": f"layer-{index}", "origin": {"landblock": "0xA0A0"}, "feather_cm": 800,
            "wobble": {"amplitude_cm": 0}, "shapes": [layer_shape], "operations": layer_operations,
        } for index, (layer_shape, layer_operations) in enumerate(layers.values())],
    }
    return ground_fields.Fields(ground_fields.to_bytes(ground_fields.rasterize([regions.parse_region(document)])))


def meadow(steering=None):
    with mock.patch.object(dressing, "_WORKER_FIELDS", steering):
        rows, _ = records(build_block(TEMPERATE))
    kit = {dressing.KIT_INDEX["kit/temperate-meadow"]: "tuft",
           dressing.KIT_INDEX["kit/temperate-meadow-accent"]: "accent"}
    return [(kit[row[0]], dressing.SPECIES[row[1]].key, row) for row in rows]


def coverage(steering=None, buildings=frozenset()):
    """Admitted coverage candidates in block 0xA0A0; `buildings` are global 24 m cells."""
    block = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
    control = production.TerrainControl(b"", 128, {
        (x << 8) | y: production.TerrainControlEntry(0, TEMPERATE, 0, 0)
        for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)}, bytes(32))
    with mock.patch.object(compact, "_WORKER_CONTROL", control), \
            mock.patch.object(compact, "_WORKER_FIELDS", steering):
        return compact._build_block((0xA0A0, block, compact._parent_admitted(block, set(buildings)), 0))[5]


class MeadowFieldTests(unittest.TestCase):
    def test_neutral_fields_reproduce_the_recipe_exactly(self):
        baseline = meadow()
        # A region that only touches a channel this kit does not read stores nothing it reads.
        self.assertEqual(meadow(fields(("coverage.density", 0.0))), baseline)
        self.assertEqual(meadow(fields(("kit/temperate-meadow.density", 1.0),
                                       ("kit/temperate-meadow.olive_share", 77.0))), baseline)

    def test_density_and_shares_steer_the_kits(self):
        baseline = meadow()
        tufts = sum(kind == "tuft" for kind, _, _ in baseline)
        accents = sum(kind == "accent" for kind, _, _ in baseline)
        self.assertEqual(meadow(fields(("kit/temperate-meadow.density", 0.0),
                                       ("kit/temperate-meadow-accent.density", 0.0))), [])
        # Raised density fills a cell past the recipe's MAX tufts, saturating at its fixed
        # capacity of slots, and admits the accent's every roll.
        dense = meadow(fields(("kit/temperate-meadow.density", 8.0),
                              ("kit/temperate-meadow-accent.density", 8.0)))
        self.assertGreater(sum(kind == "tuft" for kind, _, _ in dense),
                           dressing.LATTICE_SIDE ** 2 * dressing.MEADOW_TUFTS_MAX)
        self.assertLessEqual(sum(kind == "tuft" for kind, _, _ in dense),
                             dressing.LATTICE_SIDE ** 2 * dressing.MEADOW_TUFTS_CAPACITY)
        self.assertGreater(sum(kind == "accent" for kind, _, _ in dense), 3 * accents)
        # The recipe's own slots keep their identity: a denser cell only adds tufts.
        self.assertLess({row for kind, _, row in baseline if kind == "tuft"},
                        {row for kind, _, row in dense if kind == "tuft"})
        self.assertGreater(tufts, 0)
        # Every flat tuft olive; no clover among the accents.
        steered = meadow(fields(("kit/temperate-meadow.olive_share", 256.0),
                                ("kit/temperate-meadow-accent.clover_share", 0.0)))
        self.assertEqual({species for kind, species, _ in steered if kind == "tuft"},
                         {"species/holtburg-fine-grass"})
        self.assertNotIn("species/holtburg-creeping-weed",
                         {species for kind, species, _ in steered if kind == "accent"})
        self.assertNotIn("species/holtburg-white-flowers",
                         {species for kind, species, _ in steered if kind == "accent"})

    def test_region_accents_appear_only_where_a_region_raises_their_share(self):
        region_only = {"species/holtburg-dry-grass", "species/holtburg-hillside-scrub"}
        baseline = meadow()
        self.assertFalse(region_only & {species for _, species, _ in baseline})
        self.assertEqual(meadow(fields(("kit/temperate-meadow-accent.dry_grass_share", 0.0),
                                       ("kit/temperate-meadow-accent.scrub_share", 0.0))), baseline)
        # Shares split the accents; the positions are the recipe's own accent slots.
        steered = meadow(fields(("kit/temperate-meadow-accent.dry_grass_share", 128.0),
                                ("kit/temperate-meadow-accent.scrub_share", 128.0)))
        accents = {species for kind, species, _ in steered if kind == "accent"}
        self.assertEqual(accents, region_only)
        self.assertEqual([row[2:4] for kind, _, row in steered if kind == "accent"],
                         [row[2:4] for kind, _, row in baseline if kind == "accent"])
        self.assertEqual([row for kind, _, row in steered if kind == "tuft"],
                         [row for kind, _, row in baseline if kind == "tuft"])


# The lawn tests steer the lawn over a 48 m square only (x and y 72-120 m at full strength, fading
# over the 8 m feather outside it; the paving test's strip at x 90-108 m crosses it): the lawn does
# no work where its density is zero, so a bake costs a sixteenth of a whole-block lawn and still
# holds thousands of roots (#4189).
LAWN_WINDOW = {"kind": "rectangle", "min": [7200, 7200], "max": [12000, 12000]}
LAWN_CELLS = (4800 // (dressing.BLOCK_CM // dressing.LATTICE_SIDE)) ** 2  # lattice cells in it


def in_lawn_window(row) -> bool:
    return 7200 <= row[2] < 12000 and 7200 <= row[3] < 12000


class LawnFieldTests(unittest.TestCase):
    def test_the_lawn_appears_only_where_a_region_raises_its_density(self):
        def lawn(steering=None):
            with mock.patch.object(dressing, "_WORKER_FIELDS", steering):
                rows, _ = records(build_block(TEMPERATE))
            kit = dressing.KIT_INDEX["kit/temperate-lawn"]
            clutter = dressing.KIT_INDEX["kit/temperate-lawn-clutter"]
            return [row for row in rows if row[0] == kit], [row for row in rows if row[0] not in (kit, clutter)]
        roots, others = lawn()
        self.assertEqual(roots, [])
        full_roots, full_others = lawn(fields(("kit/temperate-lawn.density", 1.0), shape=LAWN_WINDOW))
        half_roots, _ = lawn(fields(("kit/temperate-lawn.density", 0.5), shape=LAWN_WINDOW))
        # The meadow and its accents are untouched by the lawn.
        self.assertEqual(full_others, others)
        # Most of the 144 sub-lattice roots of each open cell, and about half of them at 0.5.
        self.assertGreater(sum(map(in_lawn_window, full_roots)), LAWN_CELLS * dressing.LAWN_SIDE ** 2 // 2)
        self.assertAlmostEqual(len(half_roots) / len(full_roots), 0.5, delta=0.05)
        self.assertTrue(set(half_roots) <= set(full_roots))
        species = {dressing.SPECIES[row[1]].key for row in full_roots}
        self.assertEqual(species, {"species/holtburg-fine-grass"})  # the fixture is flat
        low, high = dressing.KIT_TEMPERATE_LAWN.min_scale, dressing.KIT_TEMPERATE_LAWN.max_scale
        self.assertTrue(all(low * 4096 - 1 <= row[6] <= high * 4096 + 1 for row in full_roots))

    def test_lawn_clutter_swaps_a_share_of_roots_for_low_clutter_in_place(self):
        lawn, clutter = dressing.KIT_INDEX["kit/temperate-lawn"], dressing.KIT_INDEX["kit/temperate-lawn-clutter"]

        def rows(share):
            # The share covers the whole block, so it holds across the density window's feather.
            steering = fields(("kit/temperate-lawn.density", 1.0, LAWN_WINDOW),
                              ("kit/temperate-lawn.clutter_share", share))
            with mock.patch.object(dressing, "_WORKER_FIELDS", steering):
                result, _ = records(build_block(TEMPERATE))
            return [row for row in result if row[0] in (lawn, clutter)]

        none, quarter, every = rows(0.0), rows(0.25), rows(1.0)
        self.assertFalse(any(row[0] == clutter for row in none))
        self.assertFalse(any(row[0] == lawn for row in every))
        # Clutter takes the root's place: the same positions at any share.
        positions = {row[2:4] for row in none}
        self.assertEqual({row[2:4] for row in quarter}, positions)
        self.assertEqual({row[2:4] for row in every}, positions)
        share = sum(row[0] == clutter for row in quarter) / len(quarter)
        self.assertAlmostEqual(share, 0.25, delta=0.03)
        # Mostly weeds and crabgrass, only the odd stick, each in its own scale range.
        species = collections.Counter(dressing.SPECIES[row[1]].key for row in every)
        self.assertEqual(set(species), {key for key, _share, _scale in dressing.LAWN_CLUTTER_SPECIES})
        self.assertLess(species["species/forest-fallen-twigs"], len(every) * 0.06)
        ranges = {key: scale for key, _share, scale in dressing.LAWN_CLUTTER_SPECIES}
        for row in every:
            low, high = ranges[dressing.SPECIES[row[1]].key]
            self.assertTrue(low * 4096 - 1 <= row[6] <= high * 4096 + 1)

    def test_paving_keeps_only_the_odd_weed_of_the_lawn(self):
        lawn_kits = {dressing.KIT_INDEX["kit/temperate-lawn"], dressing.KIT_INDEX["kit/temperate-lawn-clutter"]}
        paved = range(9000, 10800)  # a 18 m paved strip across the block

        def roots(paving):
            steering = fields(("kit/temperate-lawn.density", 1.0), shape=LAWN_WINDOW)
            coverage = (lambda _block, _control, x, _y: 1.0 if x in paved else 0.0) if paving else \
                (lambda *_args: 0.0)
            with mock.patch.object(dressing, "_WORKER_FIELDS", steering), \
                    mock.patch.object(dressing, "_paved_coverage", coverage):
                result, _ = records(build_block(TEMPERATE))
            return [row for row in result if row[0] in lawn_kits]

        bare, with_road = roots(False), roots(True)
        off_road = [row for row in bare if row[2] not in paved]
        self.assertEqual([row for row in with_road if row[2] not in paved], off_road)
        on_road = [row for row in bare if row[2] in paved]
        kept = [row for row in with_road if row[2] in paved]
        self.assertTrue(set(kept) <= set(on_road))
        self.assertAlmostEqual(len(kept) / len(on_road), dressing.LAWN_PAVED_WEED_SHARE, delta=0.015)

    def test_paved_coverage_filters_the_road_as_the_runtime_paving_does(self):
        block = types.SimpleNamespace(word=0xA0A0)
        control = types.SimpleNamespace(resolution=128)
        texel = dressing.BLOCK_CM // 128

        def sample(_control, _word, x, _y):
            return (0, 0, 0, 255 if x == 86 or x >= 100 else 0)  # a one-texel road; paving from x 100

        with mock.patch.object(production, "_temperate_control_sample", sample):
            def at(x_texels):
                return dressing._paved_coverage(block, control, round(x_texels * texel), 9600)

            self.assertEqual(at(40.5), 0.0)
            self.assertEqual(at(110.5), 1.0)
            # A one-texel road reads half covered at its centre and fades within a texel.
            self.assertAlmostEqual(at(86.5), 0.5)
            self.assertEqual(at(84.5), 0.0)

        # At the world's west edge a tap past it reads the edge texel, as the runtime clamps.
        def edge_sample(_control, _word, x, _y):
            return (0, 0, 0, 255 if x == 0 else 0)

        with mock.patch.object(production, "_temperate_control_sample", edge_sample):
            edge = types.SimpleNamespace(word=0x00A0)
            self.assertAlmostEqual(dressing._paved_coverage(edge, control, texel // 2, 9600), 0.75)

    def test_lawn_clutter_neutral_mirrors_the_recipe_share(self):
        channel = next(c for c in regions.CHANNELS if c.name == "kit/temperate-lawn.clutter_share")
        self.assertEqual(channel.neutral, dressing.LAWN_CLUTTER_SHARE)


class CoverageFieldTests(unittest.TestCase):
    def test_density_scales_the_noise_threshold_and_saturates(self):
        self.assertEqual(compact.density_threshold(1.0), compact.DENSITY_THRESHOLD)
        # The noise can be exactly 1.0, so zero density must reject even that.
        self.assertGreater(compact.density_threshold(0.0), 1.0)
        self.assertLessEqual(compact.density_threshold(1.25), 0.0)
        baseline = coverage()
        self.assertEqual(coverage(fields(("kit/temperate-meadow.density", 0.0))), baseline)
        self.assertEqual(coverage(fields(("coverage.density", 0.0))), 0)
        self.assertEqual(coverage(fields(("coverage.density", 1.25))), 128 * 128)
        # A field over half the block lands between its neighbours' counts.
        half = coverage(fields(("coverage.density", 0.0),
                               shape={"kind": "rectangle", "min": [-1000, -1000], "max": [9600, 20200]}))
        self.assertLess(half, baseline)
        self.assertGreater(half, baseline * 0.3)


class TownCareTests(unittest.TestCase):
    TOWN = {(0xA0 * 8 + 3, 0xA0 * 8 + 3)}  # one building cell in block 0xA0A0's centre

    def test_care_fades_from_the_buildings_and_leaves_uncut_patches(self):
        block = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
        admission = compact._parent_admitted(block, set(self.TOWN))
        centre = 3 * 2400 + 1200
        near = [admission.care(centre + dx, centre) for dx in range(0, 1200, 37)]
        far = [admission.care(centre + dx, centre) for dx in range(6000, 9000, 97)]
        self.assertGreater(max(near), 0.9)
        self.assertTrue(all(value == 0.0 for value in far))
        # An uncut patch thins the care by its strength, least where the care is full.
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            kept = admission.care(centre, centre)
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.6):
            self.assertAlmostEqual(admission.care(centre, centre), kept * (1 - 0.6 * compact.TOWN_UNCUT_KEPT))
        self.assertEqual(kept, 1.0)
        # Nothing is cared for in an incomplete block, and no block without a building nearby.
        incomplete = production.SourceBlock(0xA0A0, 1, (0,) * 81, (0,) * 81, 0, 0, 0, 0, bytes(32))
        self.assertEqual(compact._parent_admitted(incomplete, set(self.TOWN)).care(centre, centre), 0.0)
        self.assertEqual(compact._parent_admitted(block, set()).care(centre, centre), 0.0)

    def test_buildings_care_adds_up_between_them(self):
        # Two building cells 48 m apart: the ground halfway is better kept than by either alone.
        block = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
        west, east = (0xA0 * 8 + 2, 0xA0 * 8 + 3), (0xA0 * 8 + 5, 0xA0 * 8 + 3)
        middle, row = 4 * 2400, 3 * 2400 + 1200
        with mock.patch.object(production, "_temperate_coverage_noise", return_value=0.5):
            alone = compact._parent_admitted(block, {west}).care(middle, row)
            both = compact._parent_admitted(block, {west, east}).care(middle, row)
        self.assertGreater(alone, 0.0)
        self.assertAlmostEqual(both, 1 - (1 - alone) ** 2)

    def test_town_roads_add_care_and_cut_the_long_grass_but_wild_roads_do_not(self):
        block = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
        control = mock.Mock(resolution=128)

        def sample(_control, _word, x, _y):
            # A road one texel wide, 129-130.5 m into the block: 33 m past the building's cell.
            return (0, 0, 0, 255 if x == 86 else 0)

        on_road, off_road, row = 12975, 13800, 3 * 2400 + 1200
        with mock.patch.object(production, "_temperate_control_sample", sample),                 mock.patch.object(production, "_temperate_coverage_noise", return_value=0.5):
            town = compact._parent_admitted(block, set(self.TOWN))
            tended = town.tended(control)
            self.assertEqual(town.care(on_road, row), 0.0)
            self.assertGreater(tended.care(on_road, row), 0.5)
            self.assertEqual(tended.care(off_road, row), 0.0)
            # The care cuts the long grass along it, but the keepout is unchanged there.
            strip = [(on_road, y) for y in range(row - 1200, row + 1200, 7)]
            self.assertTrue(all(tended.admits(x, y) for x, y in strip))
            kept = sum(tended.admits(x, y, long_grass=True) for x, y in strip) / len(strip)
            self.assertGreater(kept, 0.0)
            self.assertLess(kept, 0.5)
            # With no building in reach the road is wild: no care.
            wild = compact._parent_admitted(block, set()).tended(control)
            self.assertEqual(wild.care(on_road, row), 0.0)
            self.assertTrue(all(wild.admits(x, y, long_grass=True) for x, y in strip))

    def test_the_town_lawn_grows_by_buildings_without_a_region(self):
        kit = dressing.KIT_INDEX["kit/temperate-lawn"]
        with mock.patch.object(dressing, "_WORKER_FIELDS", None):
            plain, _ = records(build_block(TEMPERATE))
            town, _ = records(build_block(TEMPERATE, parents=compact._parent_admitted(FLAT, set(self.TOWN))))
        self.assertFalse([row for row in plain if row[0] == kit])
        roots = [row for row in town if row[0] == kit]
        self.assertGreater(len(roots), 500)
        centre = 3 * 2400 + 1200
        # All of it within the care band of the one building.
        self.assertTrue(all(abs(row[2] - centre) < 4500 and abs(row[3] - centre) < 4500 for row in roots))
        # An uncut patch lets some long grass back in by the building.
        tuft = dressing.KIT_INDEX["kit/temperate-meadow"]
        with mock.patch.object(dressing, "_WORKER_FIELDS", None), \
                mock.patch.object(compact.ParentAdmission, "_uncut", return_value=1.0):
            uncut, _ = records(build_block(TEMPERATE, parents=compact._parent_admitted(FLAT, set(self.TOWN))))
        self.assertTrue(any(abs(row[2] - centre) < 1200 and abs(row[3] - centre) < 1200
                            for row in uncut if row[0] == tuft))


class TownDestinationCareTests(unittest.TestCase):
    # One building cell, x 24-48 m and y 72-96 m in block 0xA0A0; flat terrain at height 0.
    BLOCK = production.SourceBlock(0xA0A0, 0, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
    TOWN = {(0xA0 * 8 + 1, 0xA0 * 8 + 3)}
    ORIGIN = 0xA0 * 19200
    ROW = 8400  # the building row's centre line

    def destinations(self, *rows):
        index = types.SimpleNamespace(blocks={0xA0A0: tuple(town_index.Instance(*row) for row in rows)})
        source = types.SimpleNamespace(blocks={0xA0A0: self.BLOCK})
        return compact.care_destinations(source, index, self.TOWN)

    def care(self, destinations, x):
        with mock.patch.object(production, "_temperate_coverage_noise", return_value=0.5), \
                mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            return compact._parent_admitted(self.BLOCK, self.TOWN, destinations).care(x, self.ROW)

    def test_a_town_destination_keeps_ground_with_the_expected_fade(self):
        # A lifestone 20 m east of the building: the building alone gives it half care.
        lifestone = 6800
        town = self.destinations(("lifestone", 0, lifestone, self.ROW, 0, False, "Life Stone"))
        self.assertEqual(town, {(0xA0 * 8 + 2, 0xA0 * 8 + 3): ((self.ORIGIN + lifestone, self.ORIGIN + self.ROW, 1.0),)})
        self.assertAlmostEqual(self.care({}, lifestone), 0.5)
        # Full within 6 m of it, half at 12 m, none of its own past 18 m (the building's care
        # has faded there too), and it adds up with the building's care where both reach.
        for offset in (0, 300, 600):
            self.assertEqual(self.care(town, lifestone + offset), 1.0)
        self.assertAlmostEqual(self.care(town, lifestone + 1200), 0.5)
        self.assertEqual(self.care(town, lifestone + 1800), 0.0)
        fade = [self.care(town, lifestone + offset) for offset in range(600, 1800, 50)]
        self.assertEqual(fade, sorted(fade, reverse=True))
        between = 5800
        building = self.care({}, between)
        destination = 1 - compact._smoothstep(600, 1800, 1000)
        self.assertAlmostEqual(self.care(town, between), 1 - (1 - building) * (1 - destination))

    def test_only_town_destinations_on_the_ground_keep_ground(self):
        # Inside, perched on a tower, or past the town band from every building: no care.
        self.assertEqual(self.destinations(
            ("npc", 0x100, 6800, self.ROW, 0, False, "Shopkeeper"),
            ("npc", 0, 6800, self.ROW, 500, False, "Lookout"),
            ("portal", 0, 17000, self.ROW, 0, False, "Wild Portal")), {})
        # Inside the band a destination counts in part.
        partial = self.destinations(("well", 0, 4800 + 3600, self.ROW, 0, False, "Well"))
        (weight,) = [point[2] for points in partial.values() for point in points]
        self.assertAlmostEqual(weight, 1 - compact._smoothstep(2400, 4800, 3600))
        # Nor does an incomplete block's or one the source lacks.
        index = types.SimpleNamespace(blocks={0xA0A0: (town_index.Instance("well", 0, 6800, self.ROW, 0, False, "W"),)})
        incomplete = production.SourceBlock(0xA0A0, 1, (0,) * 81, (0,) * 81, 1, 0, 0, 0, bytes(32))
        self.assertEqual(compact.care_destinations(types.SimpleNamespace(blocks={0xA0A0: incomplete}), index, self.TOWN), {})
        self.assertEqual(compact.care_destinations(types.SimpleNamespace(blocks={}), index, self.TOWN), {})

    def test_a_town_without_destinations_is_unchanged(self):
        samples = range(0, 19200, 311)
        self.assertEqual([self.care({}, x) for x in samples],
                         [self.care(None, x) for x in samples])
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            self.assertEqual(coverage(buildings=self.TOWN), self._coverage({}))

    def test_the_lawn_and_the_long_grass_follow_a_destination(self):
        lifestone = 6800
        town = self.destinations(("lifestone", 0, lifestone, self.ROW, 0, False, "Life Stone"))
        with mock.patch.object(compact.ParentAdmission, "_uncut", return_value=0.0):
            self.assertLess(self._coverage(town), self._coverage({}))
        kit = dressing.KIT_INDEX["kit/temperate-lawn"]
        with mock.patch.object(dressing, "_WORKER_FIELDS", None):
            plain, _ = records(build_block(TEMPERATE, parents=compact._parent_admitted(FLAT, self.TOWN)))
            kept, _ = records(build_block(TEMPERATE, parents=compact._parent_admitted(FLAT, self.TOWN, town)))
        near = [row for row in kept if row[0] == kit and abs(row[2] - lifestone) < 600 and abs(row[3] - self.ROW) < 600]
        before = [row for row in plain if row[0] == kit and abs(row[2] - lifestone) < 600 and abs(row[3] - self.ROW) < 600]
        self.assertGreater(len(near), len(before))

    def _coverage(self, destinations):
        control = production.TerrainControl(b"", 128, {
            (x << 8) | y: production.TerrainControlEntry(0, TEMPERATE, 0, 0)
            for x in range(0x9F, 0xA2) for y in range(0x9F, 0xA2)}, bytes(32))
        with mock.patch.object(compact, "_WORKER_CONTROL", control), \
                mock.patch.object(compact, "_WORKER_FIELDS", None):
            return compact._build_block((0xA0A0, self.BLOCK, compact._parent_admitted(
                self.BLOCK, self.TOWN, destinations), 0))[5]


class SettlementClearanceTests(unittest.TestCase):
    def test_a_region_relaxes_the_settlement_keepout_only_where_it_stores_clearance(self):
        # A building in the block's centre 24 m cell clears its cell and a ramp around it.
        town = {(0xA0 * 8 + 3, 0xA0 * 8 + 3)}
        open_ground = coverage()
        kept = coverage(buildings=town)
        self.assertLess(kept, open_ground)
        # Neutral fields (or fields on other channels) keep the keepout exactly.
        self.assertEqual(coverage(fields(("settlement.clearance", 1.0)), town), kept)
        self.assertEqual(coverage(fields(("coverage.density", 1.0)), town), kept)
        # Clearance 0 admits every candidate the keepout took; 0.5 about half of them.
        self.assertEqual(coverage(fields(("settlement.clearance", 0.0)), town), open_ground)
        half = coverage(fields(("settlement.clearance", 0.5)), town)
        self.assertLess(kept, half)
        self.assertLess(half, open_ground)
        self.assertAlmostEqual((half - kept) / (open_ground - kept), 0.5, delta=0.1)


class TierBindingTests(unittest.TestCase):
    def test_the_marker_and_index_carry_the_fields_tag_only_when_fields_exist(self):
        none = ground_fields.Fields(ground_fields.to_bytes(ground_fields.rasterize([])))
        self.assertEqual(none.tag(compact.FIELD_CHANNELS), 0)
        steered = fields(("coverage.density", 0.5))
        tag = steered.tag(compact.FIELD_CHANNELS)
        self.assertNotEqual(tag, 0)
        self.assertEqual(steered.tag(dressing.FIELD_CHANNELS), 0)
        self.assertNotEqual(fields(("coverage.density", 0.6)).tag(compact.FIELD_CHANNELS), tag)
        plain = coverage_tier.VersionMarker(3, 27, 17)
        self.assertEqual(coverage_tier.marker_text(plain).count("\n"), 4)
        # A mismatch only in the tag still reads as a difference in stage and bundle errors.
        self.assertNotEqual(plain.describe(), coverage_tier.VersionMarker(3, 27, 17, tag).describe())
        for marker in (plain, coverage_tier.VersionMarker(3, 27, 17, tag)):
            text = coverage_tier.marker_text(marker).encode("ascii")
            self.assertEqual(coverage_tier.parse_version_marker(text), marker)
        with self.assertRaises(coverage_tier.BiomeCoverageTierError):
            coverage_tier.parse_version_marker(b"format=3\nrecipe=27\nchunk=17\nfields=0\ntier=compact-coverage\n")
        with self.assertRaises(coverage_tier.BiomeCoverageTierError):
            coverage_tier.parse_version_marker(b"fields=5\nformat=3\nrecipe=27\nchunk=17\ntier=compact-coverage\n")

    def test_both_world_tiers_bind_the_town_index(self):
        self.enterContext(fixture_regions())
        tag = town_index.load().tag()
        self.assertNotEqual(tag, 0)
        self.assertEqual(coverage_tier.source_versions().towns_tag, tag)
        self.assertEqual(family_tier.source_versions().towns_tag, tag)
        marker = coverage_tier.VersionMarker(3, 30, 17, 0, tag)
        both = coverage_tier.VersionMarker(3, 30, 17, 7, tag)
        for value in (marker, both):
            self.assertEqual(coverage_tier.parse_version_marker(
                coverage_tier.marker_text(value).encode("ascii")), value)
        self.assertNotEqual(marker.describe(), coverage_tier.VersionMarker(3, 30, 17).describe())
        index = coverage_tier.TIER.create_index(versions=both, entries=[
            artifact.ArtifactEntry(coverage_tier.VERSION_MARKER_NAME, 1, bytes(32)),
            *(artifact.ArtifactEntry(coverage_tier.chunk_file_name(origin, 17), 1, bytes(32))
              for origin in coverage_tier.world_chunk_origins())])
        self.assertEqual(coverage_tier.parse(index.canonical_json()).versions, both)
        with self.assertRaises(coverage_tier.BiomeCoverageTierError):
            coverage_tier.parse_version_marker(b"format=3\nrecipe=30\nchunk=17\ntowns=1\nfields=1\ntier=compact-coverage\n")


if __name__ == "__main__":
    unittest.main()
