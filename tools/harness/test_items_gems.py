"""gems: a retail crystal becomes a clean faceted gem that points where the crystal points."""
import unittest

import numpy as np

from tools.items import gems


def bipyramid(top, bottom, radius, sides=6, girdle_tilt=0.0):
    """A retail-style crystal as a triangle soup: two tips and a ring of corners, the ring optionally uneven along
    the axis (as the Atlan sword's crystal is)."""
    top, bottom = np.array(top, float), np.array(bottom, float)
    axis = (top - bottom) / np.linalg.norm(top - bottom)
    first = np.cross(axis, [1.0, 0.0, 0.0] if abs(axis[0]) < 0.9 else [0.0, 1.0, 0.0])
    first /= np.linalg.norm(first)
    second = np.cross(axis, first)
    middle = (top + bottom) * 0.5
    ring = [middle + radius * (np.cos(a) * first + np.sin(a) * second) + axis * girdle_tilt * np.cos(a)
            for a in np.arange(sides) * 2 * np.pi / sides]
    triangles = []
    for j in range(sides):
        k = (j + 1) % sides
        triangles += [(top, ring[j], ring[k]), (bottom, ring[k], ring[j])]
    return np.array(triangles)


class GemTests(unittest.TestCase):
    def test_separate_crystals_are_split(self):
        soup = np.concatenate([bipyramid((0, 0, 1), (0, 0, 0), 0.2), bipyramid((2, 0, 1), (2, 0, 0), 0.2)])
        self.assertEqual(len(gems.crystals(soup)), 2)

    def test_a_crystal_sharing_its_surface_is_picked_out_by_index(self):
        # The Taulandoi's claw, collar and crystal share one surface: an open claw strip and a closed crystal.
        claw = np.array([[(0, 0, 0), (1, 0, 0), (1, 0, 1)], [(0, 0, 0), (1, 0, 1), (0, 0, 1)]], float)
        crystal = bipyramid((0.5, 0.5, 0.8), (0.5, 0.5, 0.6), 0.05)
        soup = np.concatenate([claw, crystal])
        groups = gems.crystal_groups(soup)
        closed = [group for group in groups if not gems.is_open(soup[group])]
        self.assertEqual(len(closed), 1)
        self.assertEqual(sorted(closed[0]), list(range(len(claw), len(soup))))
        self.assertTrue(all(np.array_equal(soup[group], piece) for group, piece in zip(groups, gems.crystals(soup))))

    def test_a_crystal_with_two_rings_keeps_its_prism(self):
        # The Taulandoi's crystal: square rings at a quarter and three quarters of its length, pointed ends.
        top, bottom = np.array([0.0, 0.0, 1.0]), np.array([0.0, 0.0, 0.0])
        rings = [[(np.cos(a) * 0.1, np.sin(a) * 0.1, z) for a in np.arange(4) * np.pi / 2] for z in (0.25, 0.75)]
        triangles = []
        for j in range(4):
            k = (j + 1) % 4
            triangles += [(top, rings[1][j], rings[1][k]), (rings[1][j], rings[0][j], rings[0][k]),
                          (rings[1][j], rings[0][k], rings[1][k]), (bottom, rings[0][k], rings[0][j])]
        vertices, _ = gems.build(np.array(triangles, float))
        heights = sorted(set(np.round(vertices[2:, 2], 6)))
        self.assertEqual(heights, [0.25, 0.75])

    def test_one_stray_corner_is_not_a_ring(self):
        self.assertIsNone(gems._prism_rings(np.array([0.5, 0.5, 0.5, 0.75]), 1.0))
        # A crystal drawn as two open halves repeats the stray corner on each face.
        self.assertIsNone(gems._prism_rings(np.array([0.5, 0.5, 0.5, 0.5, 0.75, 0.75]), 1.0))
        self.assertEqual(gems._prism_rings(np.array([0.25, 0.25, 0.25, 0.75, 0.75, 0.75]), 1.0), (0.75, 0.25))

    def test_an_uneven_single_girdle_stays_a_diamond(self):
        vertices, _ = gems.build(bipyramid((0, 0, 1), (0, 0, 0), 0.1, sides=6, girdle_tilt=0.08))
        heights = vertices[2:, 2]
        self.assertLess(np.ptp(heights), 0.1)

    def test_gem_tips_are_the_crystal_tips_even_with_an_uneven_girdle(self):
        top, bottom = (0.1, 0.0, 0.25), (0.1, 0.0, 0.13)
        vertices, _ = gems.build(bipyramid(top, bottom, 0.03, girdle_tilt=0.015))
        tips = sorted(map(tuple, np.round(vertices[:2], 9)))
        self.assertEqual(tips, sorted([tuple(map(float, bottom)), tuple(map(float, top))]))
        # The girdle ring is square to the tip-to-tip line.
        axis = np.subtract(top, bottom) / np.linalg.norm(np.subtract(top, bottom))
        ring = vertices[2:2 + gems.SIDES] - vertices[2:2 + gems.SIDES].mean(axis=0)
        self.assertLess(np.abs(ring @ axis).max(), 1e-9)

    def test_gem_is_about_the_crystal_size_and_closed(self):
        crystal = bipyramid((0, 0, 0.2), (0, 0, 0), 0.04)
        vertices, faces = gems.build(crystal)
        self.assertTrue(np.allclose(np.ptp(vertices, axis=0)[2], 0.2))
        self.assertLess(abs(np.ptp(vertices, axis=0)[0] - 0.08), 0.015)
        edges = np.sort(np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]]), axis=1)
        self.assertTrue((np.unique(edges, axis=0, return_counts=True)[1] == 2).all())

    def test_a_crystal_drawn_as_two_halves_is_one_gem_through_the_middle(self):
        # Retail draws an inlaid crystal as an open half on each face of the blade, a few centimetres apart.
        whole = bipyramid((0, 0, 0.09), (0, 0, 0), 0.03)
        front = whole + np.array([0.0, 0.004, 0.0])
        back = whole - np.array([0.0, 0.004, 0.0])
        halves = [front[np.all(front[:, :, 1] >= 0.004 - 1e-9, axis=1)], back[np.all(back[:, :, 1] <= -0.004 + 1e-9, axis=1)]]
        pieces = gems.crystals(np.concatenate(halves))
        self.assertEqual(len(pieces), 1)
        vertices, _ = gems.build(pieces[0])
        self.assertLess(np.abs(vertices[:2, 1]).max(), 1e-9)
        self.assertLess(abs(np.ptp(vertices[:, 2]) - 0.09), 1e-6)

    def test_separate_closed_crystals_close_together_stay_apart(self):
        # Two whole slender crystals side by side (a gap narrower than they are long) are two gems.
        soup = np.concatenate([bipyramid((0, 0, 0.01), (0, 0, 0), 0.0005), bipyramid((0.005, 0, 0.01), (0.005, 0, 0), 0.0005)])
        self.assertEqual(len(gems.crystals(soup)), 2)

    def test_two_inlaid_crystals_side_by_side_stay_two(self):
        # Two stones inlaid across a broad blade, each drawn as an open half on each face.
        def halves(x):
            whole = bipyramid((x, 0, 0.09), (x, 0, 0), 0.01)
            front, back = whole + np.array([0.0, 0.004, 0.0]), whole - np.array([0.0, 0.004, 0.0])
            return [front[np.all(front[:, :, 1] >= 0.004 - 1e-9, axis=1)], back[np.all(back[:, :, 1] <= -0.004 + 1e-9, axis=1)]]
        self.assertEqual(len(gems.crystals(np.concatenate(halves(0.0) + halves(0.03)))), 2)

    def test_same_face_halves_of_neighbouring_stones_do_not_pair(self):
        # Narrow stones closer together across the blade than each stone's front and back halves are apart.
        def halves(x):
            whole = bipyramid((x, 0, 0.03), (x, 0, 0), 0.0015)
            front, back = whole + np.array([0.0, 0.003, 0.0]), whole - np.array([0.0, 0.003, 0.0])
            return [front[np.all(front[:, :, 1] >= 0.003 - 1e-9, axis=1)], back[np.all(back[:, :, 1] <= -0.003 + 1e-9, axis=1)]]
        pieces = gems.crystals(np.concatenate(halves(0.0) + halves(0.004)))
        self.assertEqual(len(pieces), 2)
        for piece in pieces:
            self.assertLess(np.ptp(piece.reshape(-1, 3)[:, 0]), 0.0035)

    def test_halves_with_every_corner_on_the_rim_still_pair(self):
        # Two flat open quads facing out of opposite faces (no interior corners) are one crystal.
        quad = np.array([[(0, 0, 0), (0.01, 0, 0.03), (0, 0, 0.06)], [(0, 0, 0), (0, 0, 0.06), (-0.01, 0, 0.03)]])
        front = quad + np.array([0.0, 0.003, 0.0])
        back = quad[:, ::-1] - np.array([0.0, 0.003, 0.0])
        self.assertEqual(len(gems.crystals(np.concatenate([front, back]))), 1)

    def test_a_crystal_closed_by_another_surface_takes_its_base_and_nothing_further(self):
        # The Weeping gem: an open red crown closed by a base drawn in the haft's stone texture, with a talon leaning
        # on one of its edges and running well past the gem.
        whole = bipyramid((0, 0, 0.1), (0, 0, 0), 0.03)
        crown, base = whole[0::2], whole[1::2]
        girdle = crown[0][1:]
        talon = np.array([[girdle[0], girdle[1], (0.0, 0.2, 0.05)]])
        others = np.concatenate([talon, base])
        self.assertEqual(gems.closing_triangles(crown, others).tolist(), list(range(1, len(others))))
        vertices, faces = gems.faceted(np.concatenate([crown, base]))
        self.assertEqual(len(vertices), 8)
        edges = np.sort(np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]]), axis=1)
        self.assertTrue((np.unique(edges, axis=0, return_counts=True)[1] == 2).all())

    def test_growth_stops_once_the_crystal_closes(self):
        # Retail leaves a slit (one base triangle missing); the haft meets the gem at that slit and stays out.
        whole = bipyramid((0, 0, 0.1), (0, 0, 0), 0.03, sides=12)
        crown, base = whole[0::2], whole[1::2]
        tip, corner = base[0][0], base[0][1]
        haft = np.array([[corner, tip, (0.0, 0.01, -0.005)]])
        others = np.concatenate([haft, base[1:]])
        self.assertEqual(gems.closing_triangles(crown, others).tolist(), list(range(1, len(others))))

    def test_a_base_drawn_in_more_than_one_ring_belongs_to_the_gem(self):
        # The Weeping Wand: past the closing ring, more dark faces sit inside the gem, joined to the ring; the haft
        # leaning on the ring runs out of the gem's bounds and stays the item's, and so does a gold talon face inside
        # the bounds (another surface).
        whole = bipyramid((0, 0, 0.1), (0, 0, 0), 0.03)
        crown, base = whole[0::2], whole[1::2]
        a, b = base[0][0], base[0][1]  # an edge inside the base (its tip to the girdle), not on the crown's rim
        inner = np.array([[a, b, (0.0, 0.0, 0.02)], [b, (0.0, 0.0, 0.02), (0.005, 0.0, 0.03)]])
        haft = np.array([[a, b, (0.0, 0.0, -0.2)]])
        talon = np.array([[a, b, (0.01, 0.01, 0.02)]])
        others = np.concatenate([base, inner, haft, talon])
        stone, gold = 1, 2
        surfaces = [stone] * (len(base) + len(inner) + len(haft)) + [gold]
        closing = gems.closing_triangles(crown, others)
        self.assertEqual(closing.tolist(), list(range(len(base))))
        self.assertEqual(gems.enclosed_triangles(crown, others, closing, surfaces).tolist(), [len(base), len(base) + 1])
        self.assertEqual(len(gems.enclosed_triangles(crown, others, closing[:0], surfaces)), 0)

    def test_only_an_open_crystal_that_closes_takes_other_faces(self):
        whole = bipyramid((0, 0, 0.1), (0, 0, 0), 0.03)
        crown, base = whole[0::2], whole[1::2]
        # Closed already (the Atlan crystals): nothing to add.
        self.assertEqual(len(gems.closing_triangles(whole, base + 0.001)), 0)
        # Half a base leaves it open: the built gem stays.
        self.assertEqual(len(gems.closing_triangles(crown, base[:3])), 0)

    def test_a_scaled_gem_shrinks_in_place(self):
        vertices, _ = gems.build(bipyramid((0.1, 0, 0.3), (0.1, 0, 0.1), 0.04))
        smaller = gems.scaled(vertices, 0.8)
        centre = lambda v: (v.min(axis=0) + v.max(axis=0)) * 0.5
        self.assertTrue(np.allclose(centre(smaller), centre(vertices)))
        self.assertTrue(np.allclose(np.ptp(smaller, axis=0), 0.8 * np.ptp(vertices, axis=0)))

    def test_clearance_is_the_gap_to_the_nearest_point(self):
        vertices, _ = gems.build(bipyramid((0, 0, 0.2), (0, 0, 0), 0.04))
        # A point 7 mm off the girdle's widest corner, and one far away.
        widest = vertices[np.argmax(vertices[:, 0])]
        points = np.array([widest + (0.007, 0.0, 0.0), (1.0, 1.0, 1.0)])
        self.assertAlmostEqual(gems.clearance(points, vertices), 0.007, delta=1e-4)
        self.assertEqual(gems.clearance(np.array([(0.0, 0.0, 0.1)]), vertices), 0.0)
        # Nothing near the gem to measure is unknown, not contact.
        self.assertIsNone(gems.clearance(np.zeros((0, 3)), vertices))

    def test_inside(self):
        vertices, _ = gems.build(bipyramid((0, 0, 0.2), (0, 0, 0), 0.04))
        points = np.array([(0, 0, 0.1), (0, 0, 0.3), (0.2, 0, 0.1)])
        self.assertEqual(gems.inside(points, vertices).tolist(), [True, False, False])


if __name__ == '__main__':
    unittest.main()
