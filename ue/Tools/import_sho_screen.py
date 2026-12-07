"""Save the accepted Sho screen from its hashed, self-contained runtime payload."""
from pathlib import Path
import sys
import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_screen_catalog as screen
from import_shared_town_art import save_material
from import_tower_house import create_mesh
from material_graph_edit import require_no_play_session
import collision_lod
import sho_screen_material


def build():
    require_no_play_session('Importing the permanent Sho screen')
    payload, data = screen.validate_source()
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(screen.SOURCE/'painting.png'),destination_path=screen.ASSET_ROOT,
            destination_name='T_Painting',automated=True,replace_existing=True,save=False,
            factory=unreal.TextureFactory()).items():
        task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(screen.TEXTURE_PATH)
    if not isinstance(texture,unreal.Texture2D):
        raise RuntimeError('Screen painting import failed')
    for key, value in dict(srgb=True,never_stream=False,virtual_texture_streaming=False,
            compression_settings=unreal.TextureCompressionSettings.TC_DEFAULT,compression_no_alpha=True,
            power_of_two_mode=unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO,
            mip_gen_settings=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP,
            address_x=unreal.TextureAddress.TA_CLAMP,address_y=unreal.TextureAddress.TA_CLAMP).items():
        texture.set_editor_property(key,value)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=False):
        raise RuntimeError('Cannot save the screen painting')
    finish = save_material(sho_screen_material.build(screen.SOURCE,texture),screen.MATERIAL_PATH)
    path = screen.MESH_PATH.split('.')[0]
    mesh = create_mesh(data['lods'][0],finish,path)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    scratch_path = screen.ASSET_ROOT+'/SM_ImportLOD'
    try:
        for level, geometry in enumerate(data['lods'][1:],1):
            scratch = create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True) != level:
                raise RuntimeError('Cannot install screen LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
        raise RuntimeError('Cannot configure screen LODs')
    for level in range(3):
        settings = editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        settings.generate_lightmap_u_vs=False
        settings.recompute_normals=False
        settings.recompute_tangents=False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',False)
    collision_lod.apply(mesh)
    if [mesh.get_num_triangles(i) for i in range(3)] != payload['triangles']:
        raise RuntimeError('Screen import changed the accepted topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save the screen mesh')
    print('SHO_SCREEN_SAVED',screen.MESH_PATH,payload['triangles'])


if __name__=='__main__':
    build()
