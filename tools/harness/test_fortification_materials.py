"""Material graphs compile once, complete; fort finishes are never rebuilt in PIE.

A fake engine models the hazard (#2522): a notified edit to an expression recompiles its
material from whatever graph exists, so a compile after an output is connected but
before the last pin is wired is a partial-graph compile (the missing-input warnings and
the live-scene render-state churn that preceded the GPU hang). While a batch defers the
material's recompile, as the engine does for its preview material, an expression edit
compiles nothing; an edit to the material itself still compiles (#2547). The real shared
weather graph runs against it.
"""
import importlib
from pathlib import Path
import sys
import tempfile
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"
NEVER = "NEVER"


class _Enum:
    def __getattr__(self, name):
        return name


class FakeMaterial:
    def __init__(self):
        self.expressions = []
        self.outputs = {}
        self.output_pins = {}
        self.props = {}
        self.compiles = []
        self.defers = False

    def compile(self, cause):
        missing = [(node.desc(), pin) for node in self.expressions
                   for pin in node.pins() if pin not in node.links]
        self.compiles.append(dict(cause=cause, partial=bool(self.outputs), missing=missing))

    def set_editor_property(self, name, value, notify_mode="DEFAULT"):
        self.props[name] = value
        if notify_mode != NEVER:
            self.compile("notify:" + name)

    def get_editor_property(self, name):
        return self.props.get(name, False)


class FakeExpression:
    def __init__(self, material):
        self.material = material
        self.props = {}
        self.links = {}
        self.link_pins = {}

    def set_editor_property(self, name, value, notify_mode="DEFAULT"):
        self.props[name] = value
        if notify_mode != NEVER and not self.material.defers:
            self.material.compile("notify:" + name)

    def get_editor_property(self, name):
        if name.startswith("material_expression_editor_"):
            return self.props.get(name, 0)
        return self.props.get(name, [] if name == "inputs" else "")

    def pins(self):
        return [pin.get_editor_property("input_name") for pin in self.props.get("inputs", [])]

    def desc(self):
        return type(self).__name__ + ":" + str(self.props.get("description", ""))


class FakeCustomInput:
    def __init__(self):
        self.props = {}

    def set_editor_property(self, name, value):
        self.props[name] = value

    def get_editor_property(self, name):
        return self.props[name]


class FakeEditing:
    @staticmethod
    def create_material_expression(material, cls, *position):
        node = cls(material)
        material.expressions.append(node)
        return node

    @staticmethod
    def connect_material_expressions(source, output, target, pin):
        if pin and isinstance(target, FakeUnreal.MaterialExpressionCustom) and pin not in target.pins():
            return False
        target.links[pin] = source
        target.link_pins[pin] = output
        return True

    @staticmethod
    def connect_material_property(node, output, prop):
        node.material.outputs[prop] = node
        node.material.output_pins[prop] = output
        return True

    @staticmethod
    def get_material_property_input_node(material, prop):
        return material.outputs.get(prop)

    @staticmethod
    def get_material_property_input_node_output_name(material, prop):
        return material.output_pins.get(prop, "")

    @staticmethod
    def get_material_expressions(material):
        return list(material.expressions)

    @staticmethod
    def recompile_material(material):
        # Like RecompileMaterial: returns the compiler's error messages.
        material.compile("recompile")
        return [f"Missing {node} input {pin}" for node, pin in material.compiles[-1]["missing"]]


def _set_defers_graph_recompile(material, defer):
    previous, material.defers = material.defers, defer
    return previous


class FakeUnreal(ModuleType):
    MaterialExpressionCustom = type("MaterialExpressionCustom", (FakeExpression,), {})

    def __init__(self):
        super().__init__("unreal")
        self.game_world = None
        self.created = []
        self.MaterialEditingLibrary = FakeEditing
        self.AcMaterialGraphBuild = SimpleNamespace(
            set_defers_graph_recompile=_set_defers_graph_recompile)
        self.CustomInput = FakeCustomInput
        self.CustomOutput = FakeCustomInput
        self.Material = FakeMaterial
        self.UnrealEditorSubsystem = object
        self.SystemLibrary = SimpleNamespace(is_valid=lambda obj: obj is not None)
        self.PropertyAccessChangeNotifyMode = SimpleNamespace(NEVER=NEVER)
        self.load_asset = lambda path: SimpleNamespace(path=path)
        self.LinearColor = lambda *channels: tuple(channels)

    def __getattr__(self, name):
        if not name.startswith("MaterialExpression"):
            if name[:1].isupper():
                # Enum namespaces (MaterialProperty, MaterialSamplerType, ...).
                setattr(self, name, _Enum())
                return getattr(self, name)
            raise AttributeError(name)
        cls = type(name, (FakeExpression,), {})
        setattr(self, name, cls)
        return cls

    def new_object(self, cls):
        made = cls()
        self.created.append(made)
        return made

    def get_editor_subsystem(self, cls):
        return SimpleNamespace(get_game_world=lambda: self.game_world)


class FortificationMaterialTests(unittest.TestCase):
    def setUp(self):
        self.engine = FakeUnreal()
        stubs = {
            "unreal": self.engine,
            "import_cottage_props": SimpleNamespace(require=None, promote=None, save=None),
            "fortification_banner_material": SimpleNamespace(build=None),
        }
        modules = patch.dict(sys.modules, stubs)
        modules.start()
        self.addCleanup(modules.stop)
        for name in ("material_graph_edit", "surface_weather_graph", "preview_holtburg_tavern_patch",
                     "fortification_weather", "fortification_materials", "authored_roof_weather"):
            sys.modules.pop(name, None)
        sys.path.insert(0, str(TOOLS))
        self.addCleanup(sys.path.remove, str(TOOLS))
        self.finishes = importlib.import_module("fortification_materials")
        self.tavern = sys.modules["preview_holtburg_tavern_patch"]
        self.weather = sys.modules["surface_weather_graph"]
        self.graph_edit = sys.modules["material_graph_edit"]

        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.source = Path(directory.name)
        (self.source / "wall-surface.hlsl").write_text(
            "float role=floor(UV.x+.0001); float3 N=normalize(cross(ddy(P),ddx(P)));",
            encoding="ascii")
        (self.source / "wall-runoff.hlsl").write_text("return 0;", encoding="ascii")
        texture = SimpleNamespace(get_path_name=lambda: "/Game/T_CleftStone")
        self.textures = {"stone": {"base": texture}}

    def assert_compiled_once_complete(self, material):
        partial = [event for event in material.compiles if event["partial"]]
        self.assertEqual([event["cause"] for event in partial], ["recompile"], partial)
        self.assertIs(material.compiles[-1], partial[0])
        self.assertEqual(partial[0]["missing"], [])

    def test_weathered_finish_compiles_once_with_every_pin_wired(self):
        material = self.finishes.surface(self.source, self.textures, 2, False)
        self.assert_compiled_once_complete(material)
        descriptions = [node.props.get("description") for node in material.expressions]
        self.assertIn("Fort gravity-steered wall and timber runoff", descriptions)

    def test_sheltered_finish_compiles_once_with_every_pin_wired(self):
        self.assert_compiled_once_complete(self.finishes.surface(self.source, self.textures, 4, True))

    def test_mesh_coordinates_follow_each_placed_instance(self):
        # #2531: Local space is the primitive's, so instanced copies of a fort piece
        # shared one stone field; the Model input must be the placed instance's frame.
        material = self.finishes.surface(self.source, self.textures, 0, False)
        models = {node.links.get("Model") for node in material.expressions
                  if isinstance(node, self.engine.MaterialExpressionCustom) and "Model" in node.links}
        self.assertEqual(len(models), 1)
        model = models.pop()
        if isinstance(model, self.engine.MaterialExpressionVertexInterpolator):
            model = model.links[""]  # interpolated when the shader reads Model
        self.assertEqual(model.props["transform_source_type"], "TRANSFORMPOSSOURCE_WORLD")
        self.assertEqual(model.props["transform_type"], "TRANSFORMPOSSOURCE_INSTANCE")
        self.assertIsInstance(model.links[""], self.engine.MaterialExpressionWorldPosition)

    def test_local_is_interpolated_only_for_a_shader_that_reads_it(self):
        # Every bound input is compiled, so an unread interpolated Local would spend three of
        # the 16 interpolator scalars a vertex-animated material (grounded foliage) needs.
        def local_source(code):
            material = self.tavern.material(self.textures, None, 0, shader_code=code)
            surface = next(node for node in material.expressions
                           if isinstance(node, self.engine.MaterialExpressionCustom) and "Local" in node.links)
            return surface.links["Local"]
        reads = local_source("float3 G=normalize(cross(ddx(Local),ddy(Local)));")
        self.assertIsInstance(reads, self.engine.MaterialExpressionVertexInterpolator)
        self.assertIsInstance(local_source("float3 Colour=Vertex.rgb;"),
                              self.engine.MaterialExpressionSubtract)

    def test_tavern_material_still_compiles_itself_once(self):
        material = self.tavern.material(self.textures, self.source / "wall-surface.hlsl", 0)
        self.assert_compiled_once_complete(material)

    def test_weathered_finish_evaluates_its_surface_body_once(self):
        # #2542: a Custom node per property duplicated the whole procedural body.
        material = self.finishes.surface(self.source, self.textures, 0, True)
        bodies = [node for node in material.expressions
                  if isinstance(node, self.engine.MaterialExpressionCustom)
                  and "normalize(MeshNormal)" in node.props.get("code", "")]
        self.assertEqual(len(bodies), 1)
        body = bodies[0]
        self.assertIs(material.outputs["MP_BASE_COLOR"], body)
        outputs = [out.get_editor_property("output_name") for out in body.props["additional_outputs"]]
        for prop in ("MP_NORMAL", "MP_ROUGHNESS", "MP_AMBIENT_OCCLUSION", "MP_METALLIC"):
            self.assertIs(material.outputs[prop].links[""], body, prop)
        self.assertEqual(len(outputs), 4)

    def compose_wet_only(self, material, **options):
        base = FakeEditing.create_material_expression(material, self.engine.MaterialExpressionConstant)
        self.weather.compose_wet_only(material, base, "", "/Game/MF", "/Game/MPC", "/Game/T", **options)

    def read(self, node, pin):
        """The node and output pin feeding node's input pin, looking through a reroute."""
        source, output = node.links[pin], node.link_pins[pin]
        if isinstance(source, self.engine.MaterialExpressionReroute):
            return source.links[""], source.link_pins[""]
        return source, output

    def test_authored_exterior_keeps_each_dry_channel_pin(self):
        # #3377: one Custom feeds base colour from its first output and roughness and normal from
        # named ones (the Holtburg bronze). Composing reconnected all three through its first
        # output, so the colour drove roughness and the dry normal.
        roof = importlib.import_module("authored_roof_weather")
        material = FakeMaterial()
        body = FakeEditing.create_material_expression(material, self.engine.MaterialExpressionCustom)
        for pin, prop in (("", "MP_BASE_COLOR"), ("SurfaceRoughness", "MP_ROUGHNESS"),
                          ("SurfaceNormal", "MP_NORMAL")):
            FakeEditing.connect_material_property(body, pin, prop)
        roof.compose_exterior(material, {"response": roof.STONE})
        # The owner gate blends each dry channel (A) with its wet response (B).
        self.assertEqual(self.read(material.outputs["MP_BASE_COLOR"], "A"), (body, ""))
        self.assertEqual(self.read(material.outputs["MP_ROUGHNESS"], "A"), (body, "SurfaceRoughness"))
        # A world-space normal goes to tangent space, joins the rain film, and comes back.
        combined = material.outputs["MP_NORMAL"].links[""]
        self.assertEqual(self.read(combined.links["Dry"], ""), (body, "SurfaceNormal"))

    def test_shared_weather_graph_keeps_the_base_colour_pin_when_its_tier_is_off(self):
        material = FakeMaterial()
        texture = FakeEditing.create_material_expression(
            material, self.engine.MaterialExpressionTextureSampleParameter2D)
        self.weather.compose_wet_only(material, texture, "RGB", "/Game/MF", "/Game/MPC", "/Game/T")
        self.assertEqual(self.read(material.outputs["MP_BASE_COLOR"], "False"), (texture, "RGB"))

    def test_shared_weather_graph_compiles_once_on_its_own(self):
        # A caller that does not batch still gets one compile per helper call, not one per edit.
        material = FakeMaterial()
        self.compose_wet_only(material)
        self.assertGreater(len(material.expressions), 50)
        self.assert_compiled_once_complete(material)
        self.assertFalse(material.defers)

    def test_nested_batches_compile_once_at_the_outermost_exit(self):
        material = FakeMaterial()
        with self.graph_edit.batch(material):
            self.compose_wet_only(material, allow_snow=False)
            self.weather.apply_two_sided_normal(material)
            self.assertEqual(material.compiles, [])
        self.assert_compiled_once_complete(material)
        self.assertIs(material.props["tangent_space_normal"], False)

    def test_a_failed_build_restores_the_material_without_compiling(self):
        material = FakeMaterial()
        with self.assertRaises(ValueError):
            with self.graph_edit.batch(material):
                self.compose_wet_only(material)
                raise ValueError("builder failed")
        self.assertFalse(material.defers)
        self.assertEqual(material.compiles, [])

    def test_a_batch_reports_the_errors_of_its_compile(self):
        material = FakeMaterial()
        with self.graph_edit.batch(material) as clean:
            self.compose_wet_only(material)
        self.assertEqual(clean.errors, [])
        with self.graph_edit.batch(material) as broken:
            pin = FakeCustomInput()
            pin.set_editor_property("input_name", "Unwired")
            custom = FakeEditing.create_material_expression(material, self.engine.MaterialExpressionCustom)
            custom.set_editor_property("inputs", [pin])
            with self.graph_edit.batch(material) as nested:
                pass
        self.assertEqual(nested.errors, [])
        self.assertEqual(len(broken.errors), 1)
        self.assertIn("Unwired", broken.errors[0])

    def test_an_edit_to_the_material_itself_still_compiles_inside_a_batch(self):
        # The engine defers only the expression-driven recompile; material flags set
        # inside a batch must therefore be quiet (as the shared helper's are).
        material = FakeMaterial()
        with self.graph_edit.batch(material):
            material.set_editor_property("two_sided", True)
        self.assertEqual([event["cause"] for event in material.compiles],
                         ["notify:two_sided", "recompile"])

    def test_pie_reuses_a_finish_prepared_before_play(self):
        prepared = self.finishes.surface(self.source, self.textures, 2, False)
        built, compiled = len(self.engine.created), len(prepared.compiles)
        self.engine.game_world = object()
        self.assertIs(self.finishes.surface(self.source, self.textures, 2, False), prepared)
        self.assertEqual(len(self.engine.created), built)
        self.assertEqual(len(prepared.compiles), compiled)

    def test_pie_refuses_to_build_an_unprepared_finish(self):
        self.finishes.surface(self.source, self.textures, 2, True)
        self.engine.game_world = object()
        with self.assertRaisesRegex(RuntimeError, "PIE"):
            self.finishes.surface(self.source, self.textures, 2, False)
        with self.assertRaisesRegex(RuntimeError, "PIE"):
            self.finishes.build(self.source)
        self.assertEqual(len(self.engine.created), 1)

    def test_pie_refuses_a_finish_prepared_from_older_shader_source(self):
        self.finishes.surface(self.source, self.textures, 2, False)
        (self.source / "wall-runoff.hlsl").write_text("return 1;", encoding="ascii")
        self.engine.game_world = object()
        with self.assertRaisesRegex(RuntimeError, "PIE"):
            self.finishes.surface(self.source, self.textures, 2, False)

    def test_outside_pie_a_finish_is_rebuilt_fresh(self):
        first = self.finishes.surface(self.source, self.textures, 2, False)
        second = self.finishes.surface(self.source, self.textures, 2, False)
        self.assertIsNot(first, second)


if __name__ == "__main__":
    unittest.main()
