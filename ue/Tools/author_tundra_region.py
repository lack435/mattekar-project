"""Save the shared tundra art kit in the editor before Play.

Run: py "<path>/author_tundra_region.py" "<art-lab>/scripts/tundra_slate_trial.py"
The developer nightly bakes the placements and ground masks with tools.biome.tundra_tier.
"""
from pathlib import Path
import runpy
import sys

import unreal as u


ROOT = "/Game/Mattekar/Rendition/WorldArt/Tundra"
SHARED = ROOT + "/Shared"
ASSETS = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary


def save(asset):
    if not asset or not ASSETS.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError("Could not save " + str(asset))
    return asset


def promote_material(source, name):
    path = SHARED + "/" + name
    if ASSETS.does_asset_exist(path):
        u.load_asset(path)
    return save(u.AcHoltburgPreviewLibrary.promote_holtburg_material(source, path))


def saved_terrain(contact_master, tiers):
    master = promote_material(contact_master(tiers[0][1], regional=True), "M_TundraTerrain")
    black = u.load_asset("/Engine/EngineResources/Black")
    for common, tundra in tiers:
        for native in (common, tundra):
            name = native.get_name().replace("MI_AcSurfaceTerrain_", "MI_TundraTerrain_")
            path = SHARED + "/" + name
            surface = (u.load_asset(path) if ASSETS.does_asset_exist(path) else
                       u.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, SHARED, tundra))
            EDIT.set_material_instance_parent(surface, master)
            EDIT.set_material_instance_texture_parameter_value(surface, "TundraContactMask", black)
            EDIT.set_material_instance_vector_parameter_value(surface, "TundraAtlasBounds", u.LinearColor(0, 0, 1, 1))
            EDIT.set_material_instance_scalar_parameter_value(
                surface, "TundraContactDetailUvScale", 1/145 if native == common else 0)
            EDIT.update_material_instance(surface)
            save(surface)


def save_slate(name, levels, counts, stone, repeat=145):
    # The preview builder owns vertex tint encoding, smooth normals and UVs.
    # Use its source descriptions in the regular, cookable static mesh build.
    path = ROOT + "/Kit/" + name
    mesh = (u.load_asset(path) if ASSETS.does_asset_exist(path) else
            u.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT + "/Kit", u.StaticMesh, None))
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    for i, level in enumerate(levels):
        # Copy LOD 0 of each authored shape. The editor's LOD copy otherwise
        # follows the preview's default reduction base back to its near mesh.
        source = u.AcHoltburgPreviewLibrary.create_grass_mesh(
            level.vertices, level.triangles, level.colors, level.u_vs, stone, "", repeat)
        if i == 0:
            mesh.set_editor_property("static_materials", source.get_editor_property("static_materials"))
        if editor.set_lod_from_static_mesh(mesh, i, source, 0, True) != i:
            raise RuntimeError(f"Could not copy {name} LOD {i}")
        build = editor.get_lod_build_settings(mesh, i)
        build.recompute_normals = False
        build.recompute_tangents = False
        editor.set_lod_build_settings(mesh, i, build)
        reduction = editor.get_lod_reduction_settings(mesh, i)
        reduction.base_lod_model = i
        reduction.percent_triangles = 1.0
        reduction.percent_vertices = 1.0
        editor.set_lod_reduction_settings(mesh, i, reduction)
    if not editor.set_lod_screen_sizes(mesh, [level.screen_size for level in levels]):
        raise RuntimeError("Could not set the authored LOD distances on " + name)
    triangles = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if triangles != list(counts):
        raise RuntimeError(f"{name} saved {triangles} triangles, expected {list(counts)}")
    if u.AcHoltburgPreviewLibrary.override_mesh_texture_density(mesh, repeat) != repeat:
        raise RuntimeError("Could not preserve the texture density on " + name)
    return save(mesh)


def author(recipe_file):
    tools = Path(__file__).parent
    sys.path.insert(0, str(tools))
    from material_graph_edit import require_no_play_session
    from preview_tundra_contact_ground import contact_master
    from preview_tundra_region import native_terrain_tiers

    require_no_play_session("Saving the tundra region")
    kit = runpy.run_path(str(recipe_file))
    stone = promote_material(kit["stone_material"](), "M_TundraSlate")
    for name, pieces in kit["KITS"].items():
        levels, counts = zip(*(kit["mesh_level"](pieces, detailed) for detailed in (True, False)))
        save_slate(name, levels, counts, stone)
    saved_terrain(contact_master, native_terrain_tiers())


if __name__ == "__main__":
    author(*sys.argv[1:])
