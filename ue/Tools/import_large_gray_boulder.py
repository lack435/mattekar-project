"""Save the accepted inward-fitted boulder, sharing the existing cave material."""
import json
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE));sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import cave_boulder_catalog as boulder
from import_tower_house import create_mesh
from material_graph_edit import require_no_play_session
import collision_lod


def build():
    require_no_play_session('Importing the large gray boulder')
    payload=boulder.validate_large_source()
    levels=json.loads((boulder.LARGE_SOURCE/'boulder-6cf.mesh.json').read_bytes())['lods']
    finish=unreal.load_asset(payload['material'])
    if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
        raise RuntimeError('The shared saved cave material is unavailable')
    path=boulder.LARGE_MESH_PATH.split('.')[0]
    mesh=create_mesh(levels[0],finish,path,520)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options=unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)<0:
        raise RuntimeError('Cannot initialize boulder LODs')
    for lod,geometry in enumerate(levels[1:],1):
        scratch_path=path+'_ImportLOD'
        scratch=create_mesh(geometry,finish,scratch_path,520)
        if editor.set_lod_from_static_mesh(mesh,lod,scratch,0,True)!=lod:
            raise RuntimeError('Cannot install boulder LOD '+str(lod))
        if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
            raise RuntimeError('Cannot remove the import scratch mesh')
    if not editor.set_lod_screen_sizes(mesh,payload['screen_sizes']):
        raise RuntimeError('Cannot configure boulder LOD thresholds')
    for lod in range(3):
        settings=editor.get_lod_build_settings(mesh,lod)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,lod,settings)
    mesh.set_editor_property('generate_mesh_distance_field',False)
    collision_lod.apply(mesh)
    if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]!=payload['triangles']:
        raise RuntimeError('Saved boulder topology differs from the accepted source')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save the large boulder')
    print('LARGE_BOULDER_SAVED',mesh.get_path_name(),payload['triangles'])


if __name__=='__main__':build()
