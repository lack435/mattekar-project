"""Rebuild the shorter wetland trees from their public authored exports."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_swamp_large_green_tree import checked
from temperate_conifer_authored_lods import install

ROOT = "/Game/Mattekar/Rendition/WorldArt/TemperateCorner"
SOURCE = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner"


def build(asset):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing wetland trees")
    record = json.loads((SOURCE / (asset + ".provenance.json")).read_bytes())
    if (record["provenance"], record["spdx_license"]) != ("ProjectAuthored", "MIT"):
        raise ValueError("Expected project-authored wetland tree")
    glb = checked(SOURCE / (asset + ".glb"), record["export"]["sha256"])
    checked(SOURCE / (asset + ".mesh.json"), record["promotion"]["sha256"])
    materials = []
    for role in ("Bark", "Leaves"):
        key = "shared_bark_master" if role == "Bark" else "shared_leaf_master"
        material = unreal.load_asset(record["surface"][key])
        if not material:
            raise RuntimeError("Missing tree material " + record["surface"][key])
        materials.append(unreal.StaticMaterial(material_interface=material, material_slot_name=role))

    assets = "/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline"
    gltf = "/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline"
    pipeline = unreal.load_object(None, assets)
    pipeline.mesh_pipeline.generate_lightmap_u_vs = False
    pipeline.common_meshes_properties.use_full_precision_u_vs = True
    pipeline.common_meshes_properties.use_high_precision_tangent_basis = False
    params = unreal.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [unreal.SoftObjectPath(assets), unreal.SoftObjectPath(gltf)]
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    if not manager.import_asset(ROOT, manager.create_source_data(str(glb)), params):
        raise RuntimeError("Wetland tree import failed for " + asset)
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(f"{ROOT}/{asset}/StaticMeshes/{asset}")
    mesh.set_editor_property("static_materials", materials)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite = mesh.get_editor_property("nanite_settings")
    nanite.enabled = True
    mesh.set_editor_property("nanite_settings", nanite)
    nanite.enabled = False
    nanite.fallback_target = unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles = 1
    nanite.fallback_relative_error = 0
    editor.set_nanite_settings(mesh, nanite, apply_changes=True)
    install(mesh)
    editor.remove_collisions(mesh)
    mesh.set_editor_property("lod_for_collision", 3)
    # Keep the original family's wind allowance at every distance.
    pad = record["geometry"]["maximum_wind_offset_cm"]
    for prop in ("positive_bounds_extension", "negative_bounds_extension"):
        mesh.set_editor_property(prop, unreal.Vector(pad, pad, pad))
    for level in range(len(record["lod"]["screen_sizes"])):
        name = asset + (f"-lod{level}" if level else "")
        expected = json.loads((SOURCE / (name + ".provenance.json")).read_bytes())
        if (mesh.get_num_triangles(level) != expected["geometry"]["triangles"]
                or editor.get_num_uv_channels(mesh, level) != 3
                or {editor.get_lod_material_slot(mesh, level, i)
                    for i in range(mesh.get_num_sections(level))} != {0, 1}):
            raise RuntimeError(f"Incorrect tree topology or material slots for {name}")
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError("Could not save " + asset)
    unused = f"{ROOT}/{asset}/Materials"
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        if not unreal.EditorAssetLibrary.delete_directory(unused):
            raise RuntimeError("Could not remove GLB material stubs for " + asset)
    print("WETLAND_TREE_SAVED", asset, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


if __name__ == "__main__":
    # Not the forked water tree: a rebuild would undo its refitted level 1 (#9024). Its far levels
    # come from install_forked_water_crowns.py.
    for tree in ("temperate-swamp-large-green-tree-v1", "temperate-short-green-wetland",
                 "temperate-low-green-wetland", "temperate-compact-yellow-wetland",
                 "temperate-compact-yellow-wetland-v1"):
        build(tree)
