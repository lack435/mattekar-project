import copy
import unittest

from ue.Tools.settlement_marker_mesh import split_footing, unreal_indices


class SettlementMarkerMeshTests(unittest.TestCase):
    def setUp(self):
        self.column = dict(vertices=[[0, 0, 0], [1, 0, 0], [0, 1, 0]],
                           triangles=[[0, 1, 2]], colors=[[.4, .4, .4, 0]] * 3,
                           uvs=[[0, .43]] * 3)
        self.figure = dict(vertices=[[0, 0, 916], [1, 0, 916], [0, 1, 916],
                                     [0, 0, 941], [1, 0, 941], [0, 1, 941]],
                           triangles=[[0, 1, 2], [3, 4, 5]],
                           colors=[[i / 10, 0, 0, 0] for i in range(6)],
                           uvs=[[0, i / 10] for i in range(6)], fixed_triangles=[0])

    def test_footing_stays_with_column_and_preserves_surface_channels(self):
        before = copy.deepcopy((self.column, self.figure))
        column, moving = split_footing(self.column, self.figure)
        self.assertEqual(len(column['triangles']) + len(moving['triangles']), 3)
        self.assertEqual(moving['vertices'], self.figure['vertices'][3:])
        self.assertEqual(column['vertices'][3:], self.figure['vertices'][:3])
        self.assertEqual(moving['colors'], self.figure['colors'][3:])
        self.assertEqual(moving['uvs'], self.figure['uvs'][3:])
        self.assertEqual(column['triangles'][-1], [3, 4, 5])
        self.assertEqual((self.column, self.figure), before)

    def test_invalid_groups_cannot_float_the_footing_or_remove_the_whole_figure(self):
        for fixed in ([], [0, 0], [-1], [2], [False], [0, 1]):
            with self.subTest(fixed=fixed):
                self.figure['fixed_triangles'] = fixed
                with self.assertRaises(ValueError):
                    split_footing(self.column, self.figure)

    def test_unreal_faces_point_outward_after_footing_split(self):
        before = copy.deepcopy((self.column, self.figure))
        fixed, moving = split_footing(self.column, self.figure)
        for mesh in (fixed, moving):
            indices = unreal_indices(mesh['triangles'])
            self.assertEqual(len(indices), 3 * len(mesh['triangles']))
            for start in range(0, len(indices), 3):
                a, b, c = [mesh['vertices'][i] for i in indices[start:start + 3]]
                # Unreal's reversed cross product must face +Z, like the authored cap.
                normal_z = (c[0] - a[0]) * (b[1] - a[1]) - (c[1] - a[1]) * (b[0] - a[0])
                self.assertGreater(normal_z, 0)
        self.assertEqual((self.column, self.figure), before)
