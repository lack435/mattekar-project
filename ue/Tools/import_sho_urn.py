"""Save the accepted Sho urn, glaze maps and authored automatic LODs."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_urn_catalog as urn
from import_shared_town_art import save_material
from import_tower_house import create_mesh
from material_graph_edit import require_no_play_session
import collision_lod
import sho_urn_material


def build():
    require_no_play_session('Importing the permanent Sho urn')
    payload,data=urn.validate_source()
    textures={}
    for pin,filename,srgb,compression in [('Plate','glaze.png',True,unreal.TextureCompressionSettings.TC_DEFAULT),
            ('Relief','glaze-normal.png',False,unreal.TextureCompressionSettings.TC_DEFAULT),
            ('Rough','glaze-roughness.png',False,unreal.TextureCompressionSettings.TC_GRAYSCALE)]:
        task=unreal.AssetImportTask()
        name=urn.TEXTURES[pin].rsplit('/',1)[1]
        for key,value in dict(filename=str(urn.SOURCE/filename),destination_path=urn.ASSET_ROOT,destination_name=name,
                automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=unreal.load_asset(urn.TEXTURES[pin])
        if not isinstance(texture,unreal.Texture2D):
            raise RuntimeError('Urn texture import failed: '+name)
        for key,value in dict(srgb=srgb,compression_settings=compression,never_stream=False,
                virtual_texture_streaming=False,compression_no_alpha=True,
                power_of_two_mode=unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO,
                mip_gen_settings=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP,
                address_x=unreal.TextureAddress.TA_WRAP,address_y=unreal.TextureAddress.TA_CLAMP).items():
            texture.set_editor_property(key,value)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=False):
            raise RuntimeError('Cannot save the urn map '+name)
        textures[pin]=texture
    finish=save_material(sho_urn_material.build(urn.SOURCE,textures),urn.MATERIAL_PATH)
    mesh=create_mesh(data['lods'][0],finish,urn.MESH_PATH.split('.')[0])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    scratch_path=urn.ASSET_ROOT+'/SM_ImportLOD'
    try:
        for level,geometry in enumerate(data['lods'][1:],1):
            scratch=create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install urn LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
        raise RuntimeError('Cannot configure urn LODs')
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
        raise RuntimeError('Urn import changed the accepted topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save the urn mesh')
    print('SHO_URN_SAVED',urn.MESH_PATH,payload['triangles'])


if __name__=='__main__':
    build()
