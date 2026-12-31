"""Shared tree atlases must not be re-imported when their source PNG is unchanged."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"


def load_module():
    spec = importlib.util.spec_from_file_location("tested_tree_needle_atlas",
                                                  TOOLS / "tree_needle_atlas.py")
    module = importlib.util.module_from_spec(spec)
    with patch.dict(sys.modules, unreal=SimpleNamespace()):
        spec.loader.exec_module(module)
    return module


class Texture2D:
    def __init__(self, scale_mips=True, thresholds=(0.0, 0.0, 0.0, 0.333)):
        self.properties = {
            "max_texture_size": 0,
            "do_scale_mips_for_alpha_coverage": scale_mips,
            # Stored as float32 by the engine.
            "alpha_coverage_thresholds": SimpleNamespace(
                x=thresholds[0], y=thresholds[1], z=thresholds[2], w=thresholds[3] + 4e-9),
        }
        self.set_editor_property = Mock()

    def get_editor_property(self, name):
        return self.properties[name]


def import_json(md5):
    return json.dumps([{"RelativeFilename": "needle-atlas.png", "Timestamp": "1",
                        "FileMD5": md5, "DisplayLabelName": ""}])


class TreeNeedleAtlasTests(unittest.TestCase):
    def setUp(self):
        self.module = load_module()
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.header = b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(">II", 4096, 4096)
        self.png = Path(self.dir.name) / "needle-atlas.png"
        self.png.write_bytes(self.header)
        self.md5 = hashlib.md5(self.header).hexdigest()

    def run_import(self, recorded_md5, texture):
        library = Mock()
        library.does_asset_exist.return_value = True
        library.find_asset_data.return_value.get_tag_value.return_value = import_json(recorded_md5)
        library.save_loaded_asset.return_value = True
        tools = Mock()
        self.module.unreal = SimpleNamespace(
            EditorAssetLibrary=library, Texture2D=Texture2D, AssetImportTask=SimpleNamespace,
            log_warning=Mock(), Vector4=lambda *v: v, load_asset=Mock(return_value=texture))
        result = self.module.import_needle_atlas(tools, "/Game/Trees", self.png)
        self.assertIs(result, texture)
        return tools, library

    def test_matching_source_hash_skips_import_and_leaves_texture_clean(self):
        texture = Texture2D()
        tools, library = self.run_import(self.md5.upper(), texture)
        tools.import_asset_tasks.assert_not_called()
        texture.set_editor_property.assert_not_called()
        library.save_loaded_asset.assert_called_once_with(texture, only_if_is_dirty=True)

    def test_oversize_png_warns_but_imports(self):
        self.png.write_bytes(self.header[:16] + struct.pack(">II", 8192, 8192))
        self.run_import(self.md5, Texture2D())
        self.module.unreal.log_warning.assert_called_once()

    def test_changed_source_is_reimported_to_its_own_texture(self):
        tools, _ = self.run_import("0" * 32, Texture2D())
        tools.import_asset_tasks.assert_called_once()
        task = tools.import_asset_tasks.call_args.args[0][0]
        self.assertEqual(task.destination_name, "T_ConiferNeedleAtlas")
        self.assertTrue(task.replace_existing)

    def test_drifted_settings_are_restored_without_reimport(self):
        texture = Texture2D(scale_mips=False, thresholds=(0.0, 0.0, 0.0, 0.5))
        tools, _ = self.run_import(self.md5, texture)
        tools.import_asset_tasks.assert_not_called()
        self.assertEqual([c.args[0] for c in texture.set_editor_property.call_args_list],
                         ["do_scale_mips_for_alpha_coverage", "alpha_coverage_thresholds"])

    def test_unreadable_import_record_counts_as_changed(self):
        self.assertIsNone(self.module.imported_source_md5(""))
        self.assertIsNone(self.module.imported_source_md5("not json"))
        self.assertIsNone(self.module.imported_source_md5(json.dumps([{}, {}])))

    def test_columnar_leaf_import_does_not_overwrite_shared_conifer_texture(self):
        self.png = self.png.with_name("columnar-leaf-atlas.png")
        self.png.write_bytes(self.header)
        tools, _ = self.run_import("0" * 32, Texture2D())
        task = tools.import_asset_tasks.call_args.args[0][0]
        self.assertEqual(task.destination_name, "T_ColumnarBroadleafLeafAtlas")

    def test_academy_leaf_import_keeps_its_own_texture(self):
        self.png = self.png.with_name("academy-leaf-atlas.png")
        self.png.write_bytes(self.header)
        tools, _ = self.run_import("0" * 32, Texture2D())
        task = tools.import_asset_tasks.call_args.args[0][0]
        self.assertEqual(task.destination_name, "T_AcademyUprightLeafAtlas")


if __name__ == "__main__":
    unittest.main()
