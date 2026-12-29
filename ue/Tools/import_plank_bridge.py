"""Import unified #9888 plank panel variants (0x01000E2A) and steps (0x0200033D/E).

Run outside PIE. Reads only public payloads under ue/SourceArt/Mattekar/Rendition/WorldArt/PlankBridge/.
Builds:
  - /Game/Mattekar/Rendition/WorldArt/SharedFortifications/M_PlankBridgeWood (exterior weather + snow, OAK response)
  - /Game/Mattekar/Rendition/WorldArt/SharedFortifications/SM_01000E2A (+ _V1 .. _V5)
  - /Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorSteps (+ _V1, _Grounded, _Grounded_V1)
  - /Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorTreads
"""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cottage_props import promote, require, save
from manifest_io import write_json_atomic
from material_graph_edit import (
    batch,
    interpolated,
    mesh_position,
    quiet,
    require_no_play_session,
    surface_node,
)
import section_preserving_lods

SOURCE = Path(__file__).resolve().parents[1] / "SourceArt/Mattekar/Rendition/WorldArt/PlankBridge"
MAT_PATH = "/Game/Mattekar/Rendition/WorldArt/SharedFortifications/M_PlankBridgeWood"
BOARD_ATLAS_PREFIX = "/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_"

# Quantize placement draw to exact integers 0..254 in the vertex shader so barycentric
# interpolation never causes 1-ULP pixel-quad hash jumps in the pixel shader.
PLACEMENT_DRAW_INT = (
    "return floor(float3("
    "frac(dot(Pivot,float3(.01373,.01907,.0346))),"
    "frac(dot(Pivot,float3(.02911,-.02273,.0193))),"
    "frac(dot(Pivot,float3(-.00917,.03141,.0277))))*255.0);"
)


def placement_draw_int(mat):
    editing = unreal.MaterialEditingLibrary
    pivot = editing.create_material_expression(mat, unreal.MaterialExpressionTransformPosition)
    quiet(pivot, "transform_source_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    quiet(pivot, "transform_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    draw = editing.create_material_expression(mat, unreal.MaterialExpressionCustom)
    slot = unreal.CustomInput()
    slot.set_editor_property("input_name", "Pivot")
    quiet(draw, "inputs", [slot])
    quiet(draw, "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(draw, "code", PLACEMENT_DRAW_INT)
    origin = editing.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
    if not (
        editing.connect_material_expressions(origin, "", pivot, "")
        and editing.connect_material_expressions(pivot, "", draw, "Pivot")
    ):
        raise RuntimeError("Cannot connect quantized placement draw")
    return interpolated(mat, draw)


def validate():
    manifest = json.loads((SOURCE / "provenance.json").read_text(encoding="ascii"))
    if manifest["schema"] != "mattekar.plank-bridge.v1" or manifest["spdx_license"] != "MIT":
        raise RuntimeError("Unsupported plank-bridge payload schema")
    for name, digest in manifest["files"].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError("PlankBridge payload hash mismatch: " + name)
    for entry in manifest["assets"]:
        if entry["file"] not in manifest["files"]:
            raise RuntimeError("Unverified plank-bridge FBX: " + entry["file"])
    return manifest


def build_material():
    require_no_play_session("PlankBridge material build")
    floor_base = require(BOARD_ATLAS_PREFIX + "base")
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    mat = unreal.new_object(unreal.Material)

    with batch(mat) as compiled:
        quiet(mat, "used_with_instanced_static_meshes", True)
        quiet(mat, "tangent_space_normal", False)

        uv = editing.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        vertex = editing.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
        world_pos = editing.create_material_expression(mat, unreal.MaterialExpressionWorldPosition)
        mesh_normal = editing.create_material_expression(mat, unreal.MaterialExpressionVertexNormalWS)
        camera_vec = editing.create_material_expression(mat, unreal.MaterialExpressionCameraVectorWS)
        model_pos = interpolated(mat, mesh_position(mat, world_pos))
        model_nrm = interpolated(
            mat,
            editing.create_material_expression(mat, unreal.MaterialExpressionPreSkinnedNormal),
        )
        local_bounds = editing.create_material_expression(mat, unreal.MaterialExpressionObjectLocalBounds)
        draw = placement_draw_int(mat)

        base_node = editing.create_material_expression(mat, unreal.MaterialExpressionTextureObject)
        # Notified inside batch(): derives sampler type from texture while compile stays deferred.
        base_node.set_editor_property("texture", floor_base)

        code = (SOURCE / "plank_wood.hlsl").read_text(encoding="ascii")
        outputs = surface_node(
            mat,
            code,
            {
                "UV": uv,
                "Vertex": vertex,
                "Phase": (vertex, "A"),
                "P": world_pos,
                "MeshNormal": mesh_normal,
                "Camera": camera_vec,
                "Model": model_pos,
                "ModelNormal": model_nrm,
                "BoundsMax": (local_bounds, "Max"),
                "Draw": draw,
                "FloorBase": base_node,
            },
            [
                ("Base", 3),
                ("Metallic", 1),
                ("Roughness", 1),
                ("Normal", 3),
                ("Specular", 1),
                ("AO", 1),
            ],
        )
        for pin_name, mp_name in (
            ("Base", "MP_BASE_COLOR"),
            ("Metallic", "MP_METALLIC"),
            ("Roughness", "MP_ROUGHNESS"),
            ("Normal", "MP_NORMAL"),
            ("Specular", "MP_SPECULAR"),
            ("AO", "MP_AMBIENT_OCCLUSION"),
        ):
            if not editing.connect_material_property(outputs[pin_name], "", getattr(prop, mp_name)):
                raise RuntimeError("Failed to connect M_PlankBridgeWood output " + pin_name)

        # Compose gated exterior weather stage + winter snow (dry indoors/under roofs,
        # rain + snow outdoors on fort tower decks and Yaraq smithy).
        weather.compose_exterior(mat, {"response": weather.OAK, "allow_snow": True})

    if compiled.errors:
        raise RuntimeError("M_PlankBridgeWood compile errors: " + str(compiled.errors))

    saved_mat = promote(mat, MAT_PATH)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(saved_mat)
    if errors:
        raise RuntimeError("M_PlankBridgeWood shader map errors: " + str(errors))
    return saved_mat


def lod_levels(kind):
    # 4-level LODs tuned for <= 2 px p95 swap at 4K while cutting 384-panel room cost cleanly:
    #   Panels (~3.0k tris): 100% -> 58% @ 0.24 -> 32% @ 0.10 -> 18% @ 0.04
    #   Steps  (~4.8k tris): 100% -> 60% @ 0.28 -> 36% @ 0.12 -> 20% @ 0.05
    #   Treads (~1.5k tris): 100% -> 62% @ 0.22 -> 36% @ 0.08
    if kind == "panel":
        return ((1.0, 1.0), (0.58, 0.24), (0.32, 0.10), (0.18, 0.04))
    if kind == "steps":
        return ((1.0, 1.0), (0.60, 0.28), (0.36, 0.12), (0.20, 0.05))
    return ((1.0, 1.0), (0.62, 0.22), (0.36, 0.08))


def import_mesh(entry, material):
    target_path = entry["target_asset"]
    dest_folder, dest_name = target_path.rsplit("/", 1)
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / entry["file"])
    task.destination_path = dest_folder
    task.destination_name = dest_name
    task.automated = True
    task.replace_existing = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = False
    options.import_textures = False
    options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])

    mesh = require(target_path)
    for idx in range(len(mesh.static_materials)):
        mesh.set_material(idx, material)

    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    section_preserving_lods.build(mesh, lod_levels(entry["kind"]), preserve_surfaces=True)
    for level in range(mesh.get_num_lods()):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = True
        editor.set_lod_build_settings(mesh, level, settings)

    body = mesh.get_editor_property("body_setup")
    body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property("double_sided_geometry", True)
    mesh.set_editor_property("lod_for_collision", min(1, mesh.get_num_lods() - 1))
    save(mesh)

    return {
        "asset": target_path,
        "triangles": [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
        "sections": [mesh.get_num_sections(i) for i in range(mesh.get_num_lods())],
        "materials": [mesh.get_material(i).get_path_name() for i in range(len(mesh.static_materials))],
    }


def build():
    require_no_play_session("PlankBridge import")
    manifest = validate()
    material = build_material()
    report = {"material": material.get_path_name(), "meshes": {}}

    flag = "Interchange.FeatureFlags.Import.FBX"
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(world, flag + " 0")
    try:
        for entry in manifest["assets"]:
            info = import_mesh(entry, material)
            report["meshes"][entry["file"]] = info
            print("PLANK_IMPORTED", entry["file"], info["triangles"], info["sections"])
    finally:
        unreal.SystemLibrary.execute_console_command(world, flag + " " + str(previous))

    out_path = Path(unreal.Paths.project_saved_dir()) / "PlankBridgeImportReport.json"
    write_json_atomic(out_path, report, indent=2, encoding="ascii", trailing_newline=True)
    print("PLANK_BRIDGE_IMPORT_OK", len(report["meshes"]), "meshes")
    return report


if __name__ == "__main__":
    build()
