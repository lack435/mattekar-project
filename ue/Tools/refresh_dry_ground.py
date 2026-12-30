"""Give the terrain masters a switch that leaves their water code out, and write the dry ground variants (#9989).

The water code of a ground, about 5,600 of the 15,000 instructions of the most common one, hangs on GroundWater, which
only the water terrain types raise. FAcDryGround draws the landblocks that show none of them with these variants. With
the switch on a ground compiles to what it was. Beach swash foam reaches past the water types by less than the margin
FAcDryGround keeps.

Run it outside PIE, and again after a terrain master or one of the eight full variants changes. Everything is checked
before anything is saved.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, quiet, require_no_play_session

EDIT = unreal.MaterialEditingLibrary
ASSETS = unreal.EditorAssetLibrary
RUNTIME = "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/"
WORLD_ART = "/Game/Mattekar/Rendition/WorldArt/"
SWITCH = "WaterGroundEnabled"
PIN = "WaterGround"
TIERS = ("Off", "Low", "High", "Ultra")
# As DryFamilies in AcDryGround.cpp.
FAMILIES = (
    RUNTIME + "MI_AcSurfaceTerrain_Common_",
    RUNTIME + "MI_AcSurfaceTerrain_NoVolcanic_",
    RUNTIME + "MI_AcSurfaceTerrain_",
    WORLD_ART + "BarrenMountains/Shared/MI_BarrenMountains_Common_",
    WORLD_ART + "BarrenMountains/Shared/MI_BarrenMountains_NoVolcanic_",
    WORLD_ART + "BarrenMountains/Shared/MI_BarrenMountains_Tundra_",
    WORLD_ART + "Tundra/Shared/MI_TundraTerrain_Common_",
    WORLD_ART + "Tundra/Shared/MI_TundraPaint_Common_",
)
RAW_WATER = "float rawW = saturate(GroundWater) * roadCut;"
# The start of a custom node's description, and what the node returns without water (None: rawW alone becomes 0).
NODES = (
    ("Issue #7686 / #7739 wet bank rim", None),
    ("Issue #7686 / #7727 / #7739 world-leveled", "return NormalIn;"),
    ("Issue #1581 / #7739 shared wading wake",
     "Foam = 0.0; WakePush = float4(0.0, 0.0, 0.0, 0.0); return float2(0.0, 0.0);"),
    ("Issue #7686 / #7768 animated coastal beach swash foam", "return 0.0;"),
)


def add_switch(material):
    """Returns whether the switch was added; a master that has it is left as it is."""
    if SWITCH in map(str, EDIT.get_static_switch_parameter_names(material)):
        return False
    switch = EDIT.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter)
    quiet(switch, "parameter_name", SWITCH)
    quiet(switch, "default_value", True)
    for pin, value in (("True", 1.0), ("False", 0.0)):
        constant = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(constant, "r", value)
        if not EDIT.connect_material_expressions(constant, "", switch, pin):
            raise RuntimeError(f"{material.get_name()}: cannot connect {SWITCH}")
    found = []
    for node in EDIT.get_material_expressions(material):
        if not isinstance(node, unreal.MaterialExpressionCustom):
            continue
        description = str(node.get_editor_property("description"))
        for start, without in NODES:
            if not description.startswith(start):
                continue
            code = str(node.get_editor_property("code"))
            if without is None:
                if code.count(RAW_WATER) != 1:
                    raise RuntimeError(f"{material.get_name()}: '{start}' does not read GroundWater as expected")
                code = code.replace(
                    RAW_WATER, f"float rawW = {PIN} < 0.5 ? 0.0 : saturate(GroundWater) * roadCut;")
            else:
                code = f"if ({PIN} < 0.5) {{ {without} }}\n" + code
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", PIN)
            quiet(node, "inputs", [*node.get_editor_property("inputs"), pin])
            quiet(node, "code", code)
            if not EDIT.connect_material_expressions(switch, "", node, PIN):
                raise RuntimeError(f"{material.get_name()}: cannot connect '{start}'")
            found.append(start)
    if sorted(found) != sorted(start for start, _ in NODES):
        raise RuntimeError(f"{material.get_name()}: found only {found}")
    return True


def refresh():
    require_no_play_session("Refreshing the dry ground")
    library = unreal.AcHoltburgPreviewLibrary
    fulls = {}
    for family in FAMILIES:
        for tier in TIERS:
            full = unreal.load_asset(family + tier)
            if full is None:
                raise RuntimeError("Missing ground variant " + family + tier)
            fulls[family + "Dry_" + tier] = full
    masters = []
    for full in fulls.values():
        master = full.get_base_material()
        if master not in masters:
            masters.append(master)
    changed = []
    for master in masters:
        with batch(master) as build:
            if add_switch(master):
                changed.append(master)
        if build.errors:
            raise RuntimeError(f"{master.get_name()}: {build.errors}")
    ready = []
    for path, full in fulls.items():
        if ASSETS.does_asset_exist(path) and not ASSETS.delete_asset(path):
            raise RuntimeError("Cannot replace " + path)
        dry = ASSETS.duplicate_asset(full.get_path_name().split(".")[0], path)
        EDIT.set_material_instance_static_switch_parameter_value(dry, SWITCH, False)
        EDIT.update_material_instance(dry)
        if EDIT.get_material_instance_static_switch_parameter_value(dry, SWITCH):
            raise RuntimeError(f"{path}: {SWITCH} is still on")
        ready.append(dry)
    checked = changed + ready
    library.submit_material_shader_maps(checked)
    for material in checked:
        errors = list(library.verify_material_shader_maps(material) or [])
        if errors:
            raise RuntimeError(f"{material.get_path_name()}: {errors}")
    for material in checked:
        if not ASSETS.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError("Cannot save " + material.get_path_name())
        print("DRY_GROUND_SAVED", material.get_path_name())


if __name__ == "__main__":
    refresh()
