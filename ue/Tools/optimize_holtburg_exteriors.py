"""Update saved cottage/tavern derivatives without rebuilding authored LOD0.

Run outside PIE. The normal importers apply the same settings on a clean import.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_texture_settings import configure
from import_holtburg_grocer import (ROOT, TAVERN, require, save, configure_thatch_lods,
                                   remove_unused_thatch_orm)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before updating saved exterior assets')
    for root, names in ((ROOT, ('T_Thatch_base', 'T_Thatch_normal')),
                        (TAVERN, ('T_Roof_base', 'T_Roof_normal', 'T_Foundation_base',
                                  'T_Foundation_normal', 'T_Foundation_orm'))):
        for name in names:
            texture = require(root + name)
            configure(texture, name.endswith('_base'))
            save(texture)
    remove_unused_thatch_orm(require(ROOT + 'M_Thatch'))
    mortar = require(TAVERN + 'M_Mortar')
    mortar.set_editor_property('used_with_instanced_static_meshes', True)
    unreal.MaterialEditingLibrary.recompile_material(mortar)
    save(mortar)
    for role in ('east', 'west', 'fiber_east', 'fiber_west', 'ridge', 'ridge_ties'):
        asset = require(ROOT + 'SM_Thatch_' + role)
        configure_thatch_lods(asset)
        save(asset)
        print('THATCH_LODS', role, [asset.get_num_triangles(i) for i in range(4)])
    unused = ROOT + 'T_Thatch_orm'
    if unreal.EditorAssetLibrary.does_asset_exist(unused):
        references = unreal.EditorAssetLibrary.find_package_referencers_for_asset(unused, True)
        if references:
            raise RuntimeError('Unexpected unused ORM references: ' + str(references))
        if not unreal.EditorAssetLibrary.delete_asset(unused):
            raise RuntimeError('Cannot remove unused thatch ORM')
    print('HOLTBURG_EXTERIORS_OPTIMIZED')


if __name__ == '__main__':
    build()
