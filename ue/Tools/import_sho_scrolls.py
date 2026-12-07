"""Save four posed scroll mounts, sharing one shader and two authored maps."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_scroll_catalog as scrolls
from import_shared_town_art import save_material
from import_tower_house import create_mesh
from material_graph_edit import require_no_play_session
import collision_lod
import sho_scroll_material


def build():
    require_no_play_session('Importing permanent Sho wall scrolls')
    payload,meshes=scrolls.validate_source()
    textures={'Wood':unreal.load_asset(scrolls.TEXTURES['Wood'])}
    if not textures['Wood']:
        raise RuntimeError('Missing shared authored golden timber')
    for pin,filename,srgb,compression in [('Backing','parchment-base.png',True,unreal.TextureCompressionSettings.TC_DEFAULT),
            ('Response','parchment-response.png',False,unreal.TextureCompressionSettings.TC_BC7)]:
        task=unreal.AssetImportTask()
        name=scrolls.TEXTURES[pin].rsplit('/',1)[1]
        for key,value in dict(filename=str(scrolls.SOURCE/filename),destination_path=scrolls.ASSET_ROOT,destination_name=name,
                automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=unreal.load_asset(scrolls.TEXTURES[pin])
        if not isinstance(texture,unreal.Texture2D):
            raise RuntimeError('Missing scroll map '+name)
        for key,value in dict(srgb=srgb,compression_settings=compression,never_stream=False,virtual_texture_streaming=False,
                compression_no_alpha=pin=='Backing',mip_gen_settings=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP,
                address_x=unreal.TextureAddress.TA_CLAMP,address_y=unreal.TextureAddress.TA_CLAMP).items():
            texture.set_editor_property(key,value)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=False):
            raise RuntimeError('Cannot save '+name)
        textures[pin]=texture
    finish=save_material(sho_scroll_material.build(scrolls.SOURCE,textures),scrolls.MATERIAL_PATH)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for key,data in meshes.items():
        mesh=create_mesh(data['lods'][0],finish,scrolls.MESHES[key])
        scratch_path=scrolls.ASSET_ROOT+'/SM_ImportLOD'
        try:
            for level,geometry in enumerate(data['lods'][1:],1):
                scratch=create_mesh(geometry,finish,scratch_path)
                if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                    raise RuntimeError('Cannot install wall-scroll LOD')
                unreal.EditorAssetLibrary.delete_asset(scratch_path)
        finally:
            if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
                unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if not editor.set_lod_screen_sizes(mesh,data['screen_sizes']):
            raise RuntimeError('Cannot configure scroll LOD thresholds')
        for level in range(3):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True
            settings.use_mikk_t_space=False
            settings.generate_lightmap_u_vs=False
            settings.recompute_normals=False
            settings.recompute_tangents=False
            editor.set_lod_build_settings(mesh,level,settings)
        surface=next(surface for route_key,surface in scrolls.ROUTES.values() if route_key==key)
        mesh.set_editor_property('static_materials',[unreal.StaticMaterial(
            material_interface=finish,material_slot_name='native_painting_0x%08X'%surface)])
        editor.remove_collisions(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',False)
        collision_lod.apply(mesh)
        if [mesh.get_num_triangles(i) for i in range(3)]!=payload['triangles']:
            raise RuntimeError('Scroll topology changed during import')
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save '+key)
        print('SHO_SCROLL_SAVED',key,payload['triangles'])


if __name__=='__main__':
    build()
