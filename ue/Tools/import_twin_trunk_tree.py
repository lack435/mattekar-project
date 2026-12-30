"""Import both forms of a painted tree, then assemble the matching winter meshes."""
import json
from pathlib import Path
import runpy
import sys

import unreal

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))


def build(asset='temperate-twin-trunk-broadleaf', material_name='M_temperate_twin_trunk_broadleaf'):
    from build_winter_trees import build as build_winter
    from painted_broadleaf import FORMS, verify_bark_channels
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the tree')
    result = runpy.run_path(str(TOOLS/'import_temperate_wind_tree.py'), init_globals={
        'TREE_ASSET': asset, 'TREE_FOLDER': 'TemperateCorner',
        'TREE_MATERIAL': material_name, 'TREE_BARK': False})
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, mesh in ((asset, result['mesh']), (FORMS[asset], result['variant_mesh'])):
        editor.remove_collisions(mesh)
        verify_bark_channels(mesh, asset)
        counts = []
        for level in range(mesh.get_num_lods()):
            key = name + ('-lod'+str(level) if level else '')
            record = json.loads((result['source']/(key+'.provenance.json')).read_bytes())
            count = mesh.get_num_triangles(level)
            if count != record['geometry']['triangles']:
                raise RuntimeError(f'{key} topology mismatch, {count} triangles')
            counts.append(count)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save tree '+mesh.get_path_name())
        unreal.log(f'PAINTED_TREE {name} {counts}')
        build_winter(name)


if __name__ == '__main__':
    build()
