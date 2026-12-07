"""Save the accepted low Sho table and automatic LODs from the hashed payload."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_table_catalog as table
from import_shared_town_art import save_material
from import_tower_house import create_mesh
from material_graph_edit import require_no_play_session
import collision_lod
import sho_table_material


def build():
    require_no_play_session('Importing the permanent Sho table')
    payload,data=table.validate_source()
    finish=save_material(sho_table_material.build(table.SOURCE),table.MATERIAL_PATH)
    mesh=create_mesh(data['lods'][0],finish,table.MESH_PATH.split('.')[0])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    scratch_path=table.ASSET_ROOT+'/SM_ImportLOD'
    try:
        for level,geometry in enumerate(data['lods'][1:],1):
            scratch=create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install table LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
        raise RuntimeError('Cannot configure table LODs')
    for level in range(3):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        settings.generate_lightmap_u_vs=False
        settings.recompute_normals=False
        settings.recompute_tangents=False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',False)
    collision_lod.apply(mesh)
    if [mesh.get_num_triangles(i) for i in range(3)]!=payload['triangles']:
        raise RuntimeError('Table import changed the accepted topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save the low table mesh')
    print('SHO_TABLE_SAVED',table.MESH_PATH,payload['triangles'])


if __name__=='__main__':
    build()
