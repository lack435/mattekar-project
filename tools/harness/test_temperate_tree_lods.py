"""Exercise conifer reduction configuration and failures without an editor."""
import importlib.util
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

TOOLS = Path(__file__).resolve().parents[2] / 'ue' / 'Tools'

class ConiferLodTests(unittest.TestCase):
    def test_authored_broadleaves_install_their_supplied_lods(self):
        install = Mock()
        for name in ('temperate-autumn-birch', 'temperate-green-birch',
                     'temperate-forked-weeping-tree', 'temperate-forked-weeping-tree-v1',
                     'temperate-twin-trunk-broadleaf', 'temperate-small-twin-broadleaf',
                     'temperate-marae-broadleaf', 'temperate-marae-broadleaf-west',
                     'temperate-small-twin-broadleaf-east', 'temperate-green-birch-east',
                     'temperate-wind-broadleaf', 'temperate-shrub-stones'):
            with self.subTest(name=name):
                mesh = Mock()
                mesh.get_name.return_value = name
                with patch.object(sys, 'path', [str(TOOLS), *sys.path]), patch.dict(
                                sys.modules, unreal=SimpleNamespace(),
                                section_preserving_lods=SimpleNamespace(),
                                temperate_conifer_authored_lods=SimpleNamespace(install=install)):
                    spec = importlib.util.spec_from_file_location(
                        'tested_authored_tree_lods', TOOLS / 'temperate_tree_lods.py')
                    module = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(module)
                    module.build_lods(mesh)
                install.assert_called_once_with(mesh)
                install.reset_mock()

    def run_builder(self, count=4, result=4, full_uv=True, lightmap=False, vertices=100,
                    screens=(), fractions=(), sections=(2, 2, 2, 2)):
        # sections[i] is LOD i's section count until that LOD's fraction is raised;
        # a raised LOD keeps all of LOD0's sections.
        sections = list(sections)
        editor = Mock()
        editor.set_lods.return_value = result
        editor.get_lod_screen_sizes.return_value = screens
        editor.get_lod_reduction_settings.side_effect = lambda mesh, index: SimpleNamespace(
            percent_triangles=fractions[index] if fractions else 1.0)

        def raise_fraction(mesh, index, settings):
            sections[index] = sections[0]
        editor.set_lod_reduction_settings.side_effect = raise_fraction
        editor.get_lod_material_slot.side_effect = lambda mesh, lod, section: section
        editor.get_lod_build_settings.return_value = SimpleNamespace(
            use_full_precision_u_vs=full_uv, generate_lightmap_u_vs=lightmap)
        mesh = Mock()
        mesh.get_name.return_value = 'tree'
        mesh.get_path_name.return_value = '/Game/Probe/tree.tree'
        mesh.get_num_lods.return_value = count
        mesh.get_num_vertices.return_value = vertices
        mesh.get_num_sections.side_effect = lambda lod: sections[lod]
        stub = SimpleNamespace(get_editor_subsystem=lambda _: editor,
            StaticMeshEditorSubsystem=object, StaticMeshReductionOptions=SimpleNamespace,
            StaticMeshReductionSettings=SimpleNamespace)
        with patch.dict(sys.modules, unreal=stub), patch.object(sys, 'path', [str(TOOLS), *sys.path]):
            # The section helper binds `unreal` at import; load it against this stub.
            sys.modules.pop('section_preserving_lods', None)
            spec = importlib.util.spec_from_file_location('tested_tree_lods', TOOLS / 'temperate_tree_lods.py')
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            module.build_lods(mesh)
        self.editor = editor
        return editor.set_lods.call_args.args[1] if editor.set_lods.called else None

    def test_matching_chain_avoids_redundant_reduction(self):
        self.assertIsNone(self.run_builder(screens=(1, .45, .22, .10),
                                          fractions=(1, .5, .2, .08)))
        self.editor.set_lods.assert_not_called()
        self.assertEqual(self.editor.get_lod_build_settings.call_count, 4)

    def test_changed_screen_or_reduction_rebuilds_chain(self):
        for screens, fractions in [((1, .5, .22, .10), (1, .5, .2, .08)),
                                   ((1, .45, .22, .10), (1, .6, .2, .08))]:
            with self.subTest(screens=screens, fractions=fractions):
                self.assertIsNotNone(self.run_builder(screens=screens, fractions=fractions))
                self.editor.set_lods.assert_called_once()

    def test_lods_keep_close_mesh_and_reduce_with_distance(self):
        options = self.run_builder()
        self.assertFalse(options.auto_compute_lod_screen_size)
        rows = options.reduction_settings
        self.assertEqual(rows[0].percent_triangles, 1)
        for a, b in zip(rows, rows[1:]):
            self.assertGreater(a.percent_triangles, b.percent_triangles)
            self.assertGreater(a.screen_size, b.screen_size)
            self.assertGreater(b.percent_triangles, 0)
            self.assertGreater(b.screen_size, 0)

    def test_lost_section_rebuilds_and_raises_that_level(self):
        # #3424: the fern-stones' LOD3 lost its fern at 8 percent though the
        # requested settings matched, so the reuse shortcut must not apply.
        options = self.run_builder(screens=(1, .45, .22, .10), fractions=(1, .5, .2, .08),
                                   sections=(2, 2, 2, 1))
        self.assertIsNotNone(options)
        self.assertEqual(self.editor.set_lod_reduction_settings.call_count, 1)
        raised = self.editor.set_lod_reduction_settings.call_args.args
        self.assertEqual(raised[1], 3)
        self.assertAlmostEqual(raised[2].percent_triangles, .1)

    def test_reduction_failure_and_incomplete_chain_raise(self):
        for kwargs in [dict(result=-1), dict(count=1)]:
            with self.subTest(kwargs=kwargs), self.assertRaisesRegex(RuntimeError, 'LOD build failed'):
                self.run_builder(**kwargs)

    def test_empty_render_buffers_are_rejected(self):
        with self.assertRaisesRegex(RuntimeError, 'empty render buffer'):
            self.run_builder(vertices=0)

    def test_semantic_uv_settings_are_required(self):
        for kwargs in [dict(full_uv=False), dict(lightmap=True)]:
            with self.subTest(kwargs=kwargs), self.assertRaisesRegex(RuntimeError, 'semantic UV'):
                self.run_builder(**kwargs)

    def test_willow_texture_hash_check_rejects_stale_pngs(self):
        import hashlib
        import json
        import tempfile

        spec = importlib.util.spec_from_file_location(
            'tested_forked_weeping_mat', TOOLS / 'forked_weeping_tree_material.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            atlas = root / f'{module.WILLOW_ATLAS_NAME}.png'
            fields = root / f'{module.WILLOW_FIELDS_NAME}.png'
            atlas.write_bytes(b'atlas-bytes')
            fields.write_bytes(b'fields-bytes')
            spray = {
                'file': atlas.name,
                'sha256': hashlib.sha256(b'atlas-bytes').hexdigest(),
                'fields_file': fields.name,
                'fields_sha256': hashlib.sha256(b'fields-bytes').hexdigest(),
            }
            for base in module.WEEPING_MANIFEST_PREFIXES:
                for suffix in ('', '-lod1', '-lod2', '-lod3', '-lod4',
                               '-bare-lod0', '-bare-lod1', '-bare-lod2', '-bare-lod3', '-bare-lod4'):
                    (root / f'{base}{suffix}.provenance.json').write_text(
                        json.dumps({'spray_atlas': spray}), encoding='ascii')

            self.assertEqual(module.verify_willow_texture_hashes(root), (atlas, fields))
            atlas.write_bytes(b'mutated-atlas')
            with self.assertRaisesRegex(RuntimeError, 'hash mismatch'):
                module.verify_willow_texture_hashes(root)

if __name__ == '__main__':
    unittest.main()
