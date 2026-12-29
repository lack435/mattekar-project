"""Give every saved terrain master the obsidian layer switch and set it on each master's variants, outside PIE.
Also gives the masters' obsidian code the real loops of its sources (#9989).

Common variants compile the obsidian plains out; UAcWorldStreamer picks NoVolcanic for the blocks that can
show them (#9352). Also adds the canyon's NoVolcanic variants, and refreshes the shared terrain shader
includes, since every master and variant is recompiled, checked and saved. Safe to run again.
"""
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_obsidian_plains import check, save
from material_graph_edit import batch, require_no_play_session
from obsidian_plains_material import LAYER_SWITCH, gate_saved_layer, roll_saved_loops
from refresh_settled_snow import terrain_masters
from refresh_terrain_enhancement import variant_instances

EDIT = u.MaterialEditingLibrary
CANYON = "/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/Shared"
TIERS = ("Off", "Low", "High", "Ultra")


def add_canyon_variants():
    """The canyon's variants for blocks near obsidian plains: its Common ones with the layer kept."""
    for tier in TIERS:
        path = f"{CANYON}/MI_Terrain_NoVolcanic_{tier}"
        if u.EditorAssetLibrary.does_asset_exist(path):
            continue
        variant = u.EditorAssetLibrary.duplicate_asset(f"{CANYON}/MI_Terrain_{tier}", path)
        EDIT.set_material_instance_static_switch_parameter_value(variant, LAYER_SWITCH, True)
        EDIT.update_material_instance(variant)
        check(variant)
        save(variant)


def shows_obsidian(name):
    return "_Common_" not in name and name not in {"MI_Terrain_" + tier for tier in TIERS}


def refresh():
    require_no_play_session("Refreshing the terrain obsidian layer")
    for path in terrain_masters():
        master = u.load_asset(path)
        with batch(master) as build:
            gate_saved_layer(master)
            roll_saved_loops(master)
        if build.errors:
            raise RuntimeError(path + ": " + str(build.errors))
        check(master)
        save(master)
        variants = [v for v in variant_instances(path) if "/SurfaceTiers/" not in v.get_path_name()]
        for variant in variants:
            name = variant.get_name()
            EDIT.set_material_instance_static_switch_parameter_value(variant, LAYER_SWITCH, shows_obsidian(name))
            if name.startswith("MI_Tundra"):
                EDIT.set_material_instance_scalar_parameter_value(variant, "TundraContactDetailUvScale", 1/145)
            EDIT.update_material_instance(variant)
            check(variant)
            save(variant)
        print("OBSIDIAN_LAYER_SAVED", path, "variants", len(variants))
    add_canyon_variants()


if __name__ == "__main__":
    refresh()
