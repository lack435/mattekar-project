import json
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import volcanic_corner_v1 as v, production_v1 as p


class VolcanicCornerTests(unittest.TestCase):
    def test_formation_stream_is_deterministic_and_stays_inside_block(self):
        rows = list(v.formation_stream(0xB9EF, lambda x, y: True))
        self.assertTrue(rows)
        self.assertEqual(rows, list(v.formation_stream(0xB9EF, lambda x, y: True)))
        self.assertEqual(len(rows), len({row[0] for row in rows}))
        self.assertTrue(all(0 <= row[1] < 19200 and 0 <= row[2] < 19200 for row in rows))
        self.assertEqual(list(v.formation_stream(0xB9EF, lambda x, y: False)), [])

    def test_fit_piece_rejects_steep_slopes_and_plane_gaps(self):
        word = 0xB9EF
        blocks = {word: object()}
        sample = next(v.samples())
        with patch.object(p, '_terrain_gradient', return_value=(0, 0)), \
             patch.object(p, '_position_height', return_value=1000), \
             patch.object(p, '_wrapped_position_height', return_value=1000):
            fit = v.fit_piece(blocks, word, 4800, 4800, sample, 0.0)
            self.assertIsNotNone(fit)
            self.assertLess(fit[5], 1000)
        with patch.object(p, '_terrain_gradient', return_value=(4000, 0)):
            self.assertIsNone(v.fit_piece(blocks, word, 4800, 4800, sample, 0.0))
        with patch.object(p, '_terrain_gradient', return_value=(0, 0)), \
             patch.object(p, '_position_height', return_value=1000), \
             patch.object(p, '_wrapped_position_height', return_value=1011):
            self.assertIsNone(v.fit_piece(blocks, word, 4800, 4800, sample, 0.0))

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
