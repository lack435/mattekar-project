"""Save the approved oak door finishes and socket-local meshes in the Unreal editor."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from material_graph_edit import batch, quiet
import section_preserving_lods
import surface_weather_graph as weather

ASSET_ROOT = "/Game/Mattekar/Rendition/WorldArt/OakDoors"
SOURCE = Path(ue.Paths.project_dir()).resolve() / "SourceArt/Mattekar/Rendition/WorldArt/OakDoors"
LIBRARY = ue.AcHoltburgPreviewLibrary


def save(asset):
    if not asset or not ue.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save oak door asset {asset}")
    return asset


def import_door_texture(filename, asset_name, size, srgb=True):
    task = ue.AssetImportTask()
    task.filename = str(SOURCE / filename)
    task.destination_path = ASSET_ROOT
    task.destination_name = asset_name
    task.automated = True
    task.replace_existing = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture, = task.get_objects()
    texture.set_editor_property("power_of_two_mode", ue.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION)
    texture.set_editor_property("resize_during_build_x", size)
    texture.set_editor_property("resize_during_build_y", size)
    if not srgb:
        texture.set_editor_property("srgb", False)
        texture.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_MASKS)
    return save(texture)


def oak_texture():
    return import_door_texture("oak.png", "T_Oak", 1024, srgb=True)


def door_material(texture, material_name):
    mat = ue.new_object(ue.Material)
    edit = ue.MaterialEditingLibrary
    prop = ue.MaterialProperty
    scalar = ue.CustomMaterialOutputType.CMOT_FLOAT1
    vector = ue.CustomMaterialOutputType.CMOT_FLOAT3

    def node(cls):
        return edit.create_material_expression(mat, cls)

    def connect(source, pin, target, name):
        if not edit.connect_material_expressions(source, pin, target, name):
            raise RuntimeError("Could not connect oak door material input " + name)

    with batch(mat) as compilation:
        quiet(mat, "tangent_space_normal", False)
        quiet(mat, "blend_mode", ue.BlendMode.BLEND_MASKED)
        sample = node(ue.MaterialExpressionTextureSample)
        sample.texture = texture
        mask = node(ue.MaterialExpressionVertexColor)
        world = node(ue.MaterialExpressionWorldPosition)
        local = node(ue.MaterialExpressionTransformPosition)
        space = ue.MaterialPositionTransformSource
        local.set_editor_property("transform_source_type", space.TRANSFORMPOSSOURCE_WORLD)
        local.set_editor_property("transform_type", space.TRANSFORMPOSSOURCE_INSTANCE)
        connect(world, "", local, "")
        world_n = node(ue.MaterialExpressionVertexNormalWS)
        local_n = node(ue.MaterialExpressionTransform)
        local_n.set_editor_property("transform_source_type", ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        local_n.set_editor_property("transform_type", ue.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        connect(world_n, "", local_n, "")
        sources = [(sample, "RGB", "Oak"), (mask, "", "Finish"), (node(ue.MaterialExpressionTextureCoordinate), "", "UV"),
                   (mask, "A", "End"), (world, "", "World"), (world_n, "", "Normal"),
                   (local, "", "Local"), (local_n, "", "LocalNormal"),
                   (node(ue.MaterialExpressionCameraPositionWS), "", "CamPos")]
        if material_name == "M_WorkedOakLeaf":
            alb_tex = import_door_texture("worked_oak_albedo.png", "T_WorkedOak_Albedo", 4096, srgb=True)
            rel_tex = import_door_texture("worked_oak_relief.png", "T_WorkedOak_Relief", 4096, srgb=False)
            pore_tex = import_door_texture("worked_oak_pore_detail.png", "T_WorkedOak_PoreDetail", 512, srgb=False)
            oak_alb = node(ue.MaterialExpressionTextureObject)
            oak_alb.texture = alb_tex
            oak_rel = node(ue.MaterialExpressionTextureObject)
            oak_rel.texture = rel_tex
            oak_pore = node(ue.MaterialExpressionTextureObject)
            oak_pore.texture = pore_tex
            sources.append((oak_alb, "", "OakAlbedo"))
            sources.append((oak_rel, "", "OakRelief"))
            sources.append((oak_pore, "", "OakPoreDetail"))
            leaf_seed = node(ue.MaterialExpressionScalarParameter)
            leaf_seed.set_editor_property("parameter_name", "DoorLeafSeed")
            leaf_seed.set_editor_property("default_value", 0.0)
            leaf_seed.set_editor_property("use_custom_primitive_data", True)
            leaf_seed.set_editor_property("primitive_data_index", 29)
            sources.append((leaf_seed, "", "DoorLeafSeed"))
            stain = node(ue.MaterialExpressionVectorParameter)
            stain.set_editor_property("parameter_name", "WoodStain")
            stain.set_editor_property("default_value", ue.LinearColor(1.0, 1.0, 1.0, 1.0))
            iron_dark = node(ue.MaterialExpressionScalarParameter)
            iron_dark.set_editor_property("parameter_name", "IronDarken")
            iron_dark.set_editor_property("default_value", 1.0)
            iron_rough = node(ue.MaterialExpressionScalarParameter)
            iron_rough.set_editor_property("parameter_name", "IronRoughAdd")
            iron_rough.set_editor_property("default_value", 0.0)
            sources.append((stain, "", "WoodStain"))
            sources.append((iron_dark, "", "IronDarken"))
            sources.append((iron_rough, "", "IronRoughAdd"))
        shader = node(ue.MaterialExpressionCustom)
        shader.set_editor_property("output_type", vector)
        inputs = []
        for _, _, name in sources:
            item = ue.CustomInput()
            item.set_editor_property("input_name", name)
            inputs.append(item)
        shader.set_editor_property("inputs", inputs)
        outputs = [("Metal", scalar, prop.MP_METALLIC), ("Rough", scalar, prop.MP_ROUGHNESS),
                   ("Relief", vector, prop.MP_NORMAL), ("Spec", scalar, prop.MP_SPECULAR)]
        extra = []
        for name, kind, _ in outputs:
            output = ue.CustomOutput()
            output.set_editor_property("output_name", name)
            output.set_editor_property("output_type", kind)
            extra.append(output)
        shader.set_editor_property("additional_outputs", extra)
        surface = "worked_surface.hlsl" if material_name == "M_WorkedOakLeaf" else "surface.hlsl"
        prelude = (SOURCE / "timber.hlsl").read_text(encoding="ascii") if material_name == "M_ArchedOakDoor" else ""
        shader.set_editor_property("code", prelude + "\n" + (SOURCE / surface).read_text(encoding="ascii"))
        for source, pin, name in sources:
            connect(source, pin, shader, name)
        for pin, channel in [("", prop.MP_BASE_COLOR), *((name, channel) for name, _, channel in outputs)]:
            if not edit.connect_material_property(shader, pin, channel):
                raise RuntimeError("Could not bind oak door output " + pin)

        fade = node(ue.MaterialExpressionScalarParameter)
        fade.set_editor_property("parameter_name", "AcDissolve")
        coverage = node(ue.MaterialExpressionOneMinus)
        connect(fade, "", coverage, "")
        edit.connect_material_property(weather.build_dissolve_dither(mat, coverage), "", prop.MP_OPACITY_MASK)
        # Both doors hang anywhere a building does; the weather stage's coverage gate keeps a
        # sheltered one dry (issue #4591).
        root = "/Game/Mattekar/RuntimeContent"
        weather.compose_wet_only(mat, shader, "", root + "/MF_AcSurfaceWeather", root + "/MPC_AcWorld",
                                 root + "/T_AcCoverageDefault", dry_roughness_source=weather.pinned(mat, shader, "Rough"),
                                 dry_specular_source=weather.pinned(mat, shader, "Spec"))
        # Compose the tangent-space rain/runoff normal from compose_wet_only with our world-space
        # authored relief normal so dry shading stays exact while rain ripples and flow reach MP_NORMAL.
        rain_normal = edit.get_material_property_input_node(mat, prop.MP_NORMAL)
        dry_tangent = node(ue.MaterialExpressionTransform)
        dry_tangent.set_editor_property(
            "transform_source_type", ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        dry_tangent.set_editor_property(
            "transform_type", ue.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
        connect(shader, "Relief", dry_tangent, "")
        composed_normal = node(ue.MaterialExpressionCustom)
        composed_normal.set_editor_property("description", "Door relief plus rain film")
        composed_normal.set_editor_property("output_type", vector)
        composed_inputs = []
        for input_name in ("Dry", "Rain"):
            item = ue.CustomInput()
            item.set_editor_property("input_name", input_name)
            composed_inputs.append(item)
        composed_normal.set_editor_property("inputs", composed_inputs)
        composed_normal.set_editor_property("code", "return normalize(float3(Dry.xy + Rain.xy, Dry.z * Rain.z));")
        connect(dry_tangent, "", composed_normal, "Dry")
        connect(rain_normal, "", composed_normal, "Rain")
        final_world_normal = node(ue.MaterialExpressionTransform)
        final_world_normal.set_editor_property(
            "transform_source_type", ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
        final_world_normal.set_editor_property(
            "transform_type", ue.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(composed_normal, "", final_world_normal, "")
        if not edit.connect_material_property(final_world_normal, "", prop.MP_NORMAL):
            raise RuntimeError("Could not connect composed oak door normal")
    if compilation.errors:
        raise RuntimeError(str(compilation.errors))
    saved = save(LIBRARY.promote_holtburg_material(mat, ASSET_ROOT + "/" + material_name))
    errors = LIBRARY.verify_material_shader_maps(saved)
    if errors:
        raise RuntimeError(str(errors))
    return saved


def tavern_door_instance(parent):
    """Dark walnut brown stain + near-black matte iron for the tavern door (0x020019FF, 06006DF8)."""
    path = ASSET_ROOT + "/MI_WorkedOakTavern"
    if ue.EditorAssetLibrary.does_asset_exist(path):
        inst = ue.load_asset(path)
    else:
        inst = ue.AssetToolsHelpers.get_asset_tools().create_asset(
            "MI_WorkedOakTavern", ASSET_ROOT, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew()
        )
    edit = ue.MaterialEditingLibrary
    edit.set_material_instance_parent(inst, parent)
    edit.set_material_instance_vector_parameter_value(inst, "WoodStain", ue.LinearColor(0.60, 0.51, 0.40, 1.0))
    edit.set_material_instance_scalar_parameter_value(inst, "IronDarken", 0.26)
    edit.set_material_instance_scalar_parameter_value(inst, "IronRoughAdd", 0.24)
    edit.update_material_instance(inst)
    return save(inst)


def build(worked_leaf_only=False):
    if ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before rebuilding the saved door assets")
    for name, digest in json.loads((SOURCE / "provenance.json").read_text())["files"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError("Door payload checksum mismatch: " + name)
    texture = ue.load_asset(ASSET_ROOT + "/T_Oak") if worked_leaf_only else oak_texture()
    if not texture:
        raise RuntimeError("Missing shared oak texture")
    materials = {}
    for filename, bindings in (
            ("common-oak-door.json", (("SM_OakLeaf", "MI_WorkedOakTavern"), ("SM_OakFrontPull", "MI_WorkedOakTavern"),
                                      ("SM_OakBackPull", "MI_WorkedOakTavern"))),
            ("aluvian-single-door.json", (("SM_AluvianSingleLeaf", "M_WorkedOakLeaf"),)),
            ("double-oak-door.json", (("SM_ArchedLeaf", "M_WorkedOakLeaf"), ("SM_ArchStop", "M_ArchedOakDoor")))):
        parts = json.loads((SOURCE / filename).read_bytes())["parts"]
        if len(parts) != len(bindings):
            raise ValueError("Wrong socket part count in " + filename)
        for (name, finish), part in zip(bindings, parts):
            if worked_leaf_only and name != "SM_ArchedLeaf":
                continue
            if finish not in materials:
                if finish == "MI_WorkedOakTavern":
                    if "M_WorkedOakLeaf" not in materials:
                        materials["M_WorkedOakLeaf"] = door_material(texture, "M_WorkedOakLeaf")
                    materials[finish] = tavern_door_instance(materials["M_WorkedOakLeaf"])
                else:
                    materials[finish] = door_material(texture, finish)
            material = materials[finish]
            mesh = LIBRARY.create_prop_mesh(
                [ue.Vector(*v) for v in part["vertices"]], part["triangles"],
                [ue.LinearColor(*v) for v in part["colors"]], [ue.Vector2D(*v) for v in part["uvs"]],
                [ue.Vector(*v) for v in part["normals"]], material, ASSET_ROOT + "/" + name)
            if not mesh:
                raise RuntimeError("Failed to create " + name)
            section_preserving_lods.build(mesh, [(1., 1.), (.44, .35), (.20, .12), (.07, .045)], weighted=True)
            collision_lod.apply(mesh)
            save(mesh)
            print(name, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


if __name__ == "__main__":
    build(worked_leaf_only="--worked-leaf" in sys.argv[1:])
