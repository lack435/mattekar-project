"""Bind a fitted outcrop's contact mask to the streamed terrain for a PIE trial."""
import base64
from pathlib import Path
import runpy

import unreal


DIRECTORY = "/Game/_LocalArtAuditions/TundraGround"
STATE = "_mattekar_tundra_contact_binding"
EDIT = unreal.MaterialEditingLibrary


def audition_copy(source, name):
    path = DIRECTORY + "/" + name + "." + name
    obj = unreal.find_object(None, path)
    if obj:
        return obj
    obj = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, DIRECTORY, source)
    if not obj:
        raise RuntimeError("Could not copy " + source.get_name())
    return obj


def connect(a, output, b, pin):
    if not EDIT.connect_material_expressions(a, output, b, pin):
        raise RuntimeError("Could not bind " + b.get_name() + " " + pin)


def add_contact_mask(master, nodes, regional):
    seam = next(n for n in nodes if isinstance(n, unreal.MaterialExpressionCustom)
                and n.get_editor_property("description") == "Tundra snow-rock transition band")
    bedrock, _, absolute_xy, _ = EDIT.get_inputs_for_material_expression(master, seam)
    _, scour = EDIT.get_inputs_for_material_expression(master, bedrock)
    if not isinstance(bedrock, unreal.MaterialExpressionMax):
        raise RuntimeError("Unexpected tundra bedrock blend")
    region = EDIT.create_material_expression(master, unreal.MaterialExpressionVectorParameter)
    region.set_editor_property("parameter_name", "TundraAtlasBounds" if regional else "TundraContactRectCm")
    coords = EDIT.create_material_expression(master, unreal.MaterialExpressionCustom)
    coords.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    pins = []
    for name in (("XY", "Rect", "Scale", "Rebased", "Offset") if regional else ("XY", "Rect", "Scale")):
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    coords.set_editor_property("inputs", pins)
    # A vector parameter's default pin is RGB. Bind its alpha explicitly.
    if regional:
        offset = EDIT.create_material_expression(master, unreal.MaterialExpressionVectorParameter)
        offset.set_editor_property("parameter_name", "FrameOffset")
        rebased = EDIT.create_material_expression(master, unreal.MaterialExpressionWorldPosition)
        connect(rebased, "", coords, "Rebased")
        connect(offset, "", coords, "Offset")
        # The native streamer maintains FrameOffset on rebases. Fractions
        # clamp to the tile's black border, even outside the small contact.
        coords.set_editor_property("code", """
float2 block = floor(XY * float2(1,-1) / 19200.0);
float2 uv = (Rebased.xy + Offset.xy) * float2(1,-1) / 3200.0;
return (block - Rect.xy + clamp(uv,.5/128.0,1.0-.5/128.0))*float2(Rect.z,Scale);
""")
    else:
        coords.set_editor_property("code", "return saturate((XY-Rect.xy)*float2(Rect.z,Scale));")
    connect(absolute_xy, "", coords, "XY")
    connect(region, "RGB", coords, "Rect")
    connect(region, "A", coords, "Scale")
    mask = EDIT.create_material_expression(master, unreal.MaterialExpressionTextureSampleParameter2D)
    mask.set_editor_property("parameter_name", "TundraContactMask")
    mask.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/Black"))
    connect(coords, "", mask, "UVs")
    exposed = EDIT.create_material_expression(master, unreal.MaterialExpressionMax)
    connect(scour, "", exposed, "A")
    connect(mask, "R", exposed, "B")
    connect(exposed, "", bedrock, "B")


def contact_master(parent, regional=False):
    suffix = "RegionalTrial" if regional else "ContactTrial"
    master = audition_copy(parent.get_base_material(), "M_Tundra" + suffix)
    nodes = EDIT.get_material_expressions(master)
    parameters = {str(n.get_editor_property("parameter_name")): n for n in nodes
                  if isinstance(n, (unreal.MaterialExpressionTextureSampleParameter2D,
                                    unreal.MaterialExpressionScalarParameter))}
    add_mask = "TundraContactMask" not in parameters
    add_detail = regional and "TundraContactDetailUvScale" not in parameters
    if add_mask or add_detail:
        batch = runpy.run_path(str(Path(__file__).with_name("material_graph_edit.py")))["batch"]
        with batch(master) as build:
            if add_mask:
                add_contact_mask(master, nodes, regional)
            if add_detail:
                # The regional streamer copies the native MID's interpolatable
                # parameters on stream-in. Keep this feature's repeat independent.
                uv = EDIT.get_inputs_for_material_expression(master, parameters["TundraBedrockBaseColor"])[0]
                scale = EDIT.create_material_expression(master, unreal.MaterialExpressionScalarParameter)
                scale.set_editor_property("parameter_name", "TundraContactDetailUvScale")
                larger = EDIT.create_material_expression(master, unreal.MaterialExpressionMax)
                connect(parameters["TundraBedrockDetailUvScale"], "", larger, "A")
                connect(scale, "", larger, "B")
                connect(larger, "", uv, "B")
        if build.errors:
            raise RuntimeError("Tundra contact graph: " + str(build.errors))
    return master


def contact_variant(parent, regional=False):
    # Use the matching quality tier's tundra permutation. Its original mask,
    # ground channels and downstream weather response still own the terrain.
    if "_Common_" in parent.get_name():
        parent = unreal.load_asset(parent.get_path_name().replace("_Common_", "_NoVolcanic_"))
    if not parent:
        raise RuntimeError("Missing tundra terrain tier")
    master = contact_master(parent, regional)
    suffix = "RegionalTrial" if regional else "ContactTrial"
    tier = audition_copy(parent, parent.get_name() + "_Tundra" + suffix)
    if tier.get_editor_property("parent") != master:
        EDIT.set_material_instance_parent(tier, master)
        EDIT.update_material_instance(tier)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(tier)
    if errors:
        raise RuntimeError("Tundra terrain shader: " + str(errors))
    return tier


def terrain_component(world, word):
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    bx, by = divmod(word, 256)
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        position = actor.get_actor_location()
        if (abs(position.x + origin.x - bx*19200) > 1 or
                abs(position.y + origin.y + by*19200) > 1):
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            material = component.get_material(0)
            if material and material.get_base_material().get_name() in (
                    "M_AcTerrainSplat", "M_TundraContactTrial"):
                return component
    raise RuntimeError(f"Terrain for {word:04X} is not streamed")


def restore():
    binding = getattr(unreal, STATE, None)
    if binding:
        path, original, trial = binding
        component = unreal.find_object(None, path)
        if component and component.get_material(0) == trial:
            component.set_material(0, original)
        delattr(unreal, STATE)


def apply(world, manifest):
    if not manifest.get("ground"):
        restore()
        return
    component = terrain_component(world, manifest["landblock"])
    original = component.get_material(0)
    last = getattr(unreal, STATE, None)
    if last and last[0] == component.get_path_name() and last[2] == original:
        original = last[1]
    parent = contact_variant(original.get_editor_property("parent"))
    ground = manifest["ground"]
    mask = unreal.RenderingLibrary.import_buffer_as_texture2d(world, base64.b64decode(ground["png"]))
    if not mask or not mask.get_editor_property("srgb"):
        raise RuntimeError("Expected an sRGB contact mask")
    mid = unreal.MaterialLibrary.create_dynamic_material_instance(world, parent)
    mid.copy_parameter_overrides(original)
    if "_Common_" in original.get_editor_property("parent").get_name():
        # The fitted slate and its newly exposed ground share a 1.45 m repeat.
        # Existing corner geology keeps the tier's own mapping.
        mid.set_scalar_parameter_value("TundraBedrockDetailUvScale", 1/145)
    mid.set_texture_parameter_value("TundraContactMask", mask)
    mid.set_vector_parameter_value("TundraContactRectCm", unreal.LinearColor(*ground["origin_scale_cm"]))
    if mid.get_texture_parameter_value("TundraContactMask") != mask:
        raise RuntimeError("Terrain tier did not bind the fitted contact mask")
    restore()
    component.set_material(0, mid)
    setattr(unreal, STATE, (component.get_path_name(), original, mid))
