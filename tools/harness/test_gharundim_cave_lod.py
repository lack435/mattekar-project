"""Behavior tests for Gharu'ndim cave LOD screen-size derivation and refit."""
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / 'ue' / 'Tools'
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))
import lod_budget  # noqa: E402


def _load_importer(unreal_stub=None):
    stub = unreal_stub if unreal_stub is not None else MagicMock()
    with patch.dict(sys.modules, {'unreal': stub}):
        spec = importlib.util.spec_from_file_location(
            'tested_import_gharundim_cave', TOOLS / 'import_gharundim_cave.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    return module


def _box_mesh(cx, cy, cz, rx, ry, rz):
    """Axis-aligned box as indexed triangles (12 tris) in UE centimetres."""
    verts = [
        [cx - rx, cy - ry, cz - rz],
        [cx + rx, cy - ry, cz - rz],
        [cx + rx, cy + ry, cz - rz],
        [cx - rx, cy + ry, cz - rz],
        [cx - rx, cy - ry, cz + rz],
        [cx + rx, cy - ry, cz + rz],
        [cx + rx, cy + ry, cz + rz],
        [cx - rx, cy + ry, cz + rz],
    ]
    tris = [
        0, 2, 1, 0, 3, 2,
        4, 5, 6, 4, 6, 7,
        0, 1, 5, 0, 5, 4,
        2, 3, 7, 2, 7, 6,
        1, 2, 6, 1, 6, 5,
        3, 0, 4, 3, 4, 7,
    ]
    return {'vertices': verts, 'triangles': tris}


def _merge(meshes):
    verts, tris = [], []
    for mesh in meshes:
        offset = len(verts)
        verts.extend(mesh['vertices'])
        tris.extend(i + offset for i in mesh['triangles'])
    return {'vertices': verts, 'triangles': tris}


class ScreenSizeDerivationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.importer = _load_importer()

    def test_identical_lods_keep_floor_screen_sizes(self):
        mesh = _box_mesh(0.0, 0.0, 0.0, 100.0, 100.0, 100.0)
        levels = [{'Exterior': mesh}, {'Exterior': mesh}, {'Exterior': mesh}]
        sizes, moves, _ = self.importer.screen_sizes_for(levels, 'Exterior', radius_cm=400.0)
        self.assertEqual(sizes[0], 1.0)
        self.assertAlmostEqual(sizes[1], self.importer.FLOOR_SCREEN_SIZES[0], places=6)
        self.assertAlmostEqual(sizes[2], self.importer.FLOOR_SCREEN_SIZES[1], places=6)
        self.assertEqual(moves, [0.0, 0.0])

    def test_shifted_lod_pushes_switch_out_within_pixel_budget(self):
        lod0 = _box_mesh(0.0, 0.0, 0.0, 200.0, 200.0, 200.0)
        lod1 = _box_mesh(0.0, 0.0, 6.0, 200.0, 200.0, 200.0)
        lod2 = _box_mesh(0.0, 0.0, 14.0, 200.0, 200.0, 200.0)
        levels = [{'Exterior': lod0}, {'Exterior': lod1}, {'Exterior': lod2}]
        sizes, moves, distances = self.importer.screen_sizes_for(levels, 'Exterior', radius_cm=400.0)
        self.assertGreater(sizes[0], sizes[1])
        self.assertGreater(sizes[1], sizes[2])
        self.assertLess(sizes[1], self.importer.FLOOR_SCREEN_SIZES[0])
        for move, dist in zip(moves, distances):
            self.assertLessEqual(lod_budget.move_px(move, dist), self.importer.BUDGET_PX + 1e-4)

    def test_keeping_simplified_pebbles_moves_far_less_than_dropping_them(self):
        wall = _box_mesh(0.0, 0.0, 0.0, 100.0, 10.0, 100.0)
        pebbles_near = [_box_mesh(-80.0 + 40.0 * i, 80.0, -40.0 + 40.0 * j, 12.0, 12.0, 12.0)
                        for i in range(5) for j in range(3)]
        pebbles_coarse = [_box_mesh(-80.0 + 40.0 * i, 80.0, -40.0 + 40.0 * j, 11.0, 11.0, 11.0)
                          for i in range(5) for j in range(3)]
        near = _merge([wall] + pebbles_near)
        kept = _merge([wall] + pebbles_coarse)
        dropped = wall
        _, moves_kept, dists_kept = self.importer.screen_sizes_for(
            [{'Exterior': near}, {'Exterior': kept}, {'Exterior': kept}], 'Exterior', radius_cm=400.0)
        _, moves_drop, dists_drop = self.importer.screen_sizes_for(
            [{'Exterior': near}, {'Exterior': dropped}, {'Exterior': dropped}], 'Exterior', radius_cm=400.0)
        self.assertLess(moves_kept[0], moves_drop[0])
        self.assertLess(dists_kept[0], dists_drop[0])


class RefitLodsTests(unittest.TestCase):
    def _make_stub_env(self, levels, *, mutate_lod0=False, winding_error=''):
        unreal_stub = MagicMock()
        unreal_stub.Paths.project_saved_dir.return_value = self._tmpdir
        unreal_stub.EditorAssetLibrary.delete_asset.return_value = True
        unreal_stub.EditorAssetLibrary.save_loaded_asset.return_value = True
        unreal_stub.AcArchitectureLightingLibrary.check_dungeon_mesh_winding.return_value = winding_error

        finish = MagicMock()
        finish.get_path_name.return_value = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/M_Exterior.M_Exterior'

        state = {'lod_tris': [12, 12, 12], 'lod_verts': 8, 'collision_lod': 2, 'sizes': None}
        mesh = MagicMock()
        mesh.get_material.return_value = finish
        mesh.get_num_lods.return_value = 3
        mesh.get_num_triangles.side_effect = lambda idx: state['lod_tris'][idx]
        mesh.get_num_vertices.side_effect = lambda idx: state['lod_verts']
        mesh.get_bounds.return_value = MagicMock(sphere_radius=400.0)
        mesh.get_editor_property.side_effect = lambda prop: state['collision_lod']
        mesh.set_editor_property.side_effect = lambda prop, val: state.__setitem__('collision_lod', val)

        editor = MagicMock()

        def set_lod(target, idx, scratch, src_idx, build):
            state['lod_tris'][idx] = len(levels[idx]['Exterior']['triangles']) // 3
            if mutate_lod0:
                state['lod_verts'] += 2
            return idx

        editor.set_lod_from_static_mesh.side_effect = set_lod
        editor.set_lod_screen_sizes.side_effect = lambda target, sizes: (state.__setitem__('sizes', list(sizes)) or True)
        unreal_stub.get_editor_subsystem.return_value = editor
        unreal_stub.load_asset.return_value = mesh
        return unreal_stub, editor, mesh, state

    def test_refit_preserves_lod0_and_collision_and_applies_computed_sizes(self):
        lod0 = _box_mesh(0.0, 0.0, 0.0, 200.0, 200.0, 200.0)
        lod1 = _box_mesh(0.0, 0.0, 5.0, 200.0, 200.0, 200.0)
        lod2 = _box_mesh(0.0, 0.0, 10.0, 200.0, 200.0, 200.0)
        levels = [{'Exterior': lod0}, {'Exterior': lod1}, {'Exterior': lod2}]
        with tempfile.TemporaryDirectory() as tmpdir:
            self._tmpdir = tmpdir
            unreal_stub, editor, _, state = self._make_stub_env(levels)
            importer = _load_importer(unreal_stub)
            with patch.object(importer, 'require_no_play_session'), \
                 patch.object(importer, 'payload', return_value=levels), \
                 patch.object(importer, 'create_mesh', return_value=MagicMock()):
                importer.refit_lods(('Exterior',))
            self.assertEqual(state['collision_lod'], 2)
            self.assertEqual(unreal_stub.AcSharedMeshVertices.share_vertices.call_count, 2)
            self.assertIsNotNone(state['sizes'])
            self.assertLess(state['sizes'][1], importer.FLOOR_SCREEN_SIZES[0])
            unreal_stub.EditorAssetLibrary.save_loaded_asset.assert_called_once()

    def test_refit_rejects_lod0_mutation(self):
        lod0 = _box_mesh(0.0, 0.0, 0.0, 200.0, 200.0, 200.0)
        levels = [{'Exterior': lod0}, {'Exterior': lod0}, {'Exterior': lod0}]
        with tempfile.TemporaryDirectory() as tmpdir:
            self._tmpdir = tmpdir
            unreal_stub, _, _, _ = self._make_stub_env(levels, mutate_lod0=True)
            importer = _load_importer(unreal_stub)
            with patch.object(importer, 'require_no_play_session'), \
                 patch.object(importer, 'payload', return_value=levels), \
                 patch.object(importer, 'create_mesh', return_value=MagicMock()):
                with self.assertRaisesRegex(RuntimeError, 'mutated LOD0'):
                    importer.refit_lods(('Exterior',))


if __name__ == '__main__':
    unittest.main()
