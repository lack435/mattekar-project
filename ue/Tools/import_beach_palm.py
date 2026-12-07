"""Save the accepted palm and authored LODs from the self-contained public payload."""
from pathlib import Path
import sys

import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.beach_palm_catalog import SOURCE,ASSET_ROOT,MESH_PATH,validate_source
from import_trader_shack import create_mesh
from import_shared_town_art import save_material
from material_graph_edit import require_no_play_session
from preview_beach_palms import material


def build():
    require_no_play_session('Importing permanent beach palm')
    data=validate_source()
    finish=save_material(material(SOURCE),ASSET_ROOT+'/M_BeachPalm',two_sided=True)
    mesh=create_mesh(data['lods'][0],finish,MESH_PATH.split('.')[0])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # Use a saved-path scratch mesh: rebuilding fast-built transient LODs can
    # discard their render buffers (#3387). The scratch package never ships.
    scratch_path=ASSET_ROOT+'/SM_ImportLOD'
    try:
        for level,geometry in enumerate(data['lods'][1:],1):
            scratch=create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install authored palm LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods()!=5 or not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
        raise RuntimeError('Cannot configure palm LOD chain')
    for level in range(5):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        settings.generate_lightmap_u_vs=False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    # At the smallest native placement (0.7x), 90 cm world-space frond motion
    # plus scaled trunk sway needs less than 140 cm of mesh-space padding.
    for name in ('positive_bounds_extension','negative_bounds_extension'):
        mesh.set_editor_property(name,unreal.Vector(140,140,140))
    counts=[mesh.get_num_triangles(level) for level in range(5)]
    if counts!=[len(g['triangles'])//3 for g in data['lods']] or any(mesh.get_num_sections(i)!=1 for i in range(5)):
        raise RuntimeError('Palm import changed authored topology or material sections')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save permanent palm')
    print('PALM_IMPORT_PASS',MESH_PATH,counts)


if __name__=='__main__':build()
