"""Admission and feathering at a connected retail frozen field."""
import unittest

import numpy as np

from tools.biome.tundra_slate_bake import (
    GRASS_REACH,
    ROCK_REACH,
    WORLD_MIN_FROZEN_VERTICES,
    frozen_field,
    grass_weights,
    paint_tile,
    slate_weights,
)


class TundraSlateBakeTests(unittest.TestCase):
    def test_connected_frozen_field_fades_through_rock(self):
        ground = np.zeros((12, 6 + ROCK_REACH), np.uint8)
        ground[2:6, 2:5] = 2
        ground[5, 2:5] = 15
        ground[6, 5] = 2  # Diagonal and disconnected.
        ground[3, 5] = 13  # Sedimentary rock interrupts this edge.
        weights = slate_weights(ground)
        spread = weights[4, 5:5 + ROCK_REACH]
        self.assertTrue(np.all(spread[:ROCK_REACH//2] == 1))
        self.assertTrue(np.all(np.diff(spread[ROCK_REACH//2 - 1:]) < 0))
        self.assertAlmostEqual(spread[-1], .35)
        self.assertEqual(weights[4, 5 + ROCK_REACH], 0)
        self.assertEqual(weights[3, 5], 0)
        self.assertEqual(weights[6, 5], 0)
        ground[:, 8] = 13
        self.assertFalse(slate_weights(ground)[:, 9:].any())
        ground[5, 2] = 1
        self.assertFalse(slate_weights(ground).any())

    def test_paint_respects_contributing_layers_and_roads(self):
        indices = np.zeros((4, 4, 2), np.uint8)
        weights = np.zeros_like(indices)
        indices[0, :, 1] = 13
        weights[0, :, 0] = [0, 1, 128, 255]
        weights[1, 0, 1] = 1
        paint = paint_tile(np.ones((9, 9)), np.zeros((9, 9)), indices, weights)
        self.assertEqual(paint[0].tolist(), [255, 0, 0, 0])
        self.assertEqual(paint[1].tolist(), [0, 255, 255, 255])

    def test_paint_travels_through_grass_but_cannot_cross_open_water(self):
        terrain = np.ones((1, GRASS_REACH + 2), np.uint8)
        terrain[0, :5] = [0, 14, 1, 3, 9]
        slate = np.zeros_like(terrain, dtype=float)
        slate[0, 0] = .75
        grass = grass_weights(terrain, slate)[0]
        self.assertTrue(np.all(grass[1:1 + GRASS_REACH//2] == .75))
        self.assertTrue(np.all(np.diff(grass[GRASS_REACH//2:-1]) < 0))
        self.assertAlmostEqual(grass[-2], .75 * .35)
        self.assertEqual(grass[-1], 0)
        terrain[0, 3] = 16
        self.assertFalse(grass_weights(terrain, slate)[0, 3:].any())

    def test_mixed_terrain_uses_its_grass_share(self):
        indices = np.zeros((3, 3, 2), np.uint8)
        indices[:, :, 1] = 14
        weights = np.zeros_like(indices)
        weights[:, :, 0] = [0, 128, 255]
        paint = paint_tile(np.ones((9, 9)), np.full((9, 9), .30), indices, weights)
        self.assertEqual(paint[0].tolist(), [255, 165, 76])

    def test_volcanic_collar_excludes_caldera_snow_without_blocking_distant_tundra(self):
        ground = np.zeros((16, 32), np.uint8)
        # Volcanic caldera snow (type 2 right next to type 25 Lava and type 26 Ash).
        ground[2:6, 2:6] = 2
        ground[4, 6] = 25
        ground[5, 6] = 26
        # Non-volcanic tundra field well outside the volcanic collar and ROCK_REACH.
        ground[2:6, 22:26] = 15
        weights = slate_weights(ground)
        grass = grass_weights(ground, weights)
        # Lava/Ash and the caldera snow within the 3-vertex volcanic collar produce no tundra slate.
        self.assertFalse(weights[:, :10].any())
        self.assertFalse(grass[:, :10].any())
        # Distant non-volcanic snowfield still paints adjacent BarrenRock normally.
        self.assertGreater(weights[4, 26], 0.9)

    def test_world_threshold_excludes_small_alpine_peak_caps(self):
        ground = np.zeros((32, 64), np.uint8)
        # 250-vertex alpine snow cap (like South Direlands 0x5614/0x5017) stays with Barren Mountains.
        ground[2:12, 2:27] = 2
        # Broad 625-vertex tundra sheet qualifies for world-wide Tundra.
        ground[2:27, 34:59] = 15
        field = frozen_field(ground, min_vertices=WORLD_MIN_FROZEN_VERTICES)
        self.assertFalse(field[:, :30].any())
        self.assertTrue(field[2:27, 34:59].all())
