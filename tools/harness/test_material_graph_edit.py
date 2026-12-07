"""clear_expressions empties a material's or material function's graph, so an in-place rebuild keeps
no dead nodes (#2673, #3634).

The engine's delete_all_material_expressions deletes while iterating the live expression array
and so skips every other node. The fake library below hands out that live array, the worst case
for any caller that iterates it while deleting.
"""
import importlib
from pathlib import Path
import sys
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"


class _Node:
    def __init__(self, cls):
        self.cls = cls
        self.props = {}
        self.links = {}

    def set_editor_property(self, name, value, notify_mode="DEFAULT"):
        self.props[name] = value

    def get_editor_property(self, name):
        return self.props[name]


class _Input(_Node):
    def __init__(self, name=None):
        super().__init__("Input")
        if name:
            self.props["input_name"] = name


class _Output(_Node):
    def __init__(self, name=None):
        super().__init__("Output")
        if name:
            self.props["output_name"] = name


class _Function:
    def __init__(self, expressions):
        self.expressions = expressions


class _LiveArrayEditing:
    @staticmethod
    def get_material_expressions(material):
        return material.expressions

    @staticmethod
    def delete_material_expression(material, expression):
        material.expressions.remove(expression)

    @staticmethod
    def get_material_function_expressions(function):
        return function.expressions

    @staticmethod
    def delete_material_expression_in_function(function, expression):
        function.expressions.remove(expression)

    @staticmethod
    def create_material_expression_in_function(function, cls, x, y):
        node = cls()
        function.expressions.append(node)
        return node

    @staticmethod
    def create_material_expression(material, cls):
        node = _Node(cls)
        material.expressions.append(node)
        return node

    @staticmethod
    def connect_material_expressions(source, output, target, pin):
        if target.cls == "Custom" and pin not in [i.props["input_name"] for i in target.props["inputs"]]:
            return False
        if source.cls == "Custom" and output and output not in [
                o.props["output_name"] for o in source.props.get("additional_outputs", [])]:
            return False
        target.links[pin] = (source, output)
        return True


class _GraphEditTest(unittest.TestCase):
    def setUp(self):
        engine = ModuleType("unreal")
        engine.MaterialEditingLibrary = _LiveArrayEditing
        engine.MaterialFunction = _Function
        engine.MaterialExpressionCustom = "Custom"
        engine.MaterialExpressionComponentMask = "Mask"
        engine.MaterialExpressionFunctionInput = _Input
        engine.MaterialExpressionFunctionOutput = _Output
        engine.CustomInput = engine.CustomOutput = lambda: _Node("Pin")
        engine.CustomMaterialOutputType = SimpleNamespace(CMOT_FLOAT1="float1", CMOT_FLOAT3="float3")
        engine.PropertyAccessChangeNotifyMode = SimpleNamespace(NEVER="NEVER")
        modules = patch.dict(sys.modules, {"unreal": engine})
        modules.start()
        self.addCleanup(modules.stop)
        sys.modules.pop("material_graph_edit", None)
        sys.path.insert(0, str(TOOLS))
        self.addCleanup(sys.path.remove, str(TOOLS))
        self.graph_edit = importlib.import_module("material_graph_edit")


class ClearExpressionsTests(_GraphEditTest):
    def test_every_expression_is_deleted(self):
        material = SimpleNamespace(expressions=[object() for _ in range(7)])
        self.graph_edit.clear_expressions(material)
        self.assertEqual(material.expressions, [])

    def test_an_empty_graph_stays_empty(self):
        material = SimpleNamespace(expressions=[])
        self.graph_edit.clear_expressions(material)
        self.assertEqual(material.expressions, [])

    def test_every_expression_of_a_material_function_is_deleted(self):
        function = _Function([object() for _ in range(7)])
        self.graph_edit.clear_expressions(function)
        self.assertEqual(function.expressions, [])


class FunctionInterfaceTests(_GraphEditTest):
    """A rebuilt function keeps its pin nodes, which its callers are bound to (#3984)."""

    def test_a_rebuild_keeps_the_saved_pins_and_replaces_the_rest(self):
        colour, roughness, result = _Input("BaseColor"), _Input("Roughness"), _Output("BaseColor")
        body = _Node("Custom")
        function = _Function([colour, body, roughness, result])
        interface = self.graph_edit.FunctionInterface(function)
        self.assertNotIn(body, function.expressions)
        self.assertIs(interface.input("BaseColor", "vector3", 0, 0), colour)
        self.assertIs(interface.input("Roughness", "scalar", 0, 0), roughness)
        self.assertIs(interface.output("BaseColor", 0, 0), result)
        interface.finish()
        self.assertEqual(function.expressions, [colour, roughness, result])
        self.assertEqual(colour.props["input_type"], "vector3")

    def test_a_kept_input_loses_its_old_preview_default(self):
        sky = _Input("SkyOpen")
        sky.props["use_preview_value_as_default"] = True
        interface = self.graph_edit.FunctionInterface(_Function([sky]))
        interface.input("SkyOpen", "scalar", 0, 0)
        self.assertFalse(sky.props["use_preview_value_as_default"])

    def test_a_new_pin_is_created_and_an_undeclared_one_is_deleted(self):
        old, duplicate = _Input("Retired"), _Input("Kept")
        kept = _Input("Kept")
        function = _Function([kept, old, duplicate])
        interface = self.graph_edit.FunctionInterface(function)
        self.assertIs(interface.input("Kept", "scalar", 0, 0), kept)
        added = interface.input("Added", "scalar", 0, 0)
        self.assertNotIn(added, (kept, old, duplicate))
        interface.finish()
        self.assertEqual(function.expressions, [kept, added])


class SurfaceNodeTests(_GraphEditTest):
    """One Custom node evaluates a surface body once for every property it feeds (#2542, #2697)."""

    def test_one_node_returns_the_first_output_and_carries_the_rest(self):
        material = SimpleNamespace(expressions=[])
        uv, vertex = _Node("UV"), _Node("Vertex")
        nodes = self.graph_edit.surface_node(material, "float3 Colour=1; float Roughness=.5;",
                                             {"UV": uv, "Vertex": (vertex, "A")},
                                             (("Colour", 3), ("Normal", 3), ("Roughness", 1)))
        customs = [n for n in material.expressions if n.cls == "Custom"]
        self.assertEqual(len(customs), 1)
        custom = customs[0]
        self.assertIs(nodes["Colour"], custom)
        self.assertEqual(custom.props["output_type"], "float3")
        self.assertEqual([(o.props["output_name"], o.props["output_type"])
                          for o in custom.props["additional_outputs"]],
                         [("MkOutNormal", "float3"), ("MkOutRoughness", "float1")])
        self.assertTrue(custom.props["code"].endswith(
            "\nMkOutNormal=Normal;MkOutRoughness=Roughness;return Colour;"))
        self.assertEqual(custom.links, {"UV": (uv, ""), "Vertex": (vertex, "A")})
        # Each other property reads its own mask of the matching output, at its width.
        for name, channels in (("Normal", {"r", "g", "b"}), ("Roughness", {"r"})):
            mask = nodes[name]
            self.assertEqual(mask.cls, "Mask")
            self.assertEqual(mask.links, {"": (custom, "MkOut" + name)})
            # Set explicitly: the engine's new mask defaults to R and G.
            self.assertEqual({c for c in "rgba" if mask.props[c]}, channels)

    def test_an_input_that_does_not_connect_is_an_error(self):
        material = SimpleNamespace(expressions=[])
        with patch.object(_LiveArrayEditing, "connect_material_expressions", return_value=False):
            with self.assertRaises(RuntimeError):
                self.graph_edit.surface_node(material, "", {"UV": _Node("UV")}, (("Colour", 3),))


if __name__ == "__main__":
    unittest.main()
