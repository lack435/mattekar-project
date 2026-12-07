"""surface_tags: each generated triangle takes the retail surface it stands in for."""
import unittest

import numpy as np

from tools.items import surface_tags

STEEL, CRYSTAL = 0x08000550, 0x0800088A


def strip(x0, x1, y=0.0):
    """Two triangles covering a 1-wide rectangle from x0 to x1 in the z = 0 plane."""
    return [[(x0, y, 0), (x1, y, 0), (x1, y + 1, 0)], [(x0, y, 0), (x1, y + 1, 0), (x0, y + 1, 0)]]


class SurfaceTagTests(unittest.TestCase):
    def setUp(self):
        # A steel grip from x 0..2 and a crystal head from x 2..3.
        self.retail = np.array(strip(0, 2) + strip(2, 3), dtype=float)
        self.surfaces = np.array([STEEL, STEEL, CRYSTAL, CRYSTAL])

    def test_each_triangle_takes_the_nearest_surface(self):
        centres = [(0.5, 0.5, 0.1), (1.9, 0.5, -0.2), (2.6, 0.5, 0.3), (5.0, 0.5, 0.0)]
        self.assertEqual(surface_tags.tag(centres, self.retail, self.surfaces).tolist(),
                         [STEEL, STEEL, CRYSTAL, CRYSTAL])

    def test_nearest_counts_edges_and_corners_not_centres(self):
        # Beside the long steel strip's far edge, but nearer the crystal's centre than the steel's: steel.
        self.assertEqual(surface_tags.tag([(1.5, 2.0, 0.0)], self.retail, self.surfaces).tolist(), [STEEL])
        self.assertEqual(surface_tags.tag([(-1.0, -1.0, 0.5)], self.retail, self.surfaces).tolist(), [STEEL])

    def test_a_gem_keeps_its_crystal_and_its_setting_never_takes_the_crystal(self):
        # The fit replaced the crystal with a gem: the gem keeps the crystal's surface, and a generated setting
        # touching the retail crystal takes the steel, as the fit's brightness pass treats it.
        centres = [(2.5, 0.5, 0.0), (2.5, 0.5, 0.05)]
        self.assertEqual(surface_tags.tag(centres, self.retail, self.surfaces, [CRYSTAL, 0]).tolist(),
                         [CRYSTAL, STEEL])

    def test_a_gem_naming_a_surface_the_setup_lacks_is_refused(self):
        with self.assertRaises(ValueError):
            surface_tags.tag([(0, 0, 0)], self.retail, self.surfaces, [0x08000001])

    def test_payload_centres_and_gems(self):
        lod = {'vertices': [[0, 0, 0, 0, 0, 1, 0, 0], [3, 0, 0, 0, 0, 1, 0, 0], [0, 3, 0, 0, 0, 1, 0, 0]],
               'indices': [0, 1, 2, 2, 1, 0], 'gems': [{'surface': '0x0800088A', 'triangles': [1]}]}
        self.assertEqual(surface_tags.payload_centres(lod).tolist(), [[1, 1, 0], [1, 1, 0]])
        self.assertEqual(surface_tags.payload_gems(lod).tolist(), [0, CRYSTAL])


if __name__ == '__main__':
    unittest.main()
