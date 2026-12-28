"""The LOD chain measurements (tools/lod/metrics.py) on small synthetic levels."""
from pathlib import Path
import sys
import unittest

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from tools.lod import metrics  # noqa: E402
import lod_budget  # noqa: E402


def blade(x, width, length=100.0, z=0.0):
    """A flat blade lying along +y at x, as two triangles (cm)."""
    a, b = (x - width / 2, 0.0, z), (x + width / 2, 0.0, z)
    c, d = (x + width / 2, length, z), (x - width / 2, length, z)
    return [(a, b, c), (a, c, d)]


def clump(xs, width):
    return np.array([triangle for x in xs for triangle in blade(x, width)], dtype=np.float64)


class RasterizeTests(unittest.TestCase):
    def test_a_half_square_covers_half_the_grid(self):
        points = np.array([[(0.0, 0.0), (10.0, 0.0), (0.0, 10.0)]])
        covered = metrics.rasterize(points, 10).sum()
        self.assertGreaterEqual(covered, 45)
        self.assertLessEqual(covered, 55)

    def test_large_and_small_triangles_agree(self):
        # The vectorized path (small) and the per-triangle path (large) cover the same square.
        big = np.array([[(0.0, 0.0), (40.0, 0.0), (40.0, 40.0)], [(0.0, 0.0), (40.0, 40.0), (0.0, 40.0)]])
        cells = []
        for i in range(20):
            for j in range(20):
                x, y = 2.0 * i, 2.0 * j
                cells += [[(x, y), (x + 2, y), (x + 2, y + 2)], [(x, y), (x + 2, y + 2), (x, y + 2)]]
        self.assertTrue(np.array_equal(metrics.rasterize(big, 48), metrics.rasterize(np.array(cells), 48)))

    def test_a_sub_pixel_sliver_draws_almost_nothing(self):
        # Like the GPU without conservative rasterization: a far, thin blade mostly vanishes.
        sliver = np.array([[(10.2, 0.0), (10.4, 0.0), (10.3, 30.0)]])
        self.assertLessEqual(metrics.rasterize(sliver, 40).sum(), 3)


class SilhouetteTests(unittest.TestCase):
    FINE = clump([0.0, 30.0, 60.0], 10.0)

    def change(self, coarse, distance_cm=1000.0):
        centre, radius = metrics.bounds([self.FINE, coarse])
        return metrics.silhouette_change(self.FINE, coarse, centre, radius, distance_cm)

    def test_an_identical_level_changes_nothing(self):
        result = self.change(self.FINE.copy())
        self.assertEqual(result['changed_px'], 0.0)
        self.assertEqual(result['coverage_min'], 1.0)

    def test_a_thinned_level_loses_coverage(self):
        result = self.change(clump([0.0, 30.0, 60.0], 5.0))
        self.assertLess(result['coverage_min'], .6)
        self.assertGreater(result['changed_px'], 0.0)

    def test_a_reshuffled_level_keeps_coverage_but_flips_pixels(self):
        # Same blade count and width in new places: no thinning, every blade pixel changes.
        moved = self.change(clump([15.0, 45.0, 75.0], 10.0))
        thinned = self.change(clump([0.0, 30.0, 60.0], 5.0))
        self.assertGreater(moved['coverage_max'], .9)
        self.assertGreater(moved['changed_px'], thinned['changed_px'])

    def test_a_level_appearing_from_nothing_is_not_full_coverage(self):
        # An upright blade in the x-z plane is edge-on from straight down and along x, so it
        # draws nothing there; a coarse level lying flat appears from nothing in those views
        # and must not read as 100%.
        fine = np.array([[(x, 0.0, z) for x, z in triangle]
                         for triangle in (((-5, 0), (5, 0), (5, 100)), ((-5, 0), (5, 100), (-5, 100)))],
                        dtype=np.float64)
        flat = clump([0.0], 10.0)
        centre, radius = metrics.bounds([fine, flat])
        result = metrics.silhouette_change(fine, flat, centre, radius, 1000.0)
        self.assertGreater(result['appears_from_nothing'], 0)
        self.assertNotEqual((result['coverage_min'], result['coverage_max']), (1.0, 1.0))
        same = metrics.silhouette_change(fine, fine.copy(), centre, radius, 1000.0)
        self.assertEqual(same['appears_from_nothing'], 0)

    def test_farther_swaps_change_fewer_pixels(self):
        near = self.change(clump([0.0, 30.0, 60.0], 5.0), 1000.0)['changed_px']
        far = self.change(clump([0.0, 30.0, 60.0], 5.0), 4000.0)['changed_px']
        self.assertLess(far, near / 4)

    def test_a_huge_mesh_is_rescaled_to_4k_pixels(self):
        fine, coarse = self.FINE * 40, clump([0.0, 30.0, 60.0], 5.0) * 40
        centre, radius = metrics.bounds([fine, coarse])
        # Near, the mesh is wider than MAX_GRID pixels and the grid is capped; far, it is not.
        near = metrics.silhouette_change(fine, coarse, centre, radius, radius * 2)['changed_px']
        far = metrics.silhouette_change(fine, coarse, centre, radius, radius * 4)['changed_px']
        self.assertGreater(2 * radius / (radius * 2 / metrics.lod_budget.focal_px()), metrics.MAX_GRID)
        # Halving the distance quadruples the pixels even when the grid is capped.
        self.assertAlmostEqual(near / far, 4.0, delta=.5)


class ChainTests(unittest.TestCase):
    def chain(self):
        return [clump([0.0, 30.0, 60.0], 10.0), clump([0.0, 30.0, 60.0], 8.0), clump([0.0, 60.0], 8.0)]

    def test_swaps_report_where_they_happen_now(self):
        report = metrics.analyse_chain(self.chain(), [1.0, .5, .2], samples=200)
        radius = report['radius_cm']
        for swap, size in zip(report['swaps'], (.5, .2)):
            self.assertAlmostEqual(swap['distance_m'], lod_budget.distance_for_size(radius, size) / 100, delta=.02)
            self.assertAlmostEqual(swap['medium_m'], swap['distance_m'] * metrics.MEDIUM_FOLIAGE_SCALE, delta=.02)

    def test_the_medium_scale_mirrors_the_scalability_config(self):
        # Mirror check: the audit's Medium column uses the scale Medium foliage quality sets.
        section, values = None, {}
        for line in (ROOT / 'ue' / 'Config' / 'DefaultScalability.ini').read_text(encoding='utf-8').splitlines():
            line = line.strip()
            if line.startswith('['):
                section = line
            elif section == '[FoliageQuality@1]' and line.startswith('foliage.LODDistanceScale='):
                values[section] = float(line.split('=', 1)[1])
        self.assertEqual(values.get('[FoliageQuality@1]'), metrics.MEDIUM_FOLIAGE_SCALE)

    def test_the_budget_distance_meets_the_budget(self):
        report = metrics.analyse_chain(self.chain(), [1.0, .5, .2], budget_px=2.0, samples=200)
        for swap in report['swaps']:
            moved = lod_budget.move_px(swap['move_cm'], swap['budget_distance_m'] * 100)
            self.assertLessEqual(moved, 2.0 + .01)  # the report rounds to the centimetre
            self.assertLessEqual(swap['silhouette_at_budget']['changed_px'], swap['silhouette_now']['changed_px'] + 1e-6)

    def test_lost_area_and_triangles_are_reported(self):
        report = metrics.analyse_chain(self.chain(), [1.0, .5, .2], samples=200)
        self.assertEqual(report['triangles'], [6, 6, 4])
        self.assertEqual(report['area_ratio'][0], 1.0)
        self.assertLess(report['area_ratio'][2], report['area_ratio'][1])

    def test_an_empty_level_is_refused(self):
        with self.assertRaises(ValueError):
            metrics.analyse_chain([clump([0.0], 10.0), np.zeros((0, 3, 3))], [1.0, .5])

    def test_a_swap_nearer_than_the_radius_is_measured_but_marked_rough(self):
        # The projection is orthographic; nearer than the radius perspective would change it.
        fine, coarse = clump([0.0, 30.0, 60.0], 10.0), clump([0.0, 30.0, 60.0], 9.0)
        centre, radius = metrics.bounds([fine, coarse])
        near = metrics.silhouette_change(fine, coarse, centre, radius, radius * .5)
        far = metrics.silhouette_change(fine, coarse, centre, radius, radius * 3)
        self.assertTrue(near['near'])
        self.assertFalse(far['near'])
        self.assertTrue(metrics.silhouette_change(fine, coarse, centre, radius, radius)['near'])
        self.assertGreater(near['changed_px'], far['changed_px'])


class AttributeDriftTests(unittest.TestCase):
    @staticmethod
    def _quad(size=100.0):
        return np.array([[(0.0, 0.0, 0.0), (size, 0.0, 0.0), (size, size, 0.0)],
                         [(0.0, 0.0, 0.0), (size, size, 0.0), (0.0, size, 0.0)]], dtype=np.float64)

    @staticmethod
    def _quad_uv(u0=0.0, u1=1.0, v0=0.0, v1=1.0):
        return np.array([[(u0, v0), (u1, v0), (u1, v1)],
                         [(u0, v0), (u1, v1), (u0, v1)]], dtype=np.float64)

    @staticmethod
    def _quad_normals(n=(0.0, 0.0, 1.0)):
        return np.broadcast_to(np.array(n, dtype=np.float64), (2, 3, 3)).copy()

    def test_matching_uvs_and_normals_have_zero_drift(self):
        quad = self._quad()
        uvs = self._quad_uv()
        norms = self._quad_normals()
        drift = metrics.attribute_drift(quad, quad, uvs, uvs, norms, norms, samples=200)
        self.assertAlmostEqual(drift['uv_move_cm'], 0.0, places=5)
        self.assertAlmostEqual(drift['normal_deg'], 0.0, places=5)

    def test_stretched_uvs_report_world_shift_and_pixels_even_with_zero_geometry_move(self):
        # Identical 100 cm square, but coarse stretches UVs across 2x width (like the windmill roof).
        quad = self._quad(100.0)
        fine_uv = self._quad_uv(0.0, 2.0, 0.0, 1.0)
        coarse_uv = self._quad_uv(0.0, 1.0, 0.0, 1.0)
        norms = self._quad_normals()
        report = metrics.analyse_chain([quad, quad], [1.0, .25], samples=300,
                                       uvs=[fine_uv, coarse_uv], normals=[norms, norms])
        swap = report['swaps'][0]
        self.assertEqual(swap['move_px'], 0.0)
        # Wrapped mod 1 across 2 tiles -> 0.5 tile max shift (25 cm), p95 ~ 23-24 cm (> 10 px).
        self.assertGreater(swap['uv_move_cm'], 20.0)
        self.assertGreater(swap['uv_px'], 10.0)
        self.assertAlmostEqual(swap['normal_deg'], 0.0, places=3)

    def test_tiling_whole_repeat_shift_is_ignored(self):
        quad = self._quad(100.0)
        fine_uv = self._quad_uv(0.0, 3.0, 0.0, 1.0)
        coarse_uv = self._quad_uv(1.0, 4.0, 0.0, 1.0)  # shifted by exactly +1 repeat
        drift = metrics.attribute_drift(quad, quad, fine_uv, coarse_uv, samples=200)
        self.assertAlmostEqual(drift['uv_move_cm'], 0.0, places=5)

    def test_slight_offset_across_uv_seam_does_not_jump_islands(self):
        # Two adjacent quads on separate UV islands, with 0.3 cm coarse offset across the seam.
        left = np.array([[(0.0, 0.0, 0.0), (50.0, 0.0, 0.0), (50.0, 100.0, 0.0)],
                         [(0.0, 0.0, 0.0), (50.0, 100.0, 0.0), (0.0, 100.0, 0.0)]], dtype=np.float64)
        right = left + np.array([50.0, 0.0, 0.0])
        fine = np.concatenate([left, right])
        coarse = fine.copy()
        coarse[:2, :, 0] -= 0.3
        coarse[2:, :, 0] -= 0.3
        uvs = np.concatenate([self._quad_uv(0.0, 0.4), self._quad_uv(0.6, 1.0)])
        drift = metrics.attribute_drift(fine, coarse, uvs, uvs, samples=300)
        self.assertLess(drift['uv_move_cm'], 1.0)

    def test_tilted_normal_reports_exact_angle(self):
        quad = self._quad(100.0)
        fine_n = self._quad_normals((0.0, 0.0, 1.0))
        coarse_n = self._quad_normals((0.0, 0.5, 0.8660254037844386))  # 30 deg tilt
        drift = metrics.attribute_drift(quad, quad, fine_normals=fine_n, coarse_normals=coarse_n, samples=200)
        self.assertIsNone(drift['uv_move_cm'])
        self.assertAlmostEqual(drift['normal_deg'], 30.0, delta=.1)

    def test_clean_uv_seam_does_not_false_trigger(self):
        # Two adjacent quads along x=50 with a UV seam (u jumps 1->0) identical in both levels.
        left = np.array([[(0.0, 0.0, 0.0), (50.0, 0.0, 0.0), (50.0, 100.0, 0.0)],
                         [(0.0, 0.0, 0.0), (50.0, 100.0, 0.0), (0.0, 100.0, 0.0)]], dtype=np.float64)
        right = left + np.array([50.0, 0.0, 0.0])
        tris = np.concatenate([left, right])
        uvs = np.concatenate([self._quad_uv(0.0, 1.0), self._quad_uv(0.0, 1.0)])
        drift = metrics.attribute_drift(tris, tris, uvs, uvs, samples=300)
        self.assertAlmostEqual(drift['uv_move_cm'], 0.0, places=5)

    def test_constant_uvs_report_zero_drift(self):
        quad = self._quad(100.0)
        zeros = np.zeros((2, 3, 2), dtype=np.float64)
        drift = metrics.attribute_drift(quad, quad, zeros, zeros, samples=100)
        self.assertEqual(drift['uv_move_cm'], 0.0)

    def test_degenerate_fine_uvs_with_changed_coarse_uvs_are_unmeasurable(self):
        quad = self._quad(100.0)
        zeros = np.zeros((2, 3, 2), dtype=np.float64)
        shifted = np.full((2, 3, 2), 0.5, dtype=np.float64)
        drift = metrics.attribute_drift(quad, quad, zeros, shifted, samples=100)
        self.assertIsNone(drift['uv_move_cm'])

    def test_small_corner_flip_hidden_from_p95_is_caught_by_bad_surface_pct(self):
        # 97% flat wall + 3% corner patch flipped 180 deg: p95 stays 0 deg, bad_surface_pct catches it.
        big = self._quad(100.0)  # area 10,000 cm^2
        corner = self._quad(17.5) + np.array([110.0, 0.0, 0.0])  # area ~306 cm^2 (~3%)
        mesh = np.concatenate([big, corner])
        fine_n = np.concatenate([self._quad_normals((0.0, 0.0, 1.0)), self._quad_normals((0.0, 0.0, 1.0))])
        coarse_n = np.concatenate([self._quad_normals((0.0, 0.0, 1.0)), self._quad_normals((0.0, 0.0, -1.0))])
        drift = metrics.attribute_drift(mesh, mesh, fine_normals=fine_n, coarse_normals=coarse_n, samples=1000)
        self.assertAlmostEqual(drift['normal_deg'], 0.0, delta=0.1)
        self.assertGreater(drift['bad_surface_pct'], 1.5)
        self.assertLess(drift['bad_surface_pct'], 5.0)

    def test_opened_hole_over_guard_threshold_counts_as_bad_surface(self):
        # 96% intact + 4% patch removed in coarse (> 8 cm away): bad_surface_pct reports the hole.
        big = self._quad(100.0)
        patch = self._quad(20.0) + np.array([150.0, 0.0, 0.0])  # area 400 cm^2 (~3.85%), 50 cm gap
        fine = np.concatenate([big, patch])
        fine_n = np.concatenate([self._quad_normals((0.0, 0.0, 1.0)), self._quad_normals((0.0, 0.0, 1.0))])
        coarse_n = self._quad_normals((0.0, 0.0, 1.0))
        drift = metrics.attribute_drift(fine, big, fine_normals=fine_n, coarse_normals=coarse_n, samples=1000)
        self.assertGreater(drift['bad_surface_pct'], 2.0)
        self.assertLess(drift['bad_surface_pct'], 6.0)

    def test_collapsed_coarse_normals_count_as_bad_surface(self):
        # Zero-length coarse normals must be counted as damaged rather than falling back to clean.
        quad = self._quad(100.0)
        fine_n = self._quad_normals((0.0, 0.0, 1.0))
        coarse_n = self._quad_normals((0.0, 0.0, 0.0))
        drift = metrics.attribute_drift(quad, quad, fine_normals=fine_n, coarse_normals=coarse_n, samples=200)
        self.assertEqual(drift['bad_surface_pct'], 100.0)


if __name__ == '__main__':
    unittest.main()
