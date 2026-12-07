"""Refresh the terrain sampling graph and its saved surface-quality variants.

Run outside PIE. The normal base-content builder applies the same optimization.
"""
import importlib
import os
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from terrain_sampling_optimization import specialize_volcanic_layer, specialize_tundra_layer


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before updating saved terrain materials')
    previous = os.environ.get('AC_IMPORT_ASSETS_LIBRARY')
    os.environ['AC_IMPORT_ASSETS_LIBRARY'] = '1'
    try:
        import import_assets
        importlib.reload(import_assets)
    finally:
        if previous is None:
            os.environ.pop('AC_IMPORT_ASSETS_LIBRARY', None)
        else:
            os.environ['AC_IMPORT_ASSETS_LIBRARY'] = previous
    material = unreal.load_asset(import_assets.RUNTIME_CONTENT_ROOT + '/M_AcTerrainSplat')
    if material is None:
        raise RuntimeError('Build runtime base content before optimizing terrain')
    count = specialize_volcanic_layer(material)
    count += specialize_tundra_layer(material)
    unreal.MaterialEditingLibrary.delete_unused_expressions(material)
    unreal.MaterialEditingLibrary.recompile_material(material)
    import_assets.verify_shader_maps([material])
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError('Failed to save optimized terrain material')
    import_assets.build_surface_shader_variants(
        unreal.AssetToolsHelpers.get_asset_tools(), families={'terrain'})
    unreal.log(f'[terrain] added {count} regional switch; terrain variants saved')


if __name__ == '__main__':
    build()
