"""The axes the item reference and compare renders frame a Setup by (tools/items/view_axes.py, #3287)."""
import unittest

from tools.items.view_axes import view_axes


class ViewAxesTest(unittest.TestCase):
    def test_a_long_thin_item_stands_on_its_long_axis_and_faces_its_thin_one(self):
        # A sword along z, broad face across x: up is z, the front view looks down y.
        self.assertEqual(view_axes((0.08, 0.01, 1.1)), (2, 1, 0))

    def test_a_placeholder_cube_still_gets_three_distinct_axes(self):
        # 0x020012ED: a 0.12 m cube, where the long and thin axes used to coincide and the mid axis came out as 3.
        self.assertEqual(view_axes((0.12, 0.12, 0.12)), (0, 1, 2))

    def test_partial_ties_keep_the_first_axis(self):
        # A square-section bar and a square plate keep the views they rendered with before the fix.
        self.assertEqual(view_axes((0.1, 0.1, 0.9)), (2, 0, 1))
        self.assertEqual(view_axes((0.02, 0.4, 0.4)), (1, 0, 2))
        self.assertEqual(view_axes((0.4, 0.02, 0.02)), (0, 1, 2))


if __name__ == '__main__':
    unittest.main()
