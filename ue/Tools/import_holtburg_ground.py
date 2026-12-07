"""Refresh only the promoted Holtburg expression and its saved tier variants.

The complete terrain graph belongs to the normal base-content build. Recreating
that live graph compiles incomplete intermediate states and can exhaust memory.
"""
import importlib
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import holtburg_authored
holtburg_authored._sources.cache_clear()
previous = os.environ.get("AC_IMPORT_ASSETS_LIBRARY")
os.environ["AC_IMPORT_ASSETS_LIBRARY"] = "1"
try:
    import import_assets
    import holtburg_stone
    from tools.biome import holtburg_common
    import holtburg_ground_material
    importlib.reload(holtburg_stone)
    importlib.reload(holtburg_common)
    importlib.reload(holtburg_ground_material)
    importlib.reload(import_assets)
finally:
    if previous is None:
        os.environ.pop("AC_IMPORT_ASSETS_LIBRARY", None)
    else:
        os.environ["AC_IMPORT_ASSETS_LIBRARY"] = previous

root = import_assets.RUNTIME_CONTENT_ROOT
material = unreal.load_asset(root + '/M_AcTerrainSplat')
if not material:
    raise RuntimeError('Build runtime base content before refreshing Holtburg')
holtburg_ground_material.refresh_node(material, holtburg_ground_material.find_node(material))
unreal.MaterialEditingLibrary.recompile_material(material)
if not unreal.EditorAssetLibrary.save_loaded_asset(material):
    raise RuntimeError('Failed to save Holtburg ground material')
import_assets.build_surface_shader_variants(unreal.AssetToolsHelpers.get_asset_tools(), families={'terrain'})
unreal.log('[holtburg] promoted ground expression and terrain tier variants saved')
