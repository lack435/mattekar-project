import unittest

import numpy as np

from tools.biome.tundra_cover_bake import hollow_strength


class HollowSedgeTests(unittest.TestCase):
    def test_shallow_trough_on_a_hillside(self):
        east = np.zeros(4)
        north = np.zeros(4)
        grade = np.array([.1, .1, .1, .5])
        curvature = np.array([.01, 0., -.01, .01])

        class Terrain:
            def sample(self, x, y):
                return grade*y + curvature*x*x

        terrain = Terrain()
        strength = hollow_strength(terrain, east, north, terrain.sample(east, north), grade)
        # A trough, a plane, a ridge, and a trough on a steep hillside.
        self.assertGreater(strength[0], 0.)
        np.testing.assert_array_equal(strength[1:], 0.)
