"""The surgical wind builder must not launch the full import pipeline."""
import importlib.util
from pathlib import Path
import re
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"


def load_module(name, filename):
    spec = importlib.util.spec_from_file_location(name, TOOLS / filename)
    module = importlib.util.module_from_spec(spec)
    # The builder imports its ue/Tools siblings (material_graph_edit), as the editor does; a fresh
    # import binds them to this test's Unreal stub.
    sys.modules.pop("material_graph_edit", None)
    sys.modules.pop("wind_wake_material", None)
    with patch.object(sys, "path", [str(TOOLS)] + sys.path):
        spec.loader.exec_module(module)
    return module


class BiomeMotionImportTests(unittest.TestCase):
    def test_missing_world_collection_leaves_existing_graph_untouched(self):
        editor = Mock()
        stub = SimpleNamespace(MaterialEditingLibrary=editor, load_asset=Mock(return_value=None))
        with patch.dict(sys.modules, unreal=stub):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
            with self.assertRaisesRegex(RuntimeError, "MPC_AcWorld"):
                module.build_biome_motion_mf(Mock(), '/Game/MPC_AcWeather')
        self.assertEqual(editor.mock_calls, [])

    def test_builder_import_has_no_editor_or_pipeline_side_effects(self):
        # An empty Unreal stub deliberately rejects any editor work at import time.
        with patch.dict(sys.modules, unreal=SimpleNamespace(), import_assets=None):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        self.assertTrue(callable(module.build_biome_motion_mf))

    def test_missing_weather_collection_leaves_existing_graph_untouched(self):
        editor = Mock()
        stub = SimpleNamespace(MaterialEditingLibrary=editor,
                               load_asset=Mock(side_effect=[object(), None]))
        with patch.dict(sys.modules, unreal=stub):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
            with self.assertRaisesRegex(RuntimeError, "MPC_AcWeather"):
                module.build_biome_motion_mf(Mock(), '/Game/MPC_AcWeather')
        self.assertEqual(editor.mock_calls, [])

    def _saved_function_stub(self, tag, module):
        # A collection that already carries every driver the builder adds.
        def parameter(name):
            stub = Mock()
            stub.get_editor_property.return_value = name
            return stub
        snow = parameter("SnowWindBlend")
        vectors = [parameter(name) for name in
                   ["WindView", "BiomeRestBounds"] + [f"BiomeRest{i}" for i in range(module.REST_SLOTS)] +
                   [f"BiomeRestExtent{i}" for i in range(module.REST_SLOTS)] +
                   [f"BiomeRestSpring{i}" for i in range(module.REST_SLOTS)]]
        mpc = Mock()
        mpc.get_editor_property.side_effect = (
            lambda name: [snow] if name == "scalar_parameters" else vectors)
        library = Mock()
        library.does_asset_exist.return_value = True
        library.get_metadata_tag.return_value = tag
        stub = SimpleNamespace(MaterialEditingLibrary=Mock(), EditorAssetLibrary=library,
                               load_asset=Mock(side_effect=lambda path: mpc if "MPC_AcWeather" in path
                                               else object()),
                               log=Mock())
        return stub, library

    def _build(self, tag, **kwargs):
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        fingerprint = module.graph_fingerprint('/Game/MPC_AcWeather')
        stub, library = self._saved_function_stub(fingerprint if tag == "current" else tag, module)
        module.unreal = stub
        # The real fingerprint reads the builder's source, which the mock replaces.
        module.graph_fingerprint = lambda mpc: fingerprint
        module._rebuild_graph = Mock()
        # The spell wake function has its own builder (wind_wake_material.py).
        module.build_wind_wake_mf = Mock(return_value="/Game/MF_AcWindWake.MF_AcWindWake")
        module.build_biome_motion_mf(Mock(), '/Game/MPC_AcWeather', **kwargs)
        return module, stub, library, fingerprint

    def test_current_function_is_not_rebuilt_or_saved(self):
        module, stub, library, _ = self._build("current")
        module._rebuild_graph.assert_not_called()
        self.assertEqual(stub.MaterialEditingLibrary.mock_calls, [])
        library.save_asset.assert_not_called()
        library.set_metadata_tag.assert_not_called()

    def test_stale_function_is_rebuilt_and_stamped(self):
        module, stub, library, fingerprint = self._build("older-generator")
        module._rebuild_graph.assert_called_once()
        library.set_metadata_tag.assert_called_once()
        self.assertEqual(library.set_metadata_tag.call_args.args[1:],
                         (module.FINGERPRINT_TAG, fingerprint))
        stub.MaterialEditingLibrary.update_material_function.assert_called_once()
        library.save_asset.assert_called_once()

    def test_force_rebuilds_a_current_function(self):
        module, _, library, _ = self._build("current", force=True)
        module._rebuild_graph.assert_called_once()
        library.save_asset.assert_called_once()

    def test_older_collection_gains_only_the_missing_resting_press_drivers(self):
        module, stub, library, _ = self._build("current")
        view = Mock()
        view.get_editor_property.return_value = "WindView"
        snow = Mock()
        snow.get_editor_property.return_value = "SnowWindBlend"
        mpc = Mock()
        mpc.get_editor_property.side_effect = (
            lambda name: [snow] if name == "scalar_parameters" else [view])

        class Parameter:
            def __init__(self):
                self.values = {}

            def set_editor_property(self, name, value):
                self.values[name] = value

        stub.load_asset = Mock(side_effect=lambda path: mpc if "MPC_AcWeather" in path else object())
        stub.CollectionVectorParameter = Parameter
        stub.LinearColor = Mock()
        module.build_biome_motion_mf(Mock(), '/Game/MPC_AcWeather')
        written = mpc.set_editor_property.call_args.args[1]
        names = [p.values["parameter_name"] for p in written if isinstance(p, Parameter)]
        self.assertEqual(written[0], view)
        self.assertEqual(sorted(names), sorted(["BiomeRestBounds"] + [f"BiomeRest{i}" for i in range(module.REST_SLOTS)] +
                                               [f"BiomeRestExtent{i}" for i in range(module.REST_SLOTS)] +
                                               [f"BiomeRestSpring{i}" for i in range(module.REST_SLOTS)]))
        library.save_loaded_asset.assert_called_once_with(mpc)

    def test_fingerprint_follows_both_collections(self):
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        base = module.graph_fingerprint('/Game/MPC_AcWeather')
        self.assertNotEqual(base, module.graph_fingerprint('/Game/MPC_Other'))
        module.WORLD_MPC = '/Game/MPC_OtherWorld'
        self.assertNotEqual(base, module.graph_fingerprint('/Game/MPC_AcWeather'))

    def test_state_reports_stale_and_missing_without_saving(self):
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        stub, library = self._saved_function_stub("older-generator", module)
        module.unreal = stub
        self.assertEqual(module.biome_motion_mf_state('/Game/MPC_AcWeather'), "stale")
        library.get_metadata_tag.return_value = module.graph_fingerprint('/Game/MPC_AcWeather')
        self.assertEqual(module.biome_motion_mf_state('/Game/MPC_AcWeather'), "current")
        library.does_asset_exist.return_value = False
        self.assertEqual(module.biome_motion_mf_state('/Game/MPC_AcWeather'), "missing")
        library.save_asset.assert_not_called()
        library.set_metadata_tag.assert_not_called()

    def test_world_art_trees_get_slow_springs_and_the_raw_push(self):
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        for tree in ("M_PerkyTieredFir", "M_temperate_great_fir", "M_FineSapling",
                     "M_TemperateBroadleaf", "M_WoodlandBroadleafTree", "M_TemperateWindTree"):
            self.assertEqual(module.world_art_pins(tree),
                             {"SpringHz": 0.45, "MotionStrength": 0.7, "RawPush": 1.0}, tree)
        for foliage in ("M_temperate_gold_bush", "M_temperate_world_fern", "M_temperate_fern_stones",
                        "M_temperate_sparse_grass", "M_temperate_woodland_shrub"):
            self.assertEqual(module.world_art_pins(foliage),
                             {"SpringHz": 1.0, "MotionStrength": 1.0, "RawPush": 1.0}, foliage)

    def test_press_slots_match_the_bridge(self):
        # Mirror check: the shader's press slots and the bridge's must agree, or presses go unseen.
        header = (TOOLS.parent / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private" /
                  "AcBiomeRestingPress.h").read_text()
        bridge = int(re.search(r"MaxShaderStamps = (\d+);", header).group(1))
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_biome_motion", "biome_motion_material.py")
        self.assertEqual(module.REST_SLOTS, bridge)

    def test_wake_slots_match_the_bridge(self):
        # Mirror check: the bridge writes as many spell wakes as MF_AcWindWake reads.
        header = (TOOLS.parent / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private" / "Util" /
                  "AcWindWake.h").read_text()
        bridge = int(re.search(r"MaxSlots = (\d+);", header).group(1))
        with patch.dict(sys.modules, unreal=SimpleNamespace()):
            module = load_module("tested_wind_wake", "wind_wake_material.py")
        self.assertEqual(module.WAKE_SLOTS, bridge)

    def test_regenerator_imports_only_the_isolated_builder(self):
        builder = Mock()
        helper = SimpleNamespace(build_biome_motion_mf=builder, world_art_pins=Mock(),
                                 MF_NAME="MF_AcBiomeMotion", MF_PATH="/Game/Mattekar/RuntimeContent")
        original_path = sys.path[:]
        try:
            with patch.dict(sys.modules, unreal=SimpleNamespace(),
                            biome_motion_material=helper, import_assets=None):
                module = load_module("tested_regenerator", "regenerate_biome_motion.py")
            self.assertIs(module.build_biome_motion_mf, builder)
            builder.assert_not_called()
        finally:
            sys.path[:] = original_path


if __name__ == "__main__":
    unittest.main()
