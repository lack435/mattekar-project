import json
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import volcanic_corner_v1 as v, production_v1 as p


class VolcanicCornerTests(unittest.TestCase):
    def rows(self, control=(6, 6, 128, 0), mask=0, gap=0, exclusion=0):
        word = 0xB9EE
        source = SimpleNamespace(blocks={word: object()})
        cells = {(word, x, y): SimpleNamespace(profile='profile/obsidian',
                 exclusion_bits=exclusion, zone_id=bytes(32))
                 for x in range(8) for y in range(8)}
        keys = {key: i for i, key in enumerate(('profile/obsidian', *v.SPECIES))}
        with patch.object(p, '_terrain_gradient', return_value=(0, 0)), \
             patch.object(p, '_position_height', return_value=1000), \
             patch.object(p, '_wrapped_position_height', return_value=1000+gap), \
             patch.object(p, '_temperate_control_sample', return_value=control):
            return v.build_rows(source, cells, SimpleNamespace(resolution=128), mask, keys, word)

    def test_bounded_repeatable_patch_crosses_landblock_seam(self):
        rows = [row for word in v.LANDBLOCKS for row in v.candidates(word)]
        self.assertEqual(rows, [row for word in v.LANDBLOCKS for row in v.candidates(word)])
        self.assertTrue(tuple(v.candidates(0xB9EE)))
        self.assertTrue(tuple(v.candidates(0xB9EF)))
        self.assertFalse(tuple(v.candidates(0xAEAD)))
        self.assertEqual(len(rows), len({row[0] for row in rows}))
        self.assertTrue(all(0 <= row[1] < 19200 and 0 <= row[2] < 19200 for row in rows))

    def test_normal_path_is_shallow_remastered_only(self):
        rows = self.rows()
        self.assertTrue(rows)
        self.assertEqual(rows, self.rows())
        for row in rows:
            self.assertLess(row[13], 1000)
            self.assertLess(row[14]/65536, .85)
            self.assertTrue(row[-1] & p.PLACEMENT_FLAG_REMASTERED_ONLY)

    def test_unsuitable_ground_and_scenery_rejected(self):
        for control in ((6, 6, 128, 1), (25, 25, 128, 0), (2, 2, 128, 0),
                        (6, 25, 1, 0), (255, 255, 128, 0)):
            self.assertFalse(self.rows(control=control))
        self.assertFalse(self.rows(mask=(1 << (128*128))-1))
        self.assertFalse(self.rows(gap=11))
        self.assertFalse(self.rows(exclusion=1))

    def test_vertex_fit_buries_skirt_over_terrain_crease(self):
        from tools.biome import volcanic_wall_v1 as wall
        vertices = [(10, 0, -7.5), (0, 0, 10)]
        with patch.object(wall, 'mesh_vertices', return_value=vertices), \
             patch.object(p, '_wrapped_position_height',
                          side_effect=lambda blocks, word, x, y: 990 if x == 10 else 1000):
            z = v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0, 65536, 0, 0, 0, 2)
        self.assertEqual(z, 995)
        self.assertLessEqual(z-7.5-990, -2)
        self.assertGreaterEqual(z+10-1000, 2)

    def test_vertex_fit_caps_height_and_rejects_hidden_or_missing_ground(self):
        from tools.biome import volcanic_wall_v1 as wall
        with patch.object(wall, 'mesh_vertices', return_value=[(0, 0, -7.5), (0, 0, 30)]), \
             patch.object(p, '_wrapped_position_height', return_value=1000):
            self.assertEqual(v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0,
                                            65536, 0, 0, 0, 2), 984)
            self.assertIsNone(v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0,
                                             65536, 0, 0, 0, 29))
        with patch.object(p, '_wrapped_position_height', return_value=None):
            self.assertIsNone(v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0,
                                             65536, 0, 0, 0, 2))

    def test_vertex_fit_uses_runtime_turn_units_for_nonzero_angles(self):
        from tools.biome import volcanic_wall_v1 as wall
        # Quarter-turn yaw maps local +X onto world -Y; the rotated skirt hits a low step.
        with patch.object(wall, 'mesh_vertices', return_value=[(10, 0, -7.5), (0, 0, 10)]), \
             patch.object(p, '_wrapped_position_height',
                          side_effect=lambda blocks, word, x, y: 990 if (x, y) == (0, 10) else 1000):
            self.assertEqual(v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0,
                                            65536, 8192, 0, 0, 2), 995)
        # A quarter-turn pitch maps +X to +Z; scale Q16 remains a separate convention.
        with patch.object(wall, 'mesh_vertices', return_value=[(0, 0, -7.5), (30, 0, 0)]), \
             patch.object(p, '_wrapped_position_height', return_value=1000):
            self.assertEqual(v.fitted_height({}, 0xB9EE, 0, 0, 1000, 0,
                                            65536, 0, 8192, 0, 2), 984)


if __name__ == '__main__':
    unittest.main()
