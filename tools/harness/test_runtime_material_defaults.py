"""Regression coverage for cookless-safe shared material texture defaults."""
import importlib.util
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"


class Texture2D:
    pass


class Texture2DArray:
    pass


class Material:
    def __init__(self, name, root="/Game/Mattekar/RuntimeContent"):
        self.name = name
        self.path = f"{root}/{name}.{name}"

    def get_name(self):
        return self.name

    def get_path_name(self):
        return self.path


class Expression:
    def __init__(self, material, parameter, suffix):
        self.path = material.path + ":" + suffix
        self.properties = {"parameter_name": parameter, "texture": None}

    def get_path_name(self):
        return self.path

    def get_editor_property(self, key):
        return self.properties[key]

    def set_editor_property(self, key, value):
        self.properties[key] = value


class RuntimeMaterialDefaultsTests(unittest.TestCase):
    def setUp(self):
        self.expressions = []
        self.assets = {}
        fake = SimpleNamespace(
            Texture2D=Texture2D, Texture2DArray=Texture2DArray,
            MaterialExpressionTextureSampleParameter=Expression,
            load_asset=self.assets.get, ObjectIterator=lambda cls: self.expressions,
        )
        spec = importlib.util.spec_from_file_location(
            "tested_runtime_material_defaults", TOOLS / "runtime_material_defaults.py")
        self.module = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, unreal=fake):
            spec.loader.exec_module(self.module)
        self.assets.update({self.module.COVERAGE: Texture2D(),
                            self.module.ARRAY: Texture2DArray(),
                            self.module.WHITE: Texture2D()})

    def taps(self, material, parameters):
        result = [Expression(material, name, str(i)) for i, name in enumerate(parameters)]
        self.expressions.extend(result)
        return result

    def test_all_master_defaults_and_repeated_taps_are_pinned_idempotently(self):
        for name, defaults in self.module.DEFAULTS.items():
            with self.subTest(name=name):
                material = Material(name)
                taps = self.taps(material, list(defaults) * 3)
                untouched = self.taps(material, ["OtherParameter"])[0]
                other = self.taps(Material(name, "/Game/Elsewhere"), list(defaults))
                self.assertTrue(self.module.pin_runtime_texture_defaults(material))
                for tap in taps:
                    self.assertIs(tap.properties["texture"],
                                  self.assets[defaults[tap.properties["parameter_name"]]])
                self.assertIsNone(untouched.properties["texture"])
                self.assertTrue(all(t.properties["texture"] is None for t in other))
                self.assertFalse(self.module.pin_runtime_texture_defaults(material))

    def test_missing_or_wrong_type_default_fails_before_any_mutation(self):
        material = Material("M_AcTerrainSplat")
        taps = self.taps(material, self.module.DEFAULTS[material.name])
        for bad in (None, Texture2D()):
            with self.subTest(bad=bad):
                self.assets[self.module.ARRAY] = bad
                with self.assertRaisesRegex(RuntimeError, "missing or wrong-type"):
                    self.module.pin_runtime_texture_defaults(material)
                self.assertTrue(all(t.properties["texture"] is None for t in taps))

    def test_missing_parameter_fails_before_any_mutation(self):
        material = Material("M_AcTerrainSplat")
        taps = self.taps(material, ["ControlWt", "ControlIdx"])
        with self.assertRaisesRegex(RuntimeError, "TerrainArray"):
            self.module.pin_runtime_texture_defaults(material)
        self.assertTrue(all(t.properties["texture"] is None for t in taps))

    def test_unrelated_materials_are_not_modified(self):
        for material in (Material("M_AcTerrainSplat", "/Game/AcAssets"),
                         Material("M_Unrelated")):
            taps = self.taps(material, ["TerrainArray"])
            self.assertFalse(self.module.pin_runtime_texture_defaults(material))
            self.assertIsNone(taps[0].properties["texture"])


if __name__ == "__main__":
    unittest.main()
