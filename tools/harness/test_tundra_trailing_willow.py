import unittest

import numpy as np

from tools.biome.tundra_cover_bake import TRAILING_WILLOW, place_trailing, trailing_fits


class TrailingWillowTests(unittest.TestCase):
    def test_clearance_includes_tip_across_landblock_edge(self):
        class Hillside:
            def sample(self, x, y):
                return .1*y

        # Start at the east edge of a block; the narrow crown fits here.
        args = (191., 48., 4.8, 0., .1, 0., 1., Hillside(), 128)
        self.assertTrue(trailing_fits(*args, lambda x, y: False))
        self.assertFalse(trailing_fits(*args, lambda x, y: x == 129))

        class Ledge:
            def sample(self, x, y):
                return .1*y + np.where(x > 193., .25, 0.)

        self.assertFalse(trailing_fits(*args[:7], Ledge(), 128, lambda x, y: False))

    def test_only_the_clear_member_changes_in_a_chosen_pocket(self):
        # Four pockets have no room. The fifth has two shrubs, one clear.
        rows = [[float(i), 0., 0., 0., 0., .3, 1.] for i in range(6)]
        groups = {3: [row.copy() for row in rows]}
        pockets = dict.fromkeys(range(5))
        pockets[4] = ((True, 2., 5., 0.), (5., 0.), 1.1)
        place_trailing({"block": groups}, pockets)
        self.assertEqual(groups[3], rows[:-1])
        self.assertEqual(groups[TRAILING_WILLOW], [[5., 0., 0., 0., 0., 1.1, 1.]])
