"""Build the original portal shader from the promoted, texture-free authored source.

Run with editor Python while PIE is stopped. Native palette textures are bound only
at runtime; they are not imported or saved into this material.
"""
from pathlib import Path
import hashlib
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions

ROOT = "/Game/Mattekar/RuntimeContent/Effects/WorldPortal"


def promoted(name):
    source = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Effects/WorldPortal" / name
    manifest = json.loads(source.with_name("manifest.json").read_text(encoding="ascii"))
    if hashlib.sha256(source.read_bytes()).hexdigest() != manifest["files"][name]:
        raise RuntimeError(name + " differs from the promoted manifest")
    return source.read_text(encoding="ascii")


def build():
    code = promoted("portal.hlsl")
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    material = unreal.load_asset(ROOT + "/M_AcWorldPortal")
    if not material:
        material = tools.create_asset("M_AcWorldPortal", ROOT, unreal.Material, unreal.MaterialFactoryNew())
    library = unreal.MaterialEditingLibrary
    clear_expressions(material)

    def node(kind, **properties):
        result = library.create_material_expression(material, kind)
        for name, value in properties.items():
            result.set_editor_property(name, value)
        return result

    # The shader traces the view ray in the bound sphere's local space, so the effect
    # is fixed to the portal rather than the camera.
    world_to_local = dict(transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
                          transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
    local_pos = node(unreal.MaterialExpressionTransformPosition, **world_to_local)
    library.connect_material_expressions(node(unreal.MaterialExpressionWorldPosition), "", local_pos, "")
    local_cam = node(unreal.MaterialExpressionTransformPosition, **world_to_local)
    library.connect_material_expressions(node(unreal.MaterialExpressionCameraPositionWS), "", local_cam, "")
    scene_depth = node(unreal.MaterialExpressionSceneDepth)
    pixel_depth = node(unreal.MaterialExpressionPixelDepth)
    clock = node(unreal.MaterialExpressionTime)
    native = node(unreal.MaterialExpressionTextureObjectParameter, parameter_name="NativeColor",
                  texture=unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    gain = node(unreal.MaterialExpressionScalarParameter, parameter_name="GlowGain", default_value=1.0)
    heart = node(unreal.MaterialExpressionScalarParameter, parameter_name="HeartPhase", default_value=0.0)
    ground = node(unreal.MaterialExpressionScalarParameter, parameter_name="GroundLevel", default_value=-1.0)
    custom = node(unreal.MaterialExpressionCustom, description="Retail layered swirl with native hue",
                  code=code,
                  output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    wiring = ((local_pos, "LocalPos"), (local_cam, "LocalCam"), (scene_depth, "SceneDepth"),
              (pixel_depth, "PixelDepth"), (clock, "Clock"), (native, "NativeColor"), (gain, "GlowGain"),
              (heart, "HeartPhase"), (ground, "GroundLevel"))
    inputs = []
    for _, name in wiring:
        item = unreal.CustomInput()
        item.set_editor_property("input_name", name)
        inputs.append(item)
    custom.set_editor_property("inputs", inputs)
    outputs = []
    for name, kind in (("WarpNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                       ("Refraction", unreal.CustomMaterialOutputType.CMOT_FLOAT1)):
        item = unreal.CustomOutput()
        item.set_editor_property("output_name", name)
        item.set_editor_property("output_type", kind)
        outputs.append(item)
    custom.set_editor_property("additional_outputs", outputs)
    for source_node, name in wiring:
        library.connect_material_expressions(source_node, "", custom, name)
    rgb = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False)
    alpha = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True)
    library.connect_material_expressions(custom, "", rgb, "")
    library.connect_material_expressions(custom, "", alpha, "")
    library.connect_material_property(rgb, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    library.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    # Distortion: the shader bends a view-facing normal in the bound's local space.
    warp = node(unreal.MaterialExpressionTransform,
                transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL,
                transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    library.connect_material_expressions(custom, "WarpNormal", warp, "")
    library.connect_material_property(warp, "", unreal.MaterialProperty.MP_NORMAL)
    library.connect_material_property(custom, "Refraction", unreal.MaterialProperty.MP_REFRACTION)
    material.set_editor_property("tangent_space_normal", False)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    # Both faces rasterize; the shader keeps the entry face outside and the exit face inside.
    material.set_editor_property("two_sided", True)
    # The shader clips every layer against scene depth itself. The hardware test would
    # compare the bound's far wall instead when the camera is inside it, hiding the disc
    # behind ground and objects that are actually behind the disc.
    material.set_editor_property("disable_depth_test", True)
    material.set_editor_property("used_with_skeletal_mesh", True)
    material.set_editor_property("refraction_method", unreal.RefractionMode.RM_INDEX_OF_REFRACTION)
    # Same pass as the sky's horizon fill ring; in an earlier pass the ring composites over it.
    material.set_editor_property("translucency_pass", unreal.MaterialTranslucencyPass.MTP_AFTER_DOF)
    library.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
        raise RuntimeError("Portal material was not saved; stop PIE and rebuild")
    hidden = unreal.load_asset(ROOT + "/M_AcWorldPortalHidden")
    if not hidden:
        hidden = tools.create_asset("M_AcWorldPortalHidden", ROOT, unreal.Material, unreal.MaterialFactoryNew())
    clear_expressions(hidden)
    zero = library.create_material_expression(hidden, unreal.MaterialExpressionConstant)
    zero.set_editor_property("r", 0.0)
    library.connect_material_property(zero, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    hidden.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    hidden.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    hidden.set_editor_property("used_with_skeletal_mesh", True)
    library.recompile_material(hidden)
    if not unreal.EditorAssetLibrary.save_loaded_asset(hidden, only_if_is_dirty=False):
        raise RuntimeError("Portal hiding material was not saved")
    unreal.log("WORLD_PORTAL_MATERIAL_SAVED " + material.get_path_name())


if __name__ == "__main__":
    build()
