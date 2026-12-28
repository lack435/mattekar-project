"""Write the quiet ground variants, outside PIE: each full volcanic ground variant without the four volcanic
surfaces, the obsidian plains and the tundra (#9777). AcQuietVolcanicGround draws the cells of a volcanic block that
show none of them with these. The plains draw on terrain type 6, which no quiet cell has, and all over their rim, whose
blocks have no quiet cells. The tundra has no strength outside its own regions.

Not the same as the NoVolcanic variants. Those also drop the volcanic area's effect on ordinary soil, which shows.
Run it again after any full variant changes. Everything is checked before anything is saved.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import require_no_play_session
from volcanic_combined_read import SURFACE_SWITCH

EDIT = unreal.MaterialEditingLibrary
ASSETS = unreal.EditorAssetLibrary
WORLD_ART = "/Game/Mattekar/Rendition/WorldArt/"
# Folder and full-variant name, with the place of the tier and the quiet marker.
FAMILIES = (
    ("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants", "MI_AcSurfaceTerrain_", ""),
    (WORLD_ART + "BarrenMountains/Shared", "MI_BarrenMountains_", "Volcanic_"),
    (WORLD_ART + "DesertCoast/Shared", "MI_DesertCoast_", "Volcanic_"),
    (WORLD_ART + "DesertCoast/Shared", "MI_DesertCoastBarren_", "Volcanic_"),
    (WORLD_ART + "Wetland/Shared", "MI_WetlandMarsh_", "Volcanic_"),
    (WORLD_ART + "Wetland/Shared", "MI_WetlandGrass_", "Volcanic_"),
)
SWITCHES = (SURFACE_SWITCH, "ObsidianLayerEnabled", "TundraCompositionEnabled")
TIERS = ("Off", "Low", "High", "Ultra")


def refresh():
    require_no_play_session("Refreshing the quiet volcanic ground")
    library = unreal.AcHoltburgPreviewLibrary
    ready = []
    for folder, family, full_marker in FAMILIES:
        for tier in TIERS:
            full = unreal.load_asset(f"{folder}/{family}{full_marker}{tier}")
            if full is None:
                raise RuntimeError(f"Missing full ground variant {folder}/{family}{full_marker}{tier}")
            path = f"{folder}/{family}Quiet_{tier}"
            if ASSETS.does_asset_exist(path) and not ASSETS.delete_asset(path):
                raise RuntimeError("Cannot replace " + path)
            quiet = ASSETS.duplicate_asset(full.get_path_name().split(".")[0], path)
            for switch in SWITCHES:
                EDIT.set_material_instance_static_switch_parameter_value(quiet, switch, False)
            EDIT.update_material_instance(quiet)
            names = set(map(str, EDIT.get_static_switch_parameter_names(quiet.get_base_material())))
            for switch in SWITCHES:
                if switch not in names or EDIT.get_material_instance_static_switch_parameter_value(quiet, switch):
                    raise RuntimeError(f"{path} has no {switch} switch, or it is still on")
            ready.append(quiet)
    library.submit_material_shader_maps(ready)
    for quiet in ready:
        errors = list(library.verify_material_shader_maps(quiet) or [])
        if errors:
            raise RuntimeError(f"{quiet.get_path_name()}: {errors}")
    for quiet in ready:
        if not ASSETS.save_loaded_asset(quiet, only_if_is_dirty=False):
            raise RuntimeError("Cannot save " + quiet.get_path_name())
        print("QUIET_GROUND_SAVED", quiet.get_path_name())


if __name__ == "__main__":
    refresh()
