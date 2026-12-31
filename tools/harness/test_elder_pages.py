"""Exercise painted broadleaf imports without an editor."""
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch


def load_elder(ue):
    tools = Path(__file__).resolve().parents[2] / 'ue' / 'Tools'
    spec = importlib.util.spec_from_file_location('elder', tools / 'painted_broadleaf.py')
    elder = importlib.util.module_from_spec(spec)
    with patch.dict(sys.modules, unreal=ue, tree_needle_atlas=SimpleNamespace(import_needle_atlas=Mock()),
                    temperate_broadleaf_material=SimpleNamespace(pins_for=None)):
        spec.loader.exec_module(elder)
    return elder


class ElderPageTests(unittest.TestCase):
    def test_rebinding_a_page_only_saves_changed_settings(self):
        ue = Mock()
        elder = load_elder(ue)
        texture = elder.import_needle_atlas.return_value
        settings = {'compression_settings': ue.TextureCompressionSettings.TC_BC7, 'srgb': False}
        texture.get_editor_property.side_effect = settings.__getitem__
        texture.set_editor_property.side_effect = settings.__setitem__
        for _ in range(2):
            self.assertIs(elder.import_page('/Game/Trees', Path('T_TwinElm.png')), texture)
        texture.set_editor_property.assert_called_once_with('srgb', True)
        ue.EditorAssetLibrary.save_loaded_asset.assert_called_once_with(texture, only_if_is_dirty=True)

    def test_eastern_elder_requires_collars_and_keeps_bare_precision(self):
        ue = Mock()
        editor = ue.get_editor_subsystem.return_value
        elder = load_elder(ue)
        mesh = Mock()
        mesh.get_num_lods.return_value = 2
        editor.get_num_uv_channels.side_effect = lambda _, i: 3 if i else 5
        east = 'temperate-twin-trunk-broadleaf-east'
        for bare in (False, True):
            mesh.get_name.return_value = ('SM_Bare_' if bare else '') + east
            editor.get_lod_build_settings.side_effect = lambda _, i: SimpleNamespace(
                generate_lightmap_u_vs=False, use_full_precision_u_vs=bare or i > 0)
            elder.verify_bark_channels(mesh, east)

    def test_local_end_grain_survives_half_float_storage(self):
        with tempfile.TemporaryDirectory() as temp:
            ue = SimpleNamespace(Paths=SimpleNamespace(project_saved_dir=lambda: temp))
            elder = load_elder(ue)
            doc = {
                'meshes': [{'primitives': [{'attributes': {'TEXCOORD_0': 0, 'TEXCOORD_3': 1}}]}],
                'accessors': [dict(componentType=5126, type='VEC2', count=4, bufferView=0, byteOffset=i)
                              for i in (0, 8)],
                'bufferViews': [dict(buffer=0, byteStride=16, byteOffset=4)],
            }
            head = b'glb header'
            # Leaf, fork, then two ends too close to distinguish at U=32.
            rows = [(0.75, .5, 0, 0), (5, 1, .25, .25), (32.125, .2, 0, 1), (32.13, .2, 0, 1)]
            data = head + b'pad!' + b''.join(struct.pack('<4f', *row) for row in rows)
            copy = elder.prepare_elder_glb(Path('test.glb'), data, doc, len(head)).read_bytes()
            expected = bytearray(data)
            for i in (2, 3):
                offset = len(head) + 4 + 16*i
                u, = struct.unpack_from('<f', data, offset)
                struct.pack_into('<f', expected, offset+8, u-32)
            self.assertEqual(copy, expected)

            def half(value):
                return struct.pack('<e', value)

            self.assertEqual(half(rows[2][0]), half(rows[3][0]))
            self.assertNotEqual(half(rows[2][0]-32), half(rows[3][0]-32))
