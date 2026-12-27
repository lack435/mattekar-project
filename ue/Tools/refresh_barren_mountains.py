"""Refresh M_BarrenMountains from barren_mountains.hlsl and author/verify all 16 variants, outside PIE.

Updates the BarrenMountains custom node code in place on M_BarrenMountains (keeping its existing
graph, settled snow, and enhancement wiring intact), ensures the four Tundra-overlap Ob=0 variants
(MI_BarrenMountains_Tundra_<Off|Low|High|Ultra>) exist alongside Common/NoVolcanic/Volcanic,
verifies shader maps on the master and every variant, and saves so AcSurfaceTierSaveHook updates
the SurfaceTiers set (#9943).
"""
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, quiet, require_no_play_session
from obsidian_plains_material import DESCRIPTION

EDIT = u.MaterialEditingLibrary
ASSETS = u.EditorAssetLibrary
SHARED = "/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared"
NATIVE_MASTER = "/Game/Mattekar/RuntimeContent/M_AcTerrainSplat"
NATIVE_VARIANTS = "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"


def _layer_node(mat):
    return next(
        n for n in EDIT.get_material_expressions(mat)
        if isinstance(n, u.MaterialExpressionCustom)
        and str(n.get_editor_property("description") or "") == DESCRIPTION
    )


def _load_or_dup(folder, name, source):
    path = f"{folder}/{name}"
    if ASSETS.does_asset_exist(path):
        loaded = u.load_asset(path)
        if loaded is not None:
            return loaded
    created = u.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, folder, source)
    if created is None:
        raise RuntimeError("Could not duplicate " + path)
    return created


def refresh():
    require_no_play_session("Refreshing barren mountains terrain materials")
    master = u.load_asset(f"{SHARED}/M_BarrenMountains")
    native = u.load_asset(NATIVE_MASTER)
    if master is None or native is None:
        raise RuntimeError("Cannot load M_BarrenMountains or M_AcTerrainSplat")

    hlsl = Path(__file__).with_name("barren_mountains.hlsl").read_text(encoding="ascii")
    expected_code = hlsl + "\n" + str(_layer_node(native).get_editor_property("code"))
    layer = _layer_node(master)
    if str(layer.get_editor_property("code")) != expected_code:
        with batch(master) as build:
            quiet(layer, "code", expected_code)
        if build.errors:
            raise RuntimeError("M_BarrenMountains compile failed: " + str(build.errors))

    master_errors = list(u.AcHoltburgPreviewLibrary.verify_material_shader_maps(master) or [])
    if master_errors:
        raise RuntimeError("M_BarrenMountains shader verify failed: " + str(master_errors))
    if not ASSETS.save_loaded_asset(master, only_if_is_dirty=False):
        raise RuntimeError("Could not save M_BarrenMountains")

    black = u.load_asset("/Engine/EngineResources/Black")
    verified = 0
    for quality in ("Off", "Low", "High", "Ultra"):
        for family in ("Common", "Tundra", "NoVolcanic", "Volcanic"):
            suffix = f"{family}_{quality}"
            name = f"MI_BarrenMountains_{suffix}"
            if family == "Tundra":
                parent = u.load_asset(f"{NATIVE_VARIANTS}/MI_AcSurfaceTerrain_Common_{quality}")
                if parent is None:
                    raise RuntimeError(f"Missing MI_AcSurfaceTerrain_Common_{quality}")
                variant = _load_or_dup(SHARED, name, parent)
                EDIT.set_material_instance_parent(variant, master)
                EDIT.set_material_instance_static_switch_parameter_value(variant, "VolcanicLayerEnabled", False)
                EDIT.set_material_instance_static_switch_parameter_value(variant, "TundraCompositionEnabled", True)
                EDIT.set_material_instance_static_switch_parameter_value(variant, "ObsidianLayerEnabled", False)
                EDIT.set_material_instance_texture_parameter_value(variant, "TundraContactMask", black)
                EDIT.set_material_instance_texture_parameter_value(variant, "SlatePaintMask", black)
                EDIT.set_material_instance_vector_parameter_value(variant, "TundraAtlasBounds", u.LinearColor(0, 0, 1, 1))
                EDIT.update_material_instance(variant)
            else:
                variant = u.load_asset(f"{SHARED}/{name}")
                if variant is None:
                    raise RuntimeError("Missing variant " + name)
            v_errors = list(u.AcHoltburgPreviewLibrary.verify_material_shader_maps(variant) or [])
            if v_errors:
                raise RuntimeError(f"Variant {name} shader verify failed: {v_errors}")
            if family == "Tundra":
                if not ASSETS.save_loaded_asset(variant, only_if_is_dirty=False):
                    raise RuntimeError("Could not save " + name)
            st = EDIT.get_statistics(variant)
            print(f"BARREN_MTN_VERIFIED {name:34s} PS={st.num_pixel_shader_instructions:5d} TexPS={st.num_pixel_texture_samples:2d} Sam={st.num_samplers:2d}")
            verified += 1
    print(f"BARREN_MTN_REFRESH_DONE variants={verified}")


if __name__ == "__main__":
    refresh()
