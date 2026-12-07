"""Install a developer-baked tundra study in the native regional scenery subsystem.

Use as the loader for tundra_slate_trial.audition. The editor's SetRegions
study replaces the normal region set for this PIE session; restarting PIE
returns the production set. No Python callback runs while traversing the region.
"""
import base64
from collections import defaultdict
import json
from pathlib import Path
import runpy

import unreal


def native_terrain_tiers():
    folder = "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_"
    tiers = []
    for quality in ("Off", "Low", "High", "Ultra"):
        tundra = unreal.load_asset(folder + "NoVolcanic_" + quality)
        common = unreal.load_asset(folder + "Common_" + quality)
        if not tundra or not common:
            raise RuntimeError("Missing terrain shader tier " + quality)
        tiers.append((common, tundra))
    return tiers


def terrain_bindings(world, data, tiers):
    mask = unreal.RenderingLibrary.import_buffer_as_texture2d(world, base64.b64decode(data["atlas_png"]))
    if not mask or not mask.get_editor_property("srgb"):
        raise RuntimeError("Expected an sRGB ground mask")
    first, last = data["bounds"]
    x0, y0 = divmod(first, 256)
    x1, y1 = divmod(last, 256)
    rect = unreal.LinearColor(x0, y0, 1/(x1-x0+1), 1/(y1-y0+1))
    bindings = {}
    edit = unreal.MaterialEditingLibrary
    for common, tundra, parent in tiers:
        for native in (common, tundra):
            surface = unreal.new_object(unreal.MaterialInstanceConstant)
            edit.set_material_instance_parent(surface, parent)
            edit.set_material_instance_texture_parameter_value(surface, "TundraContactMask", mask)
            edit.set_material_instance_vector_parameter_value(surface, "TundraAtlasBounds", rect)
            if (edit.get_material_instance_texture_parameter_value(surface, "TundraContactMask") != mask
                    or edit.get_material_instance_vector_parameter_value(surface, "TundraAtlasBounds") != rect):
                raise RuntimeError("Failed to bind tundra mask on " + native.get_name())
            if native == common:
                edit.set_material_instance_scalar_parameter_value(surface, "TundraContactDetailUvScale", 1/145)
            edit.update_material_instance(surface)
            bindings[native] = surface
    return bindings


def region_cell(feature, library, transform):
    word = feature["landblock"]
    bx, by = divmod(word, 256)
    origin = unreal.Vector(bx*19200, -by*19200, 0)
    groups = defaultdict(list)
    for piece in feature["pieces"]:
        name = piece["mesh"]
        if name not in library:
            library[name] = unreal.load_asset("/Game/Mattekar/Rendition/Biome/P2/" + name)
        if not library[name]:
            raise RuntimeError("Missing tundra mesh " + name)
        groups[name].append(transform(piece, origin))
    cell = unreal.AcRegionalSceneryCell()
    cell.set_editor_property("origin_cm", origin)
    cell.set_editor_property("landblocks", [word])
    batches = []
    for name, transforms in groups.items():
        group = unreal.AcRegionalMeshGroup()
        group.set_editor_property("instances", transforms)
        group.set_editor_property("mesh", library[name])
        group.set_editor_property("cull_distance_cm", 24000)
        batches.append(group)
    cell.set_editor_property("groups", batches)
    return cell


def preview(source, meshes):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError("Start PIE before installing the tundra region")
    tools = Path(__file__).parent
    single = runpy.run_path(str(tools / "preview_tundra_outcrop.py"))
    ground = runpy.run_path(str(tools / "preview_tundra_contact_ground.py"))
    data = json.loads(Path(source).read_text(encoding="ascii"))
    if not data["features"]:
        raise ValueError("No fitted outcrops in the selected region")
    tiers = [(common, tundra, ground["contact_variant"](tundra, regional=True))
             for common, tundra in native_terrain_tiers()]
    bindings = terrain_bindings(world, data, tiers)
    regions = []
    library = dict(meshes)
    for feature in data["features"]:
        cell = region_cell(feature, library, single["piece_transform"])
        region = unreal.new_object(unreal.AcRegionalSceneryData)
        region.set_editor_property("cells", [cell])
        region.set_editor_property("terrain_variants", bindings)
        region.set_editor_property("material_origin_cm", unreal.Vector(*feature["ground_origin_cm"], 0))
        regions.append(region)
    subsystem = next(s for s in unreal.ObjectIterator(unreal.AcRegionalScenerySubsystem) if s.get_outer() == world)
    single["preview"]("restore")
    subsystem.set_regions(regions)
    print(f"Installed {len(regions)} tundra outcrops in the native regional streamer")
