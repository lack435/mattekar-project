"""Build M_RynthShape, the material RynthLink's 3D shapes draw with (#8335).

Rynth's own D3D9 renderer blends a shape's ARGB over the gamma-space framebuffer as given. This
master draws in the after-motion-blur pass, which r.Translucency.AfterMotionBlur.Display depth
tests and composes onto the tonemapped, display-encoded image, so the vertex colour (the ARGB's
bytes, unconverted) lands there as Rynth drew it: the emissive divides out the View.PreExposure the base
pass multiplies back in, and nothing applies the tone curve or fog.

That pass draws without the temporal jitter the scene depth it tests against was drawn with, so the
depth under a shape is off by up to half a pixel. Rynth lifts a shape only 0.15 to 0.2 m off the
ground, less than that far away, and the shape flickered (#9461): the vertices are raised by
LIFT_PIXELS pixels at their distance.

Run inside the editor: py ue/Tools/build_rynth_shape_material.py (or through the editor's Python).
"""

import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_graph_edit import batch, quiet, clear_expressions


MATERIAL_DIR = "/Game/Mattekar/RuntimeContent"
NAME = "M_RynthShape"
# Half a pixel clears the jitter on level ground; the rest is for slopes, where less of a lift is off the face.
LIFT_PIXELS = 1.5


def build():
    path = f"{MATERIAL_DIR}/{NAME}.{NAME}"
    material = unreal.load_asset(path)
    if material is not None and not isinstance(material, unreal.Material):
        raise RuntimeError(f"{path} exists but is not a Material")
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew())
    else:
        clear_expressions(material)
    if material is None:
        raise RuntimeError(f"could not create {path}")
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(material):
        color = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor, -600, 0)
        exposure = editing.create_material_expression(material, unreal.MaterialExpressionCustom, -600, 200)
        exposure.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        exposure.set_editor_property("inputs", [])
        exposure.set_editor_property("code", "return View.OneOverPreExposure;")
        display = editing.create_material_expression(material, unreal.MaterialExpressionMultiply, -300, 0)
        for source, output, target, target_input in (
                (color, "", display, "A"), (exposure, "", display, "B")):
            if not editing.connect_material_expressions(source, output, target, target_input):
                raise RuntimeError(f"could not connect to {target_input}")
        if not editing.connect_material_property(display, "", prop.MP_EMISSIVE_COLOR):
            raise RuntimeError("could not connect the emissive colour")
        if not editing.connect_material_property(color, "A", prop.MP_OPACITY):
            raise RuntimeError("could not connect the opacity")
        position = editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition, -900, 400)
        quiet(position, "world_position_shader_offset",
              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        camera = editing.create_material_expression(material, unreal.MaterialExpressionCameraPositionWS, -900, 550)
        distance = editing.create_material_expression(material, unreal.MaterialExpressionDistance, -600, 450)
        lift = editing.create_material_expression(material, unreal.MaterialExpressionCustom, -300, 450)
        lift.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        view_distance = unreal.CustomInput()
        view_distance.set_editor_property("input_name", "ViewDistance")
        lift.set_editor_property("inputs", [view_distance])
        lift.set_editor_property("code", (
            "// A pixel's width in the world at this distance: the view's width there over its pixels.\n"
            "float pixelWidth = 2.0 * ViewDistance * View.ViewSizeAndInvSize.z / View.ViewToClip[0][0];\n"
            f"return float3(0.0, 0.0, {LIFT_PIXELS} * pixelWidth);"))
        for source, target, target_input in (
                (position, distance, "A"), (camera, distance, "B"), (distance, lift, "ViewDistance")):
            if not editing.connect_material_expressions(source, "", target, target_input):
                raise RuntimeError(f"could not connect to {target_input}")
        if not editing.connect_material_property(lift, "", prop.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError("could not connect the world position offset")
        quiet(material, "blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, "two_sided", False)  # the shapes carry both windings (AcRynthWorldGeometry)
        quiet(material, "translucency_pass", unreal.MaterialTranslucencyPass.MTP_AFTER_MOTION_BLUR)
        quiet(material, "use_translucency_vertex_fog", False)
        quiet(material, "used_with_static_lighting", False)
    if not unreal.EditorAssetLibrary.save_asset(path, only_if_is_dirty=False):
        raise RuntimeError(f"could not save {path}")
    unreal.log(f"[rynth_shape] built {path}")


if __name__ == "__main__":
    build()
