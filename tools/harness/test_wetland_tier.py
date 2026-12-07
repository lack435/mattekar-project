"""Wetland shore/interior continuity and filtering along a streamed page boundary."""
import unittest

import numpy as np

from tools.biome import wetland_bank, wetland_floor, wetland_tier
from tools.biome.wetland_region import MarshRegion


class FlatMarsh:
    def weights(self, x, y, groups):
        water = x < 0
        return np.stack((~water, water, np.zeros(x.shape))).astype(float)

    def canopy_trees(self, center, span):
        return [(True, 2600., 0.)]

    def height(self, x, y):
        return 600.


class WetlandTests(unittest.TestCase):
    def test_connected_mud_crosses_block_but_water_does_not_join_marshes(self):
        class Terrain:
            def record(self, word):
                x, y = (word >> 8) * 8, (word & 255) * 8
                types = np.ones((9, 9), dtype=int)
                for column, soil in ((7, 4), (8, 5), (9, 16), (10, 4)):
                    if x <= column <= x + 8 and y <= 10 <= y + 8:
                        types[10 - y, column - x] = soil
                return None, types << 2

        world = FlatMarsh()
        world.terrain = Terrain()
        region = MarshRegion(world, (7, 10))
        east = np.array([7., 7.5, 8., 10., 13.]) * 24
        south = np.full_like(east, -240.)
        np.testing.assert_array_equal(region.coverage(east, south), [1, 1, 1, 0, 0])
        east = np.array([8., 9., 9.5, 10., 13.]) * 24
        np.testing.assert_array_equal(region.coverage(east, south, grass=True), [1, 1, .5, 0, 0])

    def test_woodland_meets_bank_without_covering_water(self):
        world = FlatMarsh()
        bank, _, _ = wetland_bank.build(world, (0, 0), 72)
        floor, instances = wetland_floor.build(world, (0, 0), 72)
        mid = len(bank)//2
        # A transect from the creeping shore up to the former gap, 26 m inland.
        x = np.arange(mid + 4, mid + 73)
        combined = 1 - (1 - bank[mid,x,3]) * (1 - floor[mid,x,2])
        self.assertGreater(combined.min(), .94)
        self.assertEqual(floor[mid,mid-8,2], 0.)
        self.assertEqual(bank[mid,mid-8,3], 0.)
        self.assertTrue(all(row[2] >= 0 for row in instances))
        self.assertGreater(floor[mid,mid+69,0], .6)

    def test_shared_page_gutter_and_empty_outer_edge(self):
        grid = np.random.default_rng(13).random((256,256,4))
        def cut(west):
            return np.asarray(wetland_tier.tile(grid,west, -6, (19200,9600),384,272,.75))
        left, right = cut(-6), cut(186)
        np.testing.assert_array_equal(left[:,-16:],right[:,:16])
        self.assertFalse(left[:,:8].any())
        self.assertTrue(left[:,10:20].any())

    def test_world_discovery_finds_disconnected_swamps_and_excludes_isolated_mud(self):
        class SparseTerrain:
            def __init__(self):
                # Swamp A at (16, 16) with adjoining mud at (17, 16);
                # Disconnected Swamp B at (40, 40);
                # Isolated ordinary mud at (28, 28) with no type-4 neighbor.
                self.cells = {
                    (16, 16): 4,
                    (17, 16): 5,
                    (40, 40): 4,
                    (28, 28): 5,
                }
                self.blocks = {}
                for (vx, vy), soil in self.cells.items():
                    word = ((vx // 8) << 8) | (vy // 8)
                    types = self.blocks.setdefault(word, np.ones((9, 9), dtype=int))
                    types[vy % 8, vx % 8] = soil

            def record(self, word):
                types = self.blocks.get(word)
                if types is None:
                    return None
                return None, types << 2

        world = FlatMarsh()
        world.terrain = SparseTerrain()
        region = MarshRegion(world)
        # Swamp A (type 4 + connected mud) and Swamp B (type 4) are owned;
        # isolated mud at (28, 28) is native but NOT owned.
        east = np.array([16., 17., 28., 40.]) * 24
        south = -np.array([16., 16., 28., 40.]) * 24
        np.testing.assert_array_equal(region.coverage(east, south), [1, 1, 0, 1])
        self.assertIn((2 << 8) | 2, region.words)
        self.assertIn((5 << 8) | 5, region.words)
        self.assertNotIn((3 << 8) | 3, region.words)

    def test_grass_window_admission_preserves_authored_grass_bank_without_marsh_bleed(self):
        class SingleSwampTerrain:
            def record(self, word):
                if word != ((2 << 8) | 2):
                    return None
                types = np.ones((9, 9), dtype=int)
                types[0, 0] = 4
                return None, types << 2

        world = FlatMarsh()
        world.terrain = SingleSwampTerrain()
        # Grass window centered at (40 * 24 m, -40 * 24 m) = (96000, -96000) cm, span 192 m.
        region = MarshRegion(world, grass_windows=[((96000, -96000), 192)])
        east = np.array([40.]) * 24
        south = np.array([-40.]) * 24
        # Outside marsh: marsh coverage stays 0, but grass coverage is admitted inside the window.
        np.testing.assert_array_equal(region.coverage(east, south, grass=False), [0.])
        np.testing.assert_array_equal(region.coverage(east, south, grass=True), [1.])
