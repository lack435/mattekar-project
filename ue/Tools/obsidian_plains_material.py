"""Compose the dry obsidian terrain surface into the native terrain weather path."""
import unreal
import precision_field

from holtburg_ground_material import find_node
from material_graph_edit import quiet, surface_node, surface_tail
from surface_weather_graph import property_source
from obsidian_ground_surface import ground_code, bind_fragments, compose_caldera


EDIT = unreal.MaterialEditingLibrary
DESCRIPTION = "Dry obsidian plains glass and fracture joints"
OUTPUTS = (("Color", 3), ("Normal", 3), ("Roughness", 1), ("Coverage", 1),
           ("NormalCoverage", 1), ("Reflectance", 1))


def connect(source, pin, destination, name):
    if not EDIT.connect_material_expressions(source, pin, destination, name):
        raise RuntimeError(f"Could not connect {pin} to {destination.get_name()}.{name}")


def inputs(material, node):
    names = EDIT.get_material_expression_input_names(node)
    sources = EDIT.get_inputs_for_material_expression(material, node)
    return {str(name): source for name, source in zip(names, sources)}


def compose(material):
    code = ground_code()
    nodes = list(EDIT.get_material_expressions(material))
    previous = next((n for n in nodes if isinstance(n, unreal.MaterialExpressionCustom)
                     and n.get_editor_property("description") == DESCRIPTION), None)
    if previous:
        fragments = bind_fragments(material, previous)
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
