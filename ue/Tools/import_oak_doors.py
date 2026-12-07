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


def oak_texture():
    task = ue.AssetImportTask()
    task.filename = str(SOURCE / "oak.png")
    task.destination_path = ASSET_ROOT
    task.destination_name = "T_Oak"
    task.automated = True
    task.replace_existing = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture, = task.get_objects()
    texture.set_editor_property("power_of_two_mode", ue.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION)
    texture.set_editor_property("resize_during_build_x", 1024)
    texture.set_editor_property("resize_during_build_y", 1024)
    return save(texture)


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
        sources = [(sample, "RGB", "Oak"), (mask, "", "Finish"), (node(ue.MaterialExpressionTextureCoordinate), "", "UV"),
                   (mask, "A", "End"), (world, "", "World"), (node(ue.MaterialExpressionVertexNormalWS), "", "Normal"),
                   (local, "", "Local")]
        if material_name == "M_WorkedOakLeaf":
            weathered = node(ue.MaterialExpressionTextureObject)
            weathered.texture = ue.load_asset("/Game/Mattekar/Rendition/Holtburg/Town/TraderShack/T_Rough_base")
            if not weathered.texture:
                raise RuntimeError("Missing the worked oak grain plate")
            sources.append((weathered, "", "Weathered"))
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
        edit.connect_material_property(shader, "Relief", prop.MP_NORMAL)
    if compilation.errors:
        raise RuntimeError(str(compilation.errors))
    saved = save(LIBRARY.promote_holtburg_material(mat, ASSET_ROOT + "/" + material_name))
    errors = LIBRARY.verify_material_shader_maps(saved)
    if errors:
        raise RuntimeError(str(errors))
    return saved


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
            ("common-oak-door.json", (("SM_OakLeaf", "M_OakDoor"), ("SM_OakFrontPull", "M_OakDoor"),
                                      ("SM_OakBackPull", "M_OakDoor"))),
            ("double-oak-door.json", (("SM_ArchedLeaf", "M_WorkedOakLeaf"), ("SM_ArchStop", "M_ArchedOakDoor")))):
        parts = json.loads((SOURCE / filename).read_bytes())["parts"]
        if len(parts) != len(bindings):
            raise ValueError("Wrong socket part count in " + filename)
        for (name, finish), part in zip(bindings, parts):
            if worked_leaf_only and name != "SM_ArchedLeaf":
                continue
            if finish not in materials:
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
