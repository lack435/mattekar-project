"""Save the accepted V7 corner palm, its four authored LODs and surface tiers."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art import corner_palm_catalog as palm
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session
from preview_small_beach_palm import material
import collision_lod


def build():
    require_no_play_session('Importing the permanent corner palm')
    data = palm.validate_source()
    candidate = material(palm.SOURCE, 'palm.hlsl')
    candidate.set_editor_property('dithered_lod_transition', True)
    finish = save_material(candidate, palm.MATERIAL_PATH, two_sided=True)
    mesh = create_mesh(data['lods'][0], finish, palm.MESH_PATH.split('.')[0])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    scratch_path = palm.ASSET_ROOT + '/SM_ImportLOD'
    try:
        for level, geometry in enumerate(data['lods'][1:], 1):
            scratch = create_mesh(geometry, finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot install corner palm LOD ' + str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods() != 4 or not editor.set_lod_screen_sizes(mesh, data['screen_sizes']):
        raise RuntimeError('Cannot configure corner palm LOD chain')
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh, level, settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    collision_lod.apply(mesh)
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(90, 90, 90))
    counts = [mesh.get_num_triangles(level) for level in range(4)]
    if counts != [len(g['triangles']) // 3 for g in data['lods']]:
        raise RuntimeError('Corner palm import changed authored topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save corner palm mesh')
    print('CORNER_PALM_IMPORT_PASS', palm.MESH_PATH, counts)


if __name__ == '__main__':
    build()
