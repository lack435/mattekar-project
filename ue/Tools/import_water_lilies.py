"""Save the two river lilies from their promoted World Art payloads."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh
from volcanic_conifer_material import custom

ROOT = "/Game/Mattekar/Rendition/WorldArt/TemperateCorner"
SOURCE = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner"
EDIT = unreal.MaterialEditingLibrary


def checked(filename, digest):
    path = SOURCE / filename
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError("Water lily source hash mismatch: " + filename)
    return path


def vein_texture(form, surface):
    task = unreal.AssetImportTask()
    task.filename = str(checked(f"water-lily-{form}-veins.png", surface["veins_sha256"]))
    task.destination_path = ROOT
    task.destination_name = "T_WaterLilyVeins" + form.title()
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(task.imported_object_paths[0])
    texture.set_editor_property("srgb", False)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
    return texture


def world_point(material, height_cm):
    point = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
    quiet(point, "constant", unreal.LinearColor(0, 0, height_cm, 0))
    transform = EDIT.create_material_expression(material, unreal.MaterialExpressionTransformPosition)
    quiet(transform, "transform_source_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    quiet(transform, "transform_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    assert EDIT.connect_material_expressions(point, "", transform, "")
    return transform


def lily_material(form, surface, texture):
    pigment = checked("water-lily-pigment.hlsl", surface["pigment_sha256"]).read_text("ascii")
    name = "M_WaterLily" + form.title()
    material = unreal.load_asset(f"{ROOT}/{name}") or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        for flag in ("two_sided", "used_with_instanced_static_meshes", "dithered_lod_transition"):
            quiet(material, flag, True)
        color = EDIT.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        uv = EDIT.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        mask = EDIT.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        mask.texture = texture
        mask.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
        assert EDIT.connect_material_expressions(uv, "", mask, "UVs")
        blade = custom(material, "Branching leaf veins", pigment,
                       [("Color", color, ""), ("UV", uv, ""), ("VeinMask", mask, "R"), ("Blade", color, "A")])
        assert EDIT.connect_material_property(blade, "", unreal.MaterialProperty.MP_BASE_COLOR)
        for value, prop in ((surface["roughness"], unreal.MaterialProperty.MP_ROUGHNESS),
                            (0.5, unreal.MaterialProperty.MP_SPECULAR)):
            constant = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant)
            quiet(constant, "r", value)
            assert EDIT.connect_material_property(constant, "", prop)
        if form == "flowering":
            code = checked("water-lily-flowering-waterline.hlsl", surface["waterline_sha256"]).read_text("ascii")
            offset = custom(material, "Flowering blade water clearance", code,
                            [("Origin", world_point(material, 0), ""), ("BladeCenter", world_point(material, 7.4), "")])
            assert EDIT.connect_material_property(offset, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        # A broad floating blade shows the crossed ripples in the tree film as a grid.
        # The foliage film uses scattered beads and also keeps ivory petals out of the bark response.
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(
                material, tree=False, grass_foliage=True):
            raise RuntimeError("Could not compose the lily weather response")
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
    return material


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing the lily family")
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for form, setup in (("plain", "0x020003D1"), ("flowering", "0x020003D2")):
        asset = "water-lily-" + form
        counts = []
        for level in range(4):
            name = asset + (f"-lod{level}" if level else "")
            record = json.loads((SOURCE / (name + ".provenance.json")).read_bytes())
            if (record["target_setup"], record["status"], record["provenance"], record["spdx_license"]) != (
                    setup, "accepted", "ProjectAuthored", "MIT"):
                raise ValueError("Unexpected lily provenance for " + name)
            checked(name + ".glb", record["export"]["sha256"])
            checked(name + ".mesh.json", record["promotion"]["sha256"])
            counts.append(record["geometry"]["triangles"])
            if level == 0:
                surface = record["surface"]
        material = lily_material(form, surface, vein_texture(form, surface))
        mesh = import_mesh(ROOT, asset, SOURCE / (asset + ".glb"))
        mesh.set_material(0, material)
        install(mesh)
        for level, count in enumerate(counts):
            if (mesh.get_num_triangles(level) != count or mesh.get_num_sections(level) != 1
                    or editor.get_num_uv_channels(mesh, level) != 1):
                raise RuntimeError(f"{asset} geometry changed at LOD{level}: {mesh.get_num_triangles(level)} of {count}")
        editor.remove_collisions(mesh)
        body = mesh.get_editor_property("body_setup")
        body.set_editor_property("agg_geom", unreal.KAggregateGeom())
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        mesh.set_editor_property("lod_for_collision", 3)
        if form == "flowering":
            # At native scales 0.6-2.5, the shader moves the blade by up to 6.3 local cm.
            for key in ("positive_bounds_extension", "negative_bounds_extension"):
                mesh.set_editor_property(key, unreal.Vector(0, 0, 7))
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
        unused = f"{ROOT}/{asset}/Materials"
        if unreal.EditorAssetLibrary.does_directory_exist(unused):
            assert unreal.EditorAssetLibrary.delete_directory(unused)
        print(asset, counts)


if __name__ == "__main__":
    build()
