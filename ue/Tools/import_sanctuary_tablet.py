"""Save the accepted tablet solely from its public authored payload."""
from pathlib import Path
import sys

import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sanctuary_tablet_catalog as tablet
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import model_normal,quiet,require_no_play_session
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather
import collision_lod
import dungeon_lod


def build():
    require_no_play_session('Importing the permanent Sanctuary tablet')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not editor:
        raise RuntimeError('Import the tablet in the rendering editor outside PIE')
    data=tablet.validate_source()
    texture=unreal.load_asset(tablet.STONE_TEXTURE)
    if not texture:
        raise RuntimeError('Missing shared Sanctuary mineral texture')
    def extend(candidate):
        model_normal(candidate)
        quiet(candidate,'two_sided',False)
    candidate=material({'stone':{'base':texture}},tablet.SOURCE/'stone.hlsl',1,
                       model_space=True,exterior_weather={'response':weather.STONE},extend=extend)
    finish=save_material(candidate,tablet.MATERIAL_PATH)
    mesh=create_mesh(data['lods'][0],finish,tablet.MESH_PATH.split('.')[0])
    scratch_path=tablet.ASSET_ROOT+'/SM_ImportLOD'
    try:
        for level,geometry in enumerate(data['lods'][1:],1):
            scratch=create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install tablet LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    for level in range(4):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        settings.generate_lightmap_u_vs=False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    thresholds=dungeon_lod.apply(mesh)
    collision_lod.apply(mesh)
    counts=[mesh.get_num_triangles(i) for i in range(4)]
    if counts!=[len(row['triangles'])//3 for row in data['lods']]:
        raise RuntimeError('Saved tablet topology changed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save Sanctuary tablet')
    print('SANCTUARY_TABLET_IMPORT_PASS',counts,thresholds)


if __name__=='__main__':
    build()
