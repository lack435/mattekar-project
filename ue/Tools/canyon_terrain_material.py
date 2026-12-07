"""Compose the canyon study into a private copy of the streamed terrain shader."""
import runpy
from pathlib import Path

import unreal as u


def terrain_variants(scene):
    editing = u.MaterialEditingLibrary
    prop = u.MaterialProperty
    clone = u.AcRegionalScenerySubsystem.duplicate_study_material
    runtime = "/Game/Mattekar/RuntimeContent"
    master = u.load_asset(runtime + "/M_AcTerrainSplat")
    terrain = clone(master)
    batch = runpy.run_path(str(Path(__file__).with_name("material_graph_edit.py")))["batch"]

    def wire(source, output, target, pin):
        if not editing.connect_material_expressions(source, output, target, pin):
            raise ValueError(f"Could not connect {source} to {target}.{pin}")

    def blend(target, pin, color, weight):
        names = list(editing.get_material_expression_input_names(target))
        source = editing.get_inputs_for_material_expression(terrain, target)[names.index(pin)]
        output = editing.get_input_node_output_name_for_material_expression(target, source)
        lerp = editing.create_material_expression(terrain, u.MaterialExpressionLinearInterpolate)
        wire(source, output or "", lerp, "A")
        wire(color, "", lerp, "B")
        wire(weight, "", lerp, "Alpha")
        wire(lerp, "", target, pin)

    with batch(terrain) as build:
        for node in editing.get_material_expressions(terrain):
            if isinstance(node, u.MaterialExpressionStaticSwitchParameter) and str(
                    node.get_editor_property("parameter_name")) in ("VolcanicLayerEnabled", "TundraCompositionEnabled"):
                node.set_editor_property("default_value", False)
        root = editing.get_material_property_input_node(terrain, prop.MP_BASE_COLOR)
        native_normal = editing.get_material_property_input_node(terrain, prop.MP_NORMAL)
        weather, = [node for node in editing.get_material_expressions(terrain)
                    if isinstance(node, u.MaterialExpressionMaterialFunctionCall)
                    and "SurfaceWeather" in str(node.get_editor_property("material_function"))]
        color, normal, weight = scene.recipe["build_ground_graph"](terrain, integrate=True)
        blend(root, "False", color, weight)
        blend(weather, "BaseColor", color, weight)
        tangent = editing.create_material_expression(terrain, u.MaterialExpressionTransform)
        tangent.set_editor_property("transform_source_type",
                                    u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        tangent.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
        wire(normal, "", tangent, "")
        # Retain the terrain's weather normal at full regional coverage, too.
        slope = editing.create_material_expression(terrain, u.MaterialExpressionCustom)
        inputs = []
        for name in ("Native", "Canyon", "Weight"):
            item = u.CustomInput()
            item.set_editor_property("input_name", name)
            inputs.append(item)
        slope.set_editor_property("inputs", inputs)
        slope.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
        slope.set_editor_property("code", "return normalize(Native + Weight*(Canyon-float3(0,0,1)));")
        wire(native_normal, "", slope, "Native")
        wire(tangent, "", slope, "Canyon")
        wire(weight, "", slope, "Weight")
        assert editing.connect_material_property(slope, "", prop.MP_NORMAL)
    if build.errors:
        raise ValueError(build.errors)
    packager = getattr(scene, "packager", None)
    if packager:
        terrain = packager.material(terrain,scene.path.name+"/M_Terrain")
    variants = {}
    for tier in ("Off", "Low", "High", "Ultra"):
        original = u.load_asset(f"{runtime}/SurfaceShaderVariants/MI_AcSurfaceTerrain_Common_{tier}")
        if original and original.get_editor_property("parent") == master:
            variant = clone(original)
            editing.set_material_instance_parent(variant, terrain)
            variants[original] = (packager.save_copy(variant,scene.path.name+"/MI_Terrain_"+tier)
                                  if packager else variant)
    return variants
