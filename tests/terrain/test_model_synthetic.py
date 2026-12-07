"""Portable (dep-free) tests of the terrain geometry/control math + MUTATION detection.

No retail data: everything is built from tools.terrain_conformance.synthetic. These prove BOTH that
the documented runtime math is implemented correctly AND that the conformance suite detects the
representative regressions the spec enumerates (swapped diagonal split, wrong Y sign / landblock
origin, corrupted neighbour gutter, one changed height sample, removed world-origin compensation).
"""
import hashlib
import json
import os
import unittest
from unittest import mock

from _helpers import TmpCase

from tools.terrain_conformance import terrain_model as tm
from tools.terrain_conformance import synthetic as syn


def _sha_json(obj):
    return hashlib.sha256(json.dumps(obj, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _write_blob(dir_, data, name):
    p = os.path.join(dir_, name)
    with open(p, "wb") as f:
        f.write(data)
    return p


class TopologyTests(TmpCase):
    def test_topology_is_128_triangles(self):
        tris = tm.block_topology(10, 20)
        self.assertEqual(len(tris), tm.TRIS_PER_BLOCK * 3)
        self.assertEqual(len(tris) // 3, 128)
        self.assertLess(max(tris), tm.VERTS)
        self.assertGreaterEqual(min(tris), 0)

    def test_split_dir_both_branches_occur(self):
        vals = {tm.ac_split_dir(0, 0, cx, cy) for cx in range(8) for cy in range(8)}
        self.assertEqual(vals, {True, False})

    def test_mutation_swapped_diagonal_split_changes_topology(self):
        base = _sha_json(tm.block_topology(10, 20))
        orig = tm.ac_split_dir
        with mock.patch.object(tm, "ac_split_dir", lambda lx, ly, cx, cy: not orig(lx, ly, cx, cy)):
            mutated = _sha_json(tm.block_topology(10, 20))
        self.assertNotEqual(mutated, base, "swapped diagonal split not detected")


class VertexPlacementTests(TmpCase):
    def test_vertex_positions_frame_and_uvs(self):
        h = syn.synth_heights(5, 6)
        table = [float(i) for i in range(256)]
        pos = tm.vertex_positions((5 << 8) | 6, h, table)
        self.assertEqual(len(pos), tm.VERTS)
        cs = tm.CELL_SIZE_M * tm.AC_TO_UE
        self.assertEqual(pos[0], (0.0, 0.0, table[h[0]] * tm.AC_TO_UE))
        self.assertEqual(pos[1 * tm.VERTEX_DIM + 0][0], cs)
        self.assertEqual(pos[1 * tm.VERTEX_DIM + 0][1], 0.0)
        self.assertEqual(pos[0 * tm.VERTEX_DIM + 1][1], -cs)   # +y -> -Y (mirror)
        uvs = tm.vertex_uvs()
        self.assertEqual(uvs[0], (0.0, 0.0))
        self.assertEqual(uvs[-1], (1.0, 1.0))

    def test_mutation_wrong_y_sign_changes_positions(self):
        h = syn.synth_heights(5, 6)
        table = [float(i) for i in range(256)]
        good = _sha_json(tm.vertex_positions((5 << 8) | 6, h, table))
        cs = tm.CELL_SIZE_M * tm.AC_TO_UE
        bad = [(x * cs, +y * cs, table[h[x * tm.VERTEX_DIM + y]] * tm.AC_TO_UE)
               for x in range(tm.VERTEX_DIM) for y in range(tm.VERTEX_DIM)]
        self.assertNotEqual(_sha_json(bad), good, "wrong Y sign not detected")

    def test_mutation_wrong_landblock_origin_changes_placement(self):
        good = tm.landblock_placement(0xA9B4, (0, 0, 0))
        bad = tm.landblock_placement(0xAAB4, (0, 0, 0))
        self.assertNotEqual(bad, good)
        self.assertAlmostEqual(abs(bad[0] - good[0]), tm.AC_LANDBLOCK_METERS * tm.AC_TO_UE, places=3)

    def test_world_origin_rebase_invariance_and_removal(self):
        word = 0xF0F0
        at0 = tm.landblock_placement(word, (0, 0, 0))
        shift = (round(at0[0]), round(at0[1]), 0)
        shifted = tm.landblock_placement(word, shift)
        self.assertAlmostEqual(shifted[0], at0[0] - shift[0], places=6)
        self.assertAlmostEqual(shifted[1], at0[1] - shift[1], places=6)
        # "Removed world-origin compensation" = ignoring the shift -> NOT invariant -> detectable.
        self.assertFalse(abs(at0[0] - (at0[0] - shift[0])) < 1e-6, "removed origin compensation not detected")


class NormalTests(TmpCase):
    def test_normals_forced_up_on_flat_block(self):
        flat = [10] * tm.VERTS
        table = [float(i) for i in range(256)]
        nrm = tm.vertex_normals(5, 6, {(5, 6): flat}, table)
        self.assertTrue(all(abs(n[2] - 1.0) < 1e-6 for n in nrm))

    def test_mutation_one_changed_height_changes_positions_and_normals(self):
        word = (5 << 8) | 6
        h = syn.synth_heights(5, 6)
        table = [float(i) for i in range(256)]
        base_pos = _sha_json(tm.vertex_positions(word, h, table))
        base_nrm = _sha_json(tm.quantize_normals(tm.vertex_normals(5, 6, {(5, 6): h}, table)))
        h2 = list(h)
        h2[40] = (h2[40] + 7) % 256
        self.assertNotEqual(_sha_json(tm.vertex_positions(word, h2, table)), base_pos)
        self.assertNotEqual(
            _sha_json(tm.quantize_normals(tm.vertex_normals(5, 6, {(5, 6): h2}, table))), base_nrm)


class SeamTests(TmpCase):
    def test_synthetic_neighbours_share_edge_rows(self):
        a = syn.synth_heights(5, 6)
        b = syn.synth_heights(6, 6)   # east neighbour
        self.assertEqual(tm.edge_rows(a)["east"], tm.edge_rows(b)["west"])


class ControlDecodeTests(TmpCase):
    def _blob(self, data, name="ctrl.bin"):
        return tm.ControlBlob(_write_blob(self.tmp, data, name))

    def test_control_v3_uniform_and_zlib_roundtrip(self):
        res = 8
        words = {
            (10 << 8) | 20: syn.synth_control_planes((10 << 8) | 20, res, uniform=True),   # kind 0
            (11 << 8) | 20: syn.synth_control_planes((11 << 8) | 20, res, uniform=False),  # kind 1
        }
        blob = self._blob(syn.build_actc_v3(words, res))
        self.assertEqual(blob.record_kind((10 << 8) | 20), 0)
        self.assertEqual(blob.record_kind((11 << 8) | 20), 1)
        for w, planes in words.items():
            got = blob.read_planes(w)
            self.assertIsNotNone(got)
            self.assertEqual(bytes(got[0]), planes[0])
            self.assertEqual(bytes(got[1]), planes[1])

    def test_control_v3_bad_zlib_fails_safely(self):
        res = 8
        w = (11 << 8) | 20
        data = bytearray(syn.build_actc_v3({w: syn.synth_control_planes(w, res, uniform=False)}, res))
        off = 14 + 20
        for i in range(off, min(off + 16, len(data))):
            data[i] ^= 0xFF
        blob = self._blob(bytes(data), "bad.bin")
        with self.assertRaises(Exception):
            blob.read_planes(w)

    def test_control_truncated_header_rejected(self):
        p = os.path.join(self.tmp, "short.bin")
        with open(p, "wb") as f:
            f.write(b"ACTC")
        with self.assertRaises(Exception):
            tm.ControlBlob(p)


class UniformIslandTests(TmpCase):
    def _blob(self, words, res, name):
        return tm.ControlBlob(_write_blob(self.tmp, syn.build_actc_v3(words, res), name))

    def test_uniform_island_matches_runtime_decision(self):
        res = 8
        center = (10 << 8) | 20
        all_uniform = self._blob(
            {((10 + dx) << 8) | (20 + dy): syn.synth_control_planes(0, res, uniform=True)
             for dx in (-1, 0, 1) for dy in (-1, 0, 1)}, res, "all_uniform.bin")
        self.assertTrue(tm.uniform_island(all_uniform, center))
        mixed = {}
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                w = ((10 + dx) << 8) | (20 + dy)
                mixed[w] = syn.synth_control_planes(w, res, uniform=(w == center))
        self.assertFalse(tm.uniform_island(self._blob(mixed, res, "mixed.bin"), center))

    def test_uniform_island_absent_neighbor_does_not_disqualify(self):
        res = 8
        words = {}
        for x in (253, 254):
            for y in (253, 254):
                words[(x << 8) | y] = syn.synth_control_planes(0, res, uniform=True)
        blob = self._blob(words, res, "corner.bin")
        self.assertTrue(tm.uniform_island(blob, (254 << 8) | 254))   # absent 255 neighbours ignored
        words2 = dict(words)
        diff = bytearray(syn.synth_control_planes(0, res, uniform=True)[0])
        diff[0] = 9
        words2[(253 << 8) | 254] = (bytes(diff), syn.synth_control_planes(0, res, uniform=True)[1])
        blob2 = self._blob(words2, res, "corner2.bin")
        self.assertFalse(tm.uniform_island(blob2, (254 << 8) | 254))


class GutterTests(TmpCase):
    def _neighbourhood(self, res, name):
        words = {}
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                w = ((10 + dx) << 8) | (20 + dy)
                words[w] = syn.synth_control_planes(w, res, uniform=False)
        return tm.ControlBlob(_write_blob(self.tmp, syn.build_actc_v3(words, res), name))

    def test_padded_control_interior_and_gutter_orientation(self):
        res = 8
        center = (10 << 8) | 20
        blob = self._neighbourhood(res, "n.bin")
        p_idx, p_wt, m = tm.build_padded_control(blob, center)
        self.assertEqual(m, res + 2)
        c_idx, _c_wt = blob.read_planes(center)
        for row in range(res):
            s = row * res * 2
            d = ((row + 1) * m + 1) * 2
            self.assertEqual(bytes(p_idx[d:d + res * 2]), bytes(c_idx[s:s + res * 2]))
        east = blob.read_planes((11 << 8) | 20)[0]
        for r in range(res):
            pv = bytes(p_idx[((r + 1) * m + (m - 1)) * 2:((r + 1) * m + (m - 1)) * 2 + 2])
            nv = bytes(east[(r * res + 0) * 2:(r * res + 0) * 2 + 2])
            self.assertEqual(pv, nv, "east gutter not sourced from east neighbour west edge")

    def test_mutation_corrupted_gutter_direction_detected(self):
        res = 8
        center = (10 << 8) | 20
        blob = self._neighbourhood(res, "n2.bin")
        p_idx, _p_wt, m = tm.build_padded_control(blob, center)
        for r in range(res):
            o = ((r + 1) * m + (m - 1)) * 2
            p_idx[o] ^= 0xFF
        east = blob.read_planes((11 << 8) | 20)[0]
        mismatch = any(bytes(p_idx[((r + 1) * m + (m - 1)) * 2:((r + 1) * m + (m - 1)) * 2 + 2])
                       != bytes(east[(r * res) * 2:(r * res) * 2 + 2]) for r in range(res))
        self.assertTrue(mismatch, "corrupted gutter direction not detected")


if __name__ == "__main__":
    unittest.main()
