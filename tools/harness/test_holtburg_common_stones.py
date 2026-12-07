"""Terrain fitting and keepout behavior for the small common stones."""
import math
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome.holtburg_common_stones import build_rows


class HoltburgCommonStoneTests(unittest.TestCase):
    def rows(self, wear=0, normal=1, admitted=True):
        source = SimpleNamespace(blocks={0xA9B4: SimpleNamespace(raw_water_mask=0)})
        wear_field = SimpleNamespace(sample=lambda *args: wear)
        with patch('tools.biome.holtburg_common_stones.admitted', return_value=admitted), \
             patch('tools.biome.holtburg_common_stones.road_coverage', return_value=0), \
             patch('tools.biome.holtburg_common_stones.terrain_sample', return_value=(6600, normal)):
            return build_rows(source, None, None, wear_field, 100, 100, -20)

    def test_fitted_stones_keep_clearance_and_bury_their_bases(self):
        rows = self.rows()
        self.assertGreater(len(rows), 20)
        for (x, y, z), yaw, (sx, sy, sz) in rows:
            self.assertEqual(sx, sy)
            self.assertGreaterEqual(sx, .17)
            self.assertLessEqual(sx, .37)
            self.assertGreaterEqual(sz, .13)
            self.assertLessEqual(sz, .23)
            self.assertAlmostEqual(z - 20 * sz, 6597)
            self.assertLessEqual(abs(yaw), 180)
        for index, (position, _, scale) in enumerate(rows):
            for other, _, other_scale in rows[:index]:
                self.assertGreaterEqual(math.hypot(position[0]-other[0], position[1]-other[1]),
                                        100 * (scale[0] + other_scale[0]) + 8 - 1e-8)

    def test_wear_scenery_and_steep_ground_reject_stones(self):
        self.assertEqual(self.rows(wear=1), [])
        self.assertEqual(self.rows(normal=.5), [])
        self.assertEqual(self.rows(admitted=False), [])


if __name__ == '__main__':
    unittest.main()
