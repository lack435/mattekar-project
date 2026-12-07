"""blade_rebuild: a Meshy-style beaded, bowed blade or axe head is measured and rebuilt clean, with its point and
corners."""
import unittest

import numpy as np

from tools.items import blade_rebuild

LENGTH, WIDTH, THICKNESS = 0.8, 0.04, 0.008
SHOULDER = 0.1 * LENGTH


def half_width(z):
    """The clean outline: a straight point that turns sharply into parallel edges at the shoulder."""
    return WIDTH * np.minimum(1.0, z / SHOULDER)


def blunt_half_width(z):
    """A blade cut square at its end, like a cleaver's."""
    return np.full_like(z, WIDTH)


def _box(lo, hi):
    corners = np.array([[x, y, z] for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])])
    quads = ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3))
    return np.array([corners[[a, b, c]] for a, b, c, d in quads] + [corners[[a, c, d]] for a, b, c, d in quads])


def sword(defects=True, guard=True, spine=False, outline=half_width, langet=False, wave=0.0, flame=0.0):
    """A triangle soup in item coordinates (long axis y, thickness z, grip at the origin) like a fitted Meshy
    sword: beads along one edge, a sawtooth along the other and a bow through the faces when `defects`; a
    crossguard and grip when `guard`; a thick spine on one edge (single-edged) when `spine`; a langet hanging
    from the guard over both faces when `langet`; a long smooth wave of that amplitude along the right edge (Meshy's
    wobble) when `wave`; sharp-crested waves of that amplitude carrying both edges (a flame blade) when `flame`."""
    z = np.linspace(0.0, LENGTH, 320)[1:]
    right, left = outline(z), -outline(z)
    ramp = np.clip((z - 0.2 * LENGTH) / 0.05, 0.0, 1.0)
    right = right + wave * np.sin(2 * np.pi * z / (0.15 * LENGTH)) * ramp
    zigzag = flame * (4 * np.abs((z / (0.15 * LENGTH)) % 1.0 - 0.5) - 1) * ramp
    right, left = right + zigzag, left + zigzag
    bow = np.zeros_like(z)
    if defects:
        beads = sum(0.0015 * np.exp(-0.5 * ((z - c) / 0.002) ** 2) for c in np.arange(0.02, LENGTH + 0.01, 0.01))
        right = right + beads
        saw = 0.002 * ((z / 0.04) % 1.0)
        left = left - saw
        bow = 0.003 * np.sin(np.pi * 3 * z / LENGTH)
    fractions = np.linspace(-1.0, 1.0, 9)
    section = 1.0 - 0.9 * np.abs(fractions)
    if spine:
        section = np.where(fractions > 0, np.maximum(section, 0.8), section)
    rings = []
    for height, lo, hi, offset in zip(z, left, right, bow):
        xs = lo + (hi - lo) * (fractions + 1) * 0.5
        front = [(x, offset + 0.5 * THICKNESS * s, height) for x, s in zip(xs, section)]
        back = [(x, offset - 0.5 * THICKNESS * s, height) for x, s in zip(xs, section)][::-1]
        rings.append(front + back)
    rings = np.array(rings)
    n = rings.shape[1]
    triangles = []
    for a, b in zip(rings, rings[1:]):
        for j in range(n):
            k = (j + 1) % n
            triangles += [(a[j], b[k], a[k]), (a[j], b[j], b[k])]
    # A point closes at z = 0; a square end is capped flat at its first ring.
    end = np.array([0.0, 0.0, z[0] if outline(np.zeros(1))[0] > 0 else 0.0])
    triangles += [(end, rings[0][(j + 1) % n], rings[0][j]) for j in range(n)]
    soup = [np.array(triangles)]
    if langet:
        soup.append(_box((-0.008, -0.01, LENGTH - 0.03), (0.008, 0.01, LENGTH)))
    if guard:
        soup.append(_box((-3 * WIDTH, -0.015, LENGTH), (3 * WIDTH, 0.015, LENGTH + 0.03)))
        soup.append(_box((-0.015, -0.015, LENGTH + 0.03), (0.015, 0.015, LENGTH + 0.2)))
    blade = np.concatenate(soup)
    # Into item coordinates: the tip far down -y, the grip at the origin, the blade's thickness along z.
    return np.stack([blade[..., 0], blade[..., 2] - (LENGTH + 0.1), blade[..., 1]], axis=-1)


# An axe head 0.18 m deep on a haft 0.6 m long: the edge 0.2 m out from the haft, the head's span along the haft
# from its bottom horn to its top horn, and a socket around the haft where the head joins it.
EDGE_X, CUT_X, SOCKET = 0.2, 0.025, (-0.5, -0.38)
BOTTOM, TOP = -0.56, -0.25


def head_left(y):
    """The head's inner outline: its bottom contour rising from the bottom horn to the socket, the socket, then its
    top contour running out to the top horn."""
    bottom = EDGE_X - (EDGE_X - 0.02) * (y - BOTTOM) / (SOCKET[0] - BOTTOM)
    top = 0.02 + (EDGE_X - 0.02) * (y - SOCKET[1]) / (TOP - SOCKET[1])
    return np.where(y < SOCKET[0], bottom, np.where(y > SOCKET[1], top, 0.02))


def axe(beads=True, head=True):
    """A triangle soup in item coordinates (haft along y with the grip at the origin, the head toward +x, its
    thickness along z) like a fitted Meshy axe: a wedge head 12 mm thick at the socket, 4 mm at its blunt edge,
    with beads along the edge and a bow through its faces when `beads`; a haft and a socket around it; no head at
    all when not `head`."""
    soup = [_box((-0.015, -0.6, -0.015), (0.015, 0.0, 0.015))]
    if head:
        soup.append(_box((-CUT_X, SOCKET[0], -0.015), (CUT_X, SOCKET[1], 0.015)))
        y = np.linspace(BOTTOM, TOP, 400)[1:-1]
        lo, hi = head_left(y), np.full_like(y, EDGE_X)
        bow = np.zeros_like(y)
        if beads:
            hi = hi + sum(0.0015 * np.exp(-0.5 * ((y - c) / 0.002) ** 2) for c in np.arange(BOTTOM + 0.01, TOP, 0.01))
            bow = 0.002 * np.sin(np.pi * 3 * (y - BOTTOM) / (TOP - BOTTOM))
        fractions = np.linspace(-1.0, 1.0, 9)
        rings = []
        for height, a, b, offset in zip(y, lo, hi, bow):
            xs = a + (b - a) * (fractions + 1) * 0.5
            half = 0.5 * (0.012 - 0.008 * (xs - 0.02) / (EDGE_X - 0.02))
            rings.append([(x, offset + h, height) for x, h in zip(xs, half)] +
                         [(x, offset - h, height) for x, h in zip(xs, half)][::-1])
        rings = np.array(rings)
        n = rings.shape[1]
        triangles = []
        for a, b in zip(rings, rings[1:]):
            for j in range(n):
                k = (j + 1) % n
                triangles += [(a[j], b[k], a[k]), (a[j], b[j], b[k])]
        for ring, end, flip in ((rings[0], (EDGE_X, 0.0, BOTTOM), False), (rings[-1], (EDGE_X, 0.0, TOP), True)):
            end = np.array(end)
            triangles += [(end, ring[j], ring[(j + 1) % n]) if flip else (end, ring[(j + 1) % n], ring[j])
                          for j in range(n)]
        # Into item coordinates: the head's local (x, thickness, along the haft) to (x, along the haft, thickness).
        plate = np.array(triangles)
        soup.append(np.stack([plate[..., 0], plate[..., 2], plate[..., 1]], axis=-1))
    return np.concatenate(soup)


def local(triangles):
    return triangles @ blade_rebuild.blade_frame(triangles).T


class BladeRebuildTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.triangles = local(sword())
        cls.blade = blade_rebuild.plan(cls.triangles)

    def test_frame_puts_the_tip_lowest_and_the_blade_along_z(self):
        tip = self.triangles.reshape(-1, 3)[np.argmin(self.triangles[..., 2])]
        self.assertLess(abs(tip[0]), 0.001)
        self.assertAlmostEqual(np.ptp(self.triangles[..., 2]), LENGTH + 0.2, places=3)

    def test_cut_lands_just_below_the_guard(self):
        self.assertLess(abs(self.blade['cut'] - (self.blade['tip'] + LENGTH)), 0.01 * LENGTH)

    def test_beads_and_sawtooth_go_but_the_shoulder_stays_sharp(self):
        blade, tip = self.blade, self.blade['tip']
        z = blade['z'] - tip
        body = (z > 0.03 * LENGTH) & (z < 0.95 * LENGTH)
        for raw in (blade['raw_left'], blade['raw_right']):
            self.assertGreater(np.ptp((np.abs(raw) - half_width(z))[body]), 0.0012)
        for heights, x in (blade['left'], blade['right']):
            heights = heights - tip
            inside = (heights > 0.03 * LENGTH) & (heights < 0.95 * LENGTH)
            # Dense beads may move the whole edge out a little; what matters is that it is a clean line.
            error = (np.abs(x) - half_width(heights))[inside]
            offset = np.median(error)
            self.assertLess(np.abs(error - offset).max(), 0.0013)
            # Smoothing across the shoulder would round it by about 3 mm.
            self.assertLess(abs(abs(np.interp(SHOULDER, heights, x)) - WIDTH - offset), 0.001)

    def test_a_larger_corner_angle_smooths_the_shoulder(self):
        blade = blade_rebuild.plan(self.triangles, np.radians(40))
        heights, x = blade['left']
        self.assertGreater(abs(abs(np.interp(SHOULDER, heights - blade['tip'], x)) - WIDTH), 0.001)

    def test_rebuilt_blade_is_closed_flat_and_keeps_its_point(self):
        vertices, faces = blade_rebuild.build(self.blade, 3600)
        edges = np.sort(np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]]), axis=1)
        _, counts = np.unique(edges, axis=0, return_counts=True)
        self.assertTrue((counts == 2).all())
        self.assertLessEqual(len(faces), 1.1 * 3600)
        self.assertGreater(len(faces), 0.7 * 3600)
        apex = vertices[np.argmin(vertices[:, 2])]
        self.assertAlmostEqual(apex[2], self.blade['tip'], places=9)
        self.assertAlmostEqual(apex[0], self.blade['tip_x'], places=9)
        # The bow is gone: every row is symmetric about one flat mid-plane at the measured thickness.
        rows = {}
        for x, y, z in vertices:
            rows.setdefault(round(z, 9), []).append(y)
        mids = [0.5 * (max(ys) + min(ys)) for ys in rows.values()]
        self.assertLess(np.ptp(mids), 1e-9)
        self.assertLess(abs(np.median(self.blade['depth']) - 0.5 * THICKNESS), 0.15 * 0.5 * THICKNESS)

    def test_a_blade_cut_square_keeps_its_end(self):
        blade = blade_rebuild.plan(local(sword(defects=False, outline=blunt_half_width)))
        self.assertTrue(blade['blunt'])
        self.assertFalse(self.blade['blunt'])
        vertices, faces = blade_rebuild.build(blade, 3600)
        end = vertices[np.abs(vertices[:, 2] - blade['tip']) < 1e-9]
        self.assertGreater(np.ptp(end[:, 0]), 1.8 * WIDTH)
        self.assertGreater(np.ptp(end[:, 1]), 0.8 * THICKNESS)
        edges = np.sort(np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]]), axis=1)
        self.assertTrue((np.unique(edges, axis=0, return_counts=True)[1] == 2).all())

    def test_only_the_blade_is_removed_from_the_hilt(self):
        tip, cut = self.blade['tip'], self.blade['cut']
        points = np.array([(0.0, 0.0, tip + 0.5 * LENGTH),           # mid blade
                           (WIDTH + 0.001, 0.0, tip + 0.5 * LENGTH),  # a bead
                           (2.5 * WIDTH, 0.0, cut - 0.001),            # a quillon tip hanging below the cut
                           (0.0, 0.0, cut + 0.05)])                    # the grip
        self.assertEqual(blade_rebuild.in_blade(points, self.blade).tolist(), [True, True, False, False])

    def test_double_edged_is_symmetric_and_a_spine_is_not(self):
        self.assertTrue(self.blade['symmetric'])
        single = blade_rebuild.plan(local(sword(defects=False, spine=True)))
        self.assertFalse(single['symmetric'])
        # Both cutting edges close to a thin edge; a spine keeps its thickness instead of a knife edge.
        ends = single['profiles'][len(single['z']) // 2][[0, -1]]
        self.assertAlmostEqual(min(ends), blade_rebuild.EDGE)
        self.assertGreater(max(ends), 0.5)

    def test_a_langet_stays_and_the_blade_beside_it_is_replaced(self):
        blade = blade_rebuild.plan(local(sword(defects=False, langet=True)))
        tip = blade['tip']
        self.assertLess(abs(blade['cut'] - (tip + LENGTH - 0.03)), 0.01 * LENGTH)
        self.assertLess(abs(blade['top'] - (tip + LENGTH)), 0.01 * LENGTH)
        centre = blade['centre_y']
        beside = (0.03, centre + 0.001, tip + LENGTH - 0.015)   # Meshy's blade face beside the langet
        on_top = (0.0, centre + 0.01, tip + LENGTH - 0.015)     # the langet's own face
        self.assertEqual(blade_rebuild.in_blade(np.array([beside, on_top]), blade).tolist(), [True, False])
        vertices, _ = blade_rebuild.build(blade, 3600)
        self.assertGreater(vertices[:, 2].max(), blade['top'])

    def test_wobble_goes_but_a_flame_wave_stays(self):
        def ripple(blade, side):
            heights, x = blade[side]
            body = (heights - blade['tip'] > 0.3 * LENGTH) & (heights - blade['tip'] < 0.9 * LENGTH)
            return np.ptp(x[body])
        wobbly = blade_rebuild.plan(local(sword(defects=False, wave=0.0015)))
        self.assertLess(max(ripple(wobbly, 'left'), ripple(wobbly, 'right')), 0.0015)
        flame = blade_rebuild.plan(local(sword(defects=False, flame=0.006)))
        self.assertGreater(min(ripple(flame, 'left'), ripple(flame, 'right')), 1.5 * 0.006)

    def test_a_double_edged_blade_comes_out_symmetric(self):
        blade = blade_rebuild.plan(local(sword(defects=False, wave=0.0015)))
        self.assertTrue(blade['symmetric'])
        heights = np.linspace(blade['tip'] + 0.2 * LENGTH, blade['cut'], 50)
        left, right = np.interp(heights, *blade['left']), np.interp(heights, *blade['right'])
        centre = 0.5 * (left + right)
        # Straight, though the measured frame may tilt it slightly.
        self.assertLess(np.abs(centre - np.polyval(np.polyfit(heights, centre, 1), heights)).max(), 0.0002)

    def test_a_fuller_along_part_of_the_blade_gets_columns(self):
        profiles = np.tile(1.0 - 0.9 * np.abs(blade_rebuild.FRACTIONS), (300, 1))
        groove = np.abs(blade_rebuild.FRACTIONS - 0.5) < 0.12
        profiles[150:, groove] -= 0.4
        fractions = blade_rebuild._pick_fractions(profiles, 7)
        self.assertTrue(np.any(np.abs(fractions - 0.5) < 0.15))

    def test_a_blade_without_a_hilt_is_refused(self):
        with self.assertRaises(blade_rebuild.BladeRebuildError):
            blade_rebuild.plan(local(sword(guard=False)))


class AxeRebuildTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.frame = blade_rebuild.axe_frame(axe())
        cls.triangles = axe() @ cls.frame.T
        cls.blade = blade_rebuild.plan_axe(cls.triangles)

    def test_frame_runs_along_the_haft_with_the_head_toward_x(self):
        self.assertGreater(self.frame[2] @ np.array([0.0, 1.0, 0.0]), 0.999)
        self.assertGreater(self.frame[0] @ np.array([1.0, 0.0, 0.0]), 0.999)

    def test_cut_lands_at_the_socket_and_the_head_spans_horn_to_horn(self):
        self.assertLess(abs(self.blade['cut'] - CUT_X), 0.005)
        self.assertLess(abs(self.blade['tip'] - BOTTOM), 0.005)
        self.assertLess(abs(self.blade['end'] - TOP), 0.005)
        self.assertFalse(self.blade['blunt'] or self.blade['top_blunt'])

    def test_edge_beads_go(self):
        heights, x = self.blade['right']
        inside = (heights > BOTTOM + 0.03) & (heights < TOP - 0.03)
        # A straight edge, though the measured frame may tilt it slightly.
        def wobble(z, x):
            return np.abs(x - np.polyval(np.polyfit(z, x, 1), z)).max()
        raw = (self.blade['z'] > BOTTOM + 0.03) & (self.blade['z'] < TOP - 0.03)
        self.assertGreater(wobble(self.blade['z'][raw], self.blade['raw_right'][raw]), 0.0005)
        self.assertLess(wobble(heights[inside], x[inside]), 0.0002)

    def test_the_head_runs_into_the_socket_and_follows_its_contours(self):
        heights, x = self.blade['left']
        socket = (heights > SOCKET[0] + 0.01) & (heights < SOCKET[1] - 0.01)
        self.assertTrue((x[socket] < self.blade['cut']).all())
        contour = (heights > SOCKET[1] + 0.02) & (heights < TOP - 0.02)
        self.assertLess(np.abs(x[contour] - head_left(heights[contour])).max(), 0.003)

    def test_rebuilt_head_is_closed_flat_and_closes_to_a_thin_edge(self):
        vertices, faces = blade_rebuild.build(self.blade, 3600)
        edges = np.sort(np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]]), axis=1)
        self.assertTrue((np.unique(edges, axis=0, return_counts=True)[1] == 2).all())
        self.assertAlmostEqual(vertices[:, 2].min(), self.blade['tip'], places=9)
        self.assertAlmostEqual(vertices[:, 2].max(), self.blade['end'], places=9)
        # The bow is gone, the head keeps its taper and Meshy's blunt 4 mm edge closes to a cutting edge.
        rows = {}
        for x, y, z in vertices:
            rows.setdefault(round(z, 9), []).append((x, y))
        middle = [np.array(r) for z, r in rows.items() if SOCKET[0] < z < SOCKET[1]]
        self.assertLess(np.ptp([0.5 * (r[:, 1].max() + r[:, 1].min()) for r in middle]), 1e-9)
        for row in middle:
            near = row[np.argsort(row[:, 0])]
            self.assertGreater(np.ptp(near[:4, 1]), 0.008)
            self.assertLess(np.ptp(near[-2:, 1]), 0.002)

    def test_rows_line_up_where_the_outline_moves(self):
        # Where the head's inner outline moves between rows (its contours leaving the socket), columns well inside
        # both rows keep their place, so the faces between them do not shear into a line across the head; and
        # no two rows sit a hair apart.
        for budget, columns in ((3600, 15), (900, 7)):
            vertices, _ = blade_rebuild.build(self.blade, budget)
            rows = vertices[:-2].reshape(-1, 2 * columns, 3)[:, :columns]
            self.assertGreater(np.diff(rows[:, 0, 2]).min(), 0.0009 * self.blade['length'])
            # Every outline corner keeps its row.
            for corner in self.blade['corners']:
                self.assertLess(np.abs(rows[:, 0, 2] - corner).min(), 1e-9)
            moved = 0
            for a, b in zip(rows, rows[1:]):
                inside = (a[:, 0] > max(a[0, 0], b[0, 0]) + 0.01) & (a[:, 0] < EDGE_X - 0.01)
                moved += abs(a[0, 0] - b[0, 0]) > 0.001
                self.assertLess(np.abs(a[inside, 0] - b[inside, 0]).max(initial=0.0), 0.0005)
            self.assertGreater(moved, 0)

    def test_only_the_head_is_taken_from_the_haft_and_socket(self):
        points = np.array([(0.1, -0.44, 0.0),                   # mid head
                           (EDGE_X + 0.001, -0.44, 0.0),        # a bead
                           (0.0, -0.44, 0.012),                 # the socket around the haft
                           (0.012, -0.2, 0.0)])                 # the haft above the head
        self.assertEqual(blade_rebuild.in_blade(points @ self.frame.T, self.blade).tolist(), [True, True, False, False])

    def test_a_bare_haft_is_refused(self):
        triangles = axe(head=False)
        with self.assertRaises(blade_rebuild.BladeRebuildError):
            blade_rebuild.plan_axe(triangles @ blade_rebuild.axe_frame(triangles).T)


if __name__ == '__main__':
    unittest.main()
