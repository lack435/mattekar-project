"""Whole-leaf authored LODs retain distinct bark and foliage materials."""
import importlib.util
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock,call,patch


class AuthoredLodMaterialTests(unittest.TestCase):
    def bind(self,materials,target_count=None):
        path=Path(__file__).resolve().parents[2]/'ue/Tools/temperate_conifer_authored_lods.py'
        with patch.dict(sys.modules,unreal=SimpleNamespace()):
            spec=importlib.util.spec_from_file_location('tested_lod_materials',path)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        source=Mock();source.get_editor_property.return_value=[None]*len(materials)
        source.get_material.side_effect=lambda index:materials[index]
        self.target=Mock()
        self.target.get_editor_property.return_value=[None]*(len(materials) if target_count is None else target_count)
        module._bind_materials(self.target,source)

    def test_two_surface_sections_keep_their_own_materials(self):
        bark,leaves=object(),object()
        self.bind([bark,leaves])
        self.assertEqual(self.target.set_material.call_args_list,[call(0,bark),call(1,leaves)])

    def test_existing_single_material_tree_is_unchanged(self):
        surface=object();self.bind([surface])
        self.target.set_material.assert_called_once_with(0,surface)

    def test_incompatible_slots_fail_before_copying(self):
        with self.assertRaisesRegex(RuntimeError,'material slots differ'):
            self.bind([object(),object()],1)
        self.target.set_material.assert_not_called()


if __name__=='__main__':unittest.main()
