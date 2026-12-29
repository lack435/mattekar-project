"""Compose the dry obsidian terrain surface into the native terrain weather path."""
import unreal
import precision_field

from holtburg_ground_material import find_node
from material_graph_edit import quiet, surface_node, surface_tail
from surface_weather_graph import property_source
from obsidian_ground_surface import CALDERA, LAYER_INPUT, ground_code, bind_fragments, compose_caldera


EDIT = unreal.MaterialEditingLibrary
DESCRIPTION = "Dry obsidian plains glass and fracture joints"
OUTPUTS = (("Color", 3), ("Normal", 3), ("Roughness", 1), ("Coverage", 1),
           ("NormalCoverage", 1), ("Reflectance", 1))
LAYER_SWITCH = "ObsidianLayerEnabled"
GROUND_START = "uint atlasWidth, atlasHeight;"


def connect(source, pin, destination, name):
    if not EDIT.connect_material_expressions(source, pin, destination, name):
        raise RuntimeError(f"Could not connect {pin} to {destination.get_name()}.{name}")


def inputs(material, node):
    names = EDIT.get_material_expression_input_names(node)
    sources = EDIT.get_inputs_for_material_expression(material, node)
    return {str(name): source for name, source in zip(names, sources)}


def bind_layer_gate(material, node):
    """Give the plains surface a static on/off input. Off compiles it out of a regional variant."""
    if inputs(material, node).get(LAYER_INPUT):
        return False
    gate = EDIT.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter)
    quiet(gate, "parameter_name", LAYER_SWITCH)
    quiet(gate, "default_value", True)
    for pin, value in (("True", 1.0), ("False", 0.0)):
        constant = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(constant, "r", value)
        connect(constant, "", gate, pin)
    entry = unreal.CustomInput()
    entry.set_editor_property("input_name", LAYER_INPUT)
    quiet(node, "inputs", [*node.get_editor_property("inputs"), entry])
    connect(gate, "", node, LAYER_INPUT)
    return True


def gate_saved_layer(material):
    """Add the gate to a saved terrain master, keeping any regional code in front of the plains."""
    node = next(n for n in EDIT.get_material_expressions(material)
                if isinstance(n, unreal.MaterialExpressionCustom)
                and n.get_editor_property("description") == DESCRIPTION)
    code = node.get_editor_property("code")
    ungated = "if(atlasWidth!=1024){"
    if LAYER_INPUT not in code:
        if code.count(ungated) != 1:
            raise RuntimeError(f"{material.get_name()}: cannot find the obsidian atlas check")
        quiet(node, "code", code.replace(ungated, f"if({LAYER_INPUT}<.5||atlasWidth!=1024){{"))
    return bind_layer_gate(material, node)


def roll_saved_loops(material):
    """Give a saved terrain master the real loops its obsidian sources have now (#9989). An unrolled search is
    written out once per step, and the driver compiles every copy."""
    for node in EDIT.get_material_expressions(material):
        if (isinstance(node, unreal.MaterialExpressionCustom)
                and node.get_editor_property("description") in (DESCRIPTION, CALDERA)):
            code = str(node.get_editor_property("code"))
            head, start, ground = code.partition(GROUND_START)  # regional code stands in front of the plains
            if not start:
                raise RuntimeError(f"{material.get_name()}: cannot find the obsidian ground code")
            quiet(node, "code", head + start + ground.replace("[unroll]", "[loop]"))


def compose(material):
    code = ground_code()
    nodes = list(EDIT.get_material_expressions(material))
    previous = next((n for n in nodes if isinstance(n, unreal.MaterialExpressionCustom)
                     and n.get_editor_property("description") == DESCRIPTION), None)
    if previous:
        fragments = bind_fragments(material, previous)
        bind_layer_gate(material, previous)
        quiet(previous, "code", code + "\n" + surface_tail(OUTPUTS))
        compose_caldera(material, previous, fragments)
        return

    town = find_node(material)
    ground = inputs(material, town)
    volcanic = ground.get("VolcanicActive")
    if volcanic is None:
        volcanic = next((n for n in nodes if isinstance(n, unreal.MaterialExpressionScalarParameter)
                         and str(n.get_editor_property("parameter_name")) == "VolcanicGroundStrength"), None)
    if volcanic is None:
        # The streamer supplies this gate even when rebuilding without the optional caldera art.
        volcanic = EDIT.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        volcanic.set_editor_property("parameter_name", "VolcanicGroundStrength")
        volcanic.set_editor_property("default_value", 0.0)
    bindings = {key: ground[key] for key in ("BaseType", "OverType", "OverWeight", "Strength")}
    bindings["WorldCm"] = precision_field.add_world_position_cm(
        lambda cls, x, y: EDIT.create_material_expression(material, cls, x, y),
        "/Game/Mattekar/RuntimeContent/MPC_AcWorld", 1800, 3500)
    bindings.update(Volcanic=volcanic, Road=ground["RoadWeight"], RoadCoverage=ground["RoadCoverage"],
                    Wear=ground["GeneratedWear"],
                    IncomingColor=town, IncomingNormal=(town, "TownNormal"),
                    IncomingRoughness=(town, "TownRoughness"), IncomingCoverage=(town, "TownMask"),
                    IncomingNormalCoverage=(town, "CommonNormalMask"))
    surface = surface_node(material, code, bindings, OUTPUTS)
    bind_layer_gate(material, surface["Color"])
    surface["Color"].set_editor_property("description", DESCRIPTION)
    fragments = bind_fragments(material, surface["Color"])
    compose_caldera(material, surface["Color"], fragments)
    # Color goes through the water palette and surface weather. Roughness and
    # normals use the same existing snow, rain and quality switches as town turf.
    for node in nodes:
        if node == town:
            continue
        ports = [key for key, source in inputs(material, node).items() if source == town]
        if not ports:
            continue
        if set(ports) == {"B", "Alpha"}:
            outputs = {"B": "Roughness", "Alpha": "Coverage"}
        elif set(ports) == {"Town", "Common"}:
            outputs = {"Town": "Normal", "Common": "NormalCoverage"}
        elif len(ports) == 1 and ports[0] == "A":
            outputs = {"A": "Color"}
        else:
            raise RuntimeError(f"Unrecognized terrain ground connection: {node.get_name()} {ports}")
        for port, output in outputs.items():
            connect(surface[output], "", node, port)
    # Dry glass has a dielectric reflection even with no rain. Snow keeps its
    # own specular. The existing weather output wins whenever it is stronger.
    prop = unreal.MaterialProperty.MP_SPECULAR
    original = property_source(material, prop)
    if original:
        normal_stack = next((n for n in nodes if isinstance(n, unreal.MaterialExpressionCustom)
                             and {"Town", "Common", "Snow"} <= inputs(material, n).keys()), None)
        if normal_stack:
            maximum = EDIT.create_material_expression(material, unreal.MaterialExpressionCustom)
            pins = []
            for key in ("Weather", "Glass", "Snow"):
                entry = unreal.CustomInput()
                entry.set_editor_property("input_name", key)
                pins.append(entry)
            quiet(maximum, "inputs", pins)
            quiet(maximum, "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            quiet(maximum, "code", "return max(Weather,Glass*(1-saturate(Snow*4.55)));")
            connect(original, "", maximum, "Weather")
            connect(surface["Reflectance"], "", maximum, "Glass")
            connect(inputs(material, normal_stack)["Snow"], "", maximum, "Snow")
            if not EDIT.connect_material_property(maximum, "", prop):
                raise RuntimeError("Could not bind obsidian reflectance")
