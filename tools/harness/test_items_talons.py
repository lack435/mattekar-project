"""talons: the shaft frame and the collar and prong finding that rebuild a miscounted prong head."""
import unittest

import numpy as np

from tools.items import talons


def mace(prongs=((0, 0.10), (90, 0.13), (180, 0.10), (270, 0.10)), turn=None):
    """A point cloud of a mace one unit long: a round shaft to f 0.70, a round collar to 0.75, then prongs (angle,
    reach) spreading from the collar to the tips at f 1. turn rotates it to an arbitrary pose."""
    rng = np.random.default_rng(1)
    points = []
    for f in np.linspace(0, 0.75, 300):
        radius = 0.03 if f < 0.70 else 0.045
        a = np.linspace(0, 2 * np.pi, 60, endpoint=False) + rng.uniform(0, 0.1)
        points += [(radius * np.cos(t), radius * np.sin(t), -f) for t in a]
    for angle, reach in prongs:
        for f in np.linspace(0.75, 1.0, 120):
            spread = 0.045 + (reach - 0.045) * (f - 0.75) / 0.25
            a = np.radians(angle) + rng.uniform(-0.15, 0.15, 12)
            points += [(spread * np.cos(t), spread * np.sin(t), -f) for t in a]
    points = np.array(points)
    if turn is not None:
        points = points @ turn.T + np.array([0.3, -0.2, 0.5])
    return points


def rotation(x, y, z):
    cx, sx, cy, sy, cz, sz = np.cos(x), np.sin(x), np.cos(y), np.sin(y), np.cos(z), np.sin(z)
    return (np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]) @ np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
            @ np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]]))


class FrameTests(unittest.TestCase):
    def test_the_prong_head_is_f_one_in_any_pose(self):
        for turn in (None, rotation(0.4, 2.9, -1.1), rotation(np.pi, 0.2, 0.7)):
            points = mace(turn=turn)
            f, r, _ = talons.Frame(points).cylinder(points)
            tips = f > 0.97
            self.assertGreater(r[tips].mean(), 3 * r[f < 0.5].mean())
            self.assertAlmostEqual(float(f.min()), 0.0, places=6)
            self.assertAlmostEqual(float(f.max()), 1.0, places=6)

    def test_narrow_picks_a_small_prong_cap_beside_a_wider_head(self):
        # A spear: the mace's prongs as a small cap at the butt, a broad leaf head beyond the shaft's other end.
        rng = np.random.default_rng(2)
        leaf = [(0.2 * (1 - z / 0.1) * np.cos(t), 0.2 * (1 - z / 0.1) * np.sin(t), z)
                for z in np.linspace(0, 0.1, 40) for t in rng.uniform(0, 2 * np.pi, 40)]
        points = np.vstack([mace(), leaf]) @ rotation(0.4, 2.9, -1.1).T
        f, r, _ = talons.Frame(points).cylinder(points)
        self.assertGreater(r[f > 0.9].max(), 0.15)  # the wide end is the leaf (reach 0.2 of 1.1)
        cut = talons.find_cut(talons.Frame(points, narrow=True), points)
        f, r, _ = talons.Frame(points, ring=cut, narrow=True).cylinder(points)
        self.assertLess(r[f > 0.9].max(), 0.13)  # the narrow end is the prong cap (reach 0.13 of 1.1)
        self.assertTrue(1 - 0.30 / 1.1 <= cut <= 1 - 0.25 / 1.1 + 0.01, cut)  # its collar, f 0.70-0.75 of the mace

    def test_point_inverts_cylinder(self):
        frame = talons.Frame(mace(turn=rotation(0.3, 0.2, 0.1)))
        f, r, theta = np.array([0.2, 0.9]), np.array([0.03, 0.1]), np.array([10.0, 250.0])
        back = frame.cylinder(frame.point(f, r, theta))
        np.testing.assert_allclose(np.array(back), np.array([f, r, theta]), atol=1e-9)


class PlanningTests(unittest.TestCase):
    def test_cut_is_the_round_collar_under_the_prongs(self):
        points = mace()
        cut = talons.find_cut(talons.Frame(points), points)
        self.assertTrue(0.70 <= cut <= 0.75, cut)

    def test_best_prong_is_the_one_reaching_farthest(self):
        points = mace(turn=rotation(0.5, -0.3, 1.2))
        cut = talons.find_cut(talons.Frame(points), points)
        frame = talons.Frame(points, ring=cut)
        angle = talons.best_prong(frame, points, cut)
        f, r, theta = frame.cylinder(points)
        longest = theta[(f > 0.95)][np.argmax(r[f > 0.95])]
        self.assertLess(abs((angle - longest + 180) % 360 - 180), 10)


if __name__ == '__main__':
    unittest.main()
