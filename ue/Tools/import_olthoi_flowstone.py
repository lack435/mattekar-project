"""Save the fitted brown flowstone pair for the presented Olthoi tunnel bend."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_cottage_props import promote, require, save
from material_graph_edit import batch, interpolated, mesh_position, quiet, require_no_play_session, surface_node
from material_weather_intent import exempt
from olthoi_hive_dripstone_materials import ASSET_ROOT, SOURCE

BEAD = "/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines/M_mucus"
PARTS = ("hanging_calcite", "hanging_resin", "standing_calcite", "standing_resin", "hanging_bead")


def payload():
    record = json.loads((SOURCE / "flowstone.json").read_bytes())
    if record["schema"] != "mattekar.olthoi-flowstone.v1" or record["spdx_license"] != "MIT":
        raise ValueError("Invalid Olthoi flowstone payload")
    for filename in ("calcite.hlsl", "resin.hlsl", "flowstone.mesh.json"):
        if hashlib.sha256((SOURCE / filename).read_bytes()).hexdigest() != record["files"][filename]:
            raise ValueError("Flowstone payload mismatch: " + filename)
    geometry = json.loads((SOURCE / "flowstone.mesh.json").read_bytes())
    if set(geometry) != set(PARTS):
        raise ValueError("Incomplete Olthoi flowstone pair")
    return geometry


def finish(role):
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    with batch(material) as compilation:
        def node(kind):
            return editing.create_material_expression(material, kind)

        quiet(material, "tangent_space_normal", False)
        position = node(unreal.MaterialExpressionWorldPosition)
        quiet(position, "world_position_shader_offset", unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        world = node(unreal.MaterialExpressionWorldPosition)
        quiet(world, "world_position_shader_offset", unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        bindings = dict(P=interpolated(material, mesh_position(material, position)), WorldP=world,
                        N=node(unreal.MaterialExpressionVertexNormalWS), UV=node(unreal.MaterialExpressionTextureCoordinate))
        outputs = (("Colour", 3), ("Normal", 3), ("Roughness", 1), ("Specular", 1))
        shader = (SOURCE / (role + ".hlsl")).read_text(encoding="ascii")
        if role == "fan_calcite":
            shader = (SOURCE / "calcite.hlsl").read_text(encoding="ascii") + "\n" + shader
            bindings["Carving"] = node(unreal.MaterialExpressionVertexColor)
        channels = surface_node(material, shader, bindings, outputs)
        for name, prop in zip(channels, ("MP_BASE_COLOR", "MP_NORMAL", "MP_ROUGHNESS", "MP_SPECULAR")):
            if not editing.connect_material_property(channels[name], "", getattr(unreal.MaterialProperty, prop)):
                raise RuntimeError("Cannot bind flowstone " + name)
    if compilation.errors:
        raise RuntimeError(str(compilation.errors))
    return promote(exempt(material, "interior"), ASSET_ROOT + "M_" + role)


def save_part(name, data, material):
    path = ASSET_ROOT + "SM_" + name
    vertices = [unreal.Vector(*p) for p in data["vertices"]]
    if "colors" in data:
        rgb = data["colors"]
        if len(rgb) != len(vertices) or any(len(c) != 3 or any(not 0 <= q <= 255 for q in c) for c in rgb):
            raise ValueError("Invalid flowstone carving masks: " + name)
        colors = [unreal.LinearColor(r/255., g/255., b/255., 1.) for r, g, b in rgb]
    else:
        colors = [unreal.LinearColor(1, 1, 1, 1)] * len(vertices)
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        vertices, data["triangles"], colors,
        [unreal.Vector2D(*uv) for uv in data["uvs"]], material, path, projected_repeat_centimeters=48.)
    if not mesh:
        raise RuntimeError("Cannot build " + path)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    # The small pendant reaches the reducer's 64-triangle floor far sooner than the rock.
    fractions = (1., .6, .34, .2) if name == "hanging_bead" else (1., .38, .14, .045)
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=p) for p in fractions]
    if editor.set_lods(mesh, options) != 4:
        raise RuntimeError("Cannot reduce " + path)
    solid = name.endswith("_calcite")
    mesh.set_editor_property("generate_mesh_distance_field", solid)
    for tier in range(4):
        settings = editor.get_lod_build_settings(mesh, tier)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.recompute_normals = False
        settings.recompute_tangents = False
        if tier == 0:
            settings.max_lumen_mesh_cards = 12 if solid else 0
        editor.set_lod_build_settings(mesh, tier, settings)
    sizes = [mesh.get_num_triangles(tier) for tier in range(4)]
    if not all(a > b > 0 for a, b in zip(sizes, sizes[1:])) or mesh.get_material(0) != material:
        raise RuntimeError("Invalid flowstone tiers or binding: " + path + " " + str(sizes))
    swaps = dungeon_lod.apply(mesh)
    save(mesh)
    print("FLOWSTONE_SAVED", name, sizes, swaps)


def build():
    require_no_play_session("Saving the fitted Olthoi flowstone")
    geometry = payload()
    materials = {"bead": require(BEAD)}
    for role in ("calcite", "resin"):
        materials[role] = finish(role)
    for name in PARTS:
        save_part(name, geometry[name], materials[name.split("_")[1]])


if __name__ == "__main__":
    build()
