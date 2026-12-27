"""Tests for ue/Tools/lod_surface_guard.py."""
from pathlib import Path
import math
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue' / 'Tools'))
import lod_surface_guard as guard  # noqa: E402


class LodSurfaceGuardTest(unittest.TestCase):
    def test_triangle_normals_and_areas(self):
        verts = [(0.0, 0.0, 0.0), (2.0, 0.0, 0.0), (0.0, 4.0, 0.0), (0.0, 0.0, 0.0)]
        tris = [(0, 1, 2), (0, 3, 0), (-1, 0, 1)]
        normals, areas = guard.triangle_normals_and_areas(verts, tris)
        self.assertAlmostEqual(areas[0], 4.0)
        self.assertEqual(normals[0], (0.0, 0.0, 1.0))
        self.assertEqual(areas[1], 0.0)
        self.assertEqual(areas[2], 0.0)

    def test_sample_surface_points_deterministic(self):
        verts = [(0.0, 0.0, 0.0), (10.0, 0.0, 0.0), (0.0, 10.0, 0.0)]
        tris = [(0, 1, 2)]
        normals, areas = guard.triangle_normals_and_areas(verts, tris)
        first = guard.sample_surface_points(verts, tris, normals, areas, count=12, seed=42)
        second = guard.sample_surface_points(verts, tris, normals, areas, count=12, seed=42)
        self.assertEqual(len(first), 12)
        self.assertEqual(first, second)
        for (x, y, z), n in first:
            self.assertGreaterEqual(x, 0.0)
            self.assertGreaterEqual(y, 0.0)
            self.assertLessEqual(x + y, 10.0001)
            self.assertEqual(z, 0.0)
            self.assertEqual(n, (0.0, 0.0, 1.0))

    def test_damaged_share_detects_flips_and_holes(self):
        clean = [math.cos(math.radians(5.0))] * 98 + [math.cos(math.radians(20.0))] * 2
        p95, bad = guard.damaged_share(clean)
        self.assertLess(p95, 25.0)
        self.assertEqual(bad, 0.0)
        self.assertTrue(guard.is_clean(p95, bad))

        flipped = [1.0] * 90 + [-1.0] * 10
        p95, bad = guard.damaged_share(flipped)
        self.assertAlmostEqual(p95, 180.0, places=3)
        self.assertAlmostEqual(bad, 0.10, places=4)
        self.assertFalse(guard.is_clean(p95, bad))

        holed = [1.0] * 94 + [None] * 6
        p95, bad = guard.damaged_share(holed)
        self.assertAlmostEqual(p95, 180.0, places=3)
        self.assertAlmostEqual(bad, 0.06, places=4)
        self.assertFalse(guard.is_clean(p95, bad))

        with self.assertRaises(ValueError):
            guard.damaged_share([])

    def test_level_ceiling_keeps_explicit_clean_fraction_and_caps_raised(self):
        # Small mesh explicitly requesting 0.65 keeps 0.65 as ceiling
        self.assertAlmostEqual(guard.level_ceiling(0.65, 1.0), 0.65)
        # Level requesting 0.35 after 0.65 may raise at most to 0.65 * 0.60 = 0.39
        self.assertAlmostEqual(guard.level_ceiling(0.35, 0.65), 0.39)
        # Never exceeds prev_kept_fraction
        self.assertAlmostEqual(guard.level_ceiling(0.50, 0.42), 0.42)


if __name__ == '__main__':
    unittest.main()
