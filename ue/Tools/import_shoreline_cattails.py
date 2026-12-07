"""Rebuild the accepted shoreline cattails from their public authored inputs."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import academy_flower_material
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh

ASSET = "shoreline-cattails"
ROOT = "/Game/Mattekar/Rendition/WorldArt/TemperateCorner"
SOURCE = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner"


def checked(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError("Cattail source hash mismatch: " + path.name)
    return path


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before rebuilding the cattails")
    records = []
    for level in range(4):
        name = ASSET + (f"-lod{level}" if level else "")
        record = json.loads((SOURCE / (name + ".provenance.json")).read_bytes())
        if (record["target_setup"] != "0x020003D3" or record["status"] != "accepted"
                or record["provenance"] != "ProjectAuthored" or record["spdx_license"] != "MIT"):
            raise ValueError("Expected accepted shoreline cattail source for " + name)
        for suffix, field in ((".glb", "export"), (".mesh.json", "promotion")):
            checked(SOURCE / (name + suffix), record[field]["sha256"])
        records.append(record)
    surface = records[0]["surface"]
    pigment = checked(SOURCE / surface["pigment_file"], surface["pigment_sha256"]).read_text("ascii")
    material_name = "M_ShorelineCattails"
    material = unreal.load_asset(f"{ROOT}/{material_name}")
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            material_name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    academy_flower_material.build(material, pigment_code=pigment,
                                  roughness_code="return floor(1-UV.y)>3.5 ? .93 : .57;")
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
    mesh = import_mesh(ROOT, ASSET, SOURCE / (ASSET + ".glb"))
    mesh.set_material(0, material)
    install(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level, record in enumerate(records):
        if (mesh.get_num_triangles(level) != record["geometry"]["triangles"]
                or mesh.get_num_sections(level) != 1 or editor.get_num_uv_channels(mesh, level) != 1):
            raise RuntimeError(f"Cattail topology or UVs changed at level {level}")
    editor.remove_collisions(mesh)
    body = mesh.get_editor_property("body_setup")
    body.set_editor_property("agg_geom", unreal.KAggregateGeom())
    body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property("never_needs_cooked_collision_data", False)
    mesh.set_editor_property("lod_for_collision", 3)
    pad = records[0]["geometry"]["maximum_wind_offset_cm"]
    for key in ("positive_bounds_extension", "negative_bounds_extension"):
        mesh.set_editor_property(key, unreal.Vector(pad, pad, pad))
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    unused = f"{ROOT}/{ASSET}/Materials"
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        assert unreal.EditorAssetLibrary.delete_directory(unused)
    print("CATTAILS_SAVED", [mesh.get_num_triangles(i) for i in range(4)])


if __name__ == "__main__":
    build()
