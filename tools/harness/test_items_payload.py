"""Remastered item payload mapping (tools/items/payload_coords.py): the Blender-to-UE space the runtime's
canonical Setup meshes use, welding, winding, UV orientation and the two-LOD document."""
import unittest

from tools.items import payload_coords


class ItemPayloadCoordsTest(unittest.TestCase):
    def test_position_matches_runtime_mesh_space(self):
        # AC (x, y, z) metres -> UE (100 x, -100 y, 100 z), as datpipe bakes the Classic meshes.
        self.assertEqual(payload_coords.ue_position((0.1, 0.2, 0.3)), (10.0, -20.0, 30.0))
        self.assertEqual(payload_coords.ue_normal((0.0, 1.0, 0.0)), (0.0, -1.0, 0.0))

    def test_front_faces_match_runtime_corner_order(self):
        # A Blender front face (counter-clockwise about +Z). The runtime's front-face normal for corners
        # (a, b, c) is cross(c - a, b - a) (datpipe Exporter.RuntimeCornerOrder), so it must agree with the
        # stored +Z normal after the Y reflection.
        triangle = [((0, 0, 0), (0, 0, 1), (0, 0)), ((1, 0, 0), (0, 0, 1), (1, 0)), ((0, 1, 0), (0, 0, 1), (0, 1))]
        payload = payload_coords.build_lod([triangle])
        a, b, c = (payload['vertices'][i][:3] for i in payload['indices'])
        ca = [c[k] - a[k] for k in range(3)]
        ba = [b[k] - a[k] for k in range(3)]
        front_z = ca[0] * ba[1] - ca[1] * ba[0]
        self.assertGreater(front_z, 0)
        self.assertTrue(all(v[5] == 1.0 for v in payload['vertices']))

    def test_uv_is_inverted_and_shared_corners_weld(self):
        quad = [
            [((0, 0, 0), (0, 0, 1), (0.0, 0.25)), ((1, 0, 0), (0, 0, 1), (1.0, 0.25)), ((1, 1, 0), (0, 0, 1), (1.0, 1.0))],
            [((0, 0, 0), (0, 0, 1), (0.0, 0.25)), ((1, 1, 0), (0, 0, 1), (1.0, 1.0)), ((0, 1, 0), (0, 0, 1), (0.0, 1.0))],
        ]
        payload = payload_coords.build_lod(quad)
        self.assertEqual(len(payload['vertices']), 4)
        self.assertEqual(len(payload['indices']), 6)
        self.assertIn([0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.75], payload['vertices'])

    def test_split_normals_stay_separate_vertices(self):
        hard_edge = [
            [((0, 0, 0), (0, 0, 1), (0, 0)), ((1, 0, 0), (0, 0, 1), (1, 0)), ((0, 1, 0), (0, 0, 1), (0, 1))],
            [((0, 0, 0), (1, 0, 0), (0, 0)), ((0, 1, 0), (1, 0, 0), (0, 1)), ((0, 0, 1), (1, 0, 0), (1, 1))],
        ]
        self.assertEqual(len(payload_coords.build_lod(hard_edge)['vertices']), 6)

    def test_payload_lists_detail_then_budget_lod(self):
        triangle = [((0, 0, 0), (0, 0, 1), (0, 0)), ((1, 0, 0), (0, 0, 1), (1, 0)), ((0, 1, 0), (0, 0, 1), (0, 1))]
        quad = [triangle, [((1, 0, 0), (0, 0, 1), (1, 0)), ((1, 1, 0), (0, 0, 1), (1, 1)), ((0, 1, 0), (0, 0, 1), (0, 1))]]
        payload = payload_coords.build_payload(quad, [triangle])
        self.assertEqual(payload['format'], 'mattekar-authored-item-2')
        self.assertEqual(sorted(payload), ['format', 'lods'])
        self.assertEqual([len(lod['indices']) // 3 for lod in payload['lods']], [2, 1])
        self.assertTrue(all(sorted(lod) == ['indices', 'vertices'] for lod in payload['lods']))

    def test_surfaces_make_item_4(self):
        # Every triangle names the retail surface it stands in for, listed per surface in the mesh's own triangle
        # order, so the game picks each part's material and palette range from its own surface.
        a = [((0, 0, 0), (0, 0, 1), (0, 0)), ((1, 0, 0), (0, 0, 1), (1, 0)), ((0, 1, 0), (0, 0, 1), (0, 1))]
        b = [((2, 0, 0), (0, 0, 1), (0, 0)), ((3, 0, 0), (0, 0, 1), (1, 0)), ((2, 1, 0), (0, 0, 1), (0, 1))]
        c = [((4, 0, 0), (0, 0, 1), (0, 0)), ((5, 0, 0), (0, 0, 1), (1, 0)), ((4, 1, 0), (0, 0, 1), (0, 1))]
        payload = payload_coords.build_payload([a, b, c], [a], [0x0800050A, 0x080001C2, 0x0800050A], [0x080001C2])
        self.assertEqual(payload['format'], 'mattekar-authored-item-4')
        detail, budget = payload['lods']
        self.assertEqual(sorted(detail), ['indices', 'surfaces', 'vertices'])
        self.assertEqual(detail['surfaces'], [{'surface': '0x080001C2', 'triangles': [1]},
                                              {'surface': '0x0800050A', 'triangles': [0, 2]}])
        self.assertEqual(budget['surfaces'], [{'surface': '0x080001C2', 'triangles': [0]}])

    def test_an_untagged_triangle_is_refused(self):
        triangle = [((0, 0, 0), (0, 0, 1), (0, 0)), ((1, 0, 0), (0, 0, 1), (1, 0)), ((0, 1, 0), (0, 0, 1), (0, 1))]
        with self.assertRaises(ValueError):
            payload_coords.build_payload([triangle], [triangle], [0], [0x0800050A])

    def test_retag_keeps_the_mesh_and_adds_surfaces(self):
        lod = {'vertices': [[0, 0, 0, 0, 0, 1, 0, 0]] * 3, 'indices': [0, 1, 2, 0, 2, 1],
               'gems': [{'surface': '0x0800050A', 'triangles': [1]}]}
        document = {'format': 'mattekar-authored-item-3', 'lods': [lod, dict(lod, gems=[])]}
        retagged = payload_coords.with_surfaces(document, [[0x080001C2, 0x0800050A], [0x080001C2, 0x080001C2]])
        self.assertEqual(retagged['format'], 'mattekar-authored-item-4')
        self.assertEqual(retagged['lods'][0]['indices'], lod['indices'])
        self.assertNotIn('gems', retagged['lods'][0])
        self.assertEqual(retagged['lods'][1]['surfaces'], [{'surface': '0x080001C2', 'triangles': [0, 1]}])
        with self.assertRaises(ValueError):
            payload_coords.with_surfaces(retagged, [[1, 1], [1, 1]])


if __name__ == '__main__':
    unittest.main()
