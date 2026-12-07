"""Save the accepted conifer, original materials and four authored distance LODs."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_conifer_catalog import SOURCE,ROOT,ASSET,MESH_PATH,validate_source
import volcanic_conifer_material


def import_mesh(source,root,manager,parameters):
    assert manager.import_asset(root,manager.create_source_data(str(source)),parameters)
    manager.wait_until_all_tasks_done(False)
    mesh=unreal.load_asset(root+'/'+source.stem+'/StaticMeshes/'+source.stem)
    if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Missing conifer mesh '+source.stem)
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the permanent conifer')
    record=validate_source();tools=unreal.AssetToolsHelpers.get_asset_tools();maps={}
    for role in ('basecolor','normal','mask'):
        task=unreal.AssetImportTask();task.filename=str(SOURCE/('bark-lesions-'+role+'.png'))
        task.destination_path=ROOT+'/Textures';task.destination_name='T_ConiferBark_'+role
        task.automated=True;task.replace_existing=True;task.save=False;task.factory=unreal.TextureFactory()
        tools.import_asset_tasks([task]);texture=unreal.load_asset(task.destination_path+'/'+task.destination_name)
        assert isinstance(texture,unreal.Texture2D)
        texture.set_editor_property('srgb',role=='basecolor')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP if role=='normal' else
            unreal.TextureCompressionSettings.TC_MASKS if role=='mask' else unreal.TextureCompressionSettings.TC_DEFAULT)
        if role=='normal':texture.set_editor_property('flip_green_channel',True)
        maps[role]=texture
    materials=[]
    for role in ('Bark','Needles'):
        name='M_Conifer'+role;material=unreal.load_asset(ROOT+'/Materials/'+name)
        if not material:material=tools.create_asset(name,ROOT+'/Materials',unreal.Material,unreal.MaterialFactoryNew())
        volcanic_conifer_material.build(material,role,maps);materials.append(material)
    assets='/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    pipeline=unreal.load_object(None,assets)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    common=pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs',True);common.set_editor_property('use_high_precision_tangent_basis',False)
    parameters=unreal.ImportAssetParameters();parameters.is_automated=True;parameters.replace_existing=True
    parameters.override_pipelines=[unreal.SoftObjectPath(assets),unreal.SoftObjectPath('/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline')]
    manager=unreal.InterchangeManager.get_interchange_manager_scripted()
    mesh=import_mesh(SOURCE/record['lods'][0]['file'],ROOT,manager,parameters)
    slots=[unreal.StaticMaterial(material_interface=m,material_slot_name=role) for role,m in zip(('Bark','Needles'),materials)]
    mesh.set_editor_property('static_materials',slots)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite=mesh.get_editor_property('nanite_settings');nanite.enabled=True
    mesh.set_editor_property('nanite_settings',nanite)
    nanite.enabled=False;nanite.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles=1;nanite.fallback_relative_error=0
    editor.set_nanite_settings(mesh,nanite,apply_changes=True)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
    setting=unreal.StaticMeshReductionSettings();setting.percent_triangles=1;setting.screen_size=1
    options.reduction_settings=[setting]
    assert editor.set_lods_with_notification(mesh,options,False)==1
    temporary='/Game/__VolcanicConiferLODImport'
    for level in (1,2,3):
        lod=import_mesh(SOURCE/record['lods'][level]['file'],temporary,manager,parameters)
        lod.set_editor_property('static_materials',slots)
        assert editor.set_lod_from_static_mesh(mesh,level,lod,0,True)==level
    assert editor.set_lod_screen_sizes(mesh,record['screen_sizes'])
    for level,lod in enumerate(record['lods']):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_high_precision_tangent_basis=False
        settings.generate_lightmap_u_vs=False;settings.recompute_normals=False;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,level,settings)
        assert mesh.get_num_triangles(level)==lod['triangles'] and editor.get_num_uv_channels(mesh,level)==3
    for key in ('positive_bounds_extension','negative_bounds_extension'):
        mesh.set_editor_property(key,unreal.Vector(65,65,65))
    editor.remove_collisions(mesh);mesh.set_editor_property('lod_for_collision',3)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    for value in (*maps.values(),*materials,mesh):
        assert unreal.EditorAssetLibrary.save_loaded_asset(value,only_if_is_dirty=False)
    assert unreal.EditorAssetLibrary.delete_directory(temporary)
    for folder in ('Materials','Textures'):
        unused=ROOT+'/'+ASSET+'/'+folder
        if unreal.EditorAssetLibrary.does_directory_exist(unused):assert unreal.EditorAssetLibrary.delete_directory(unused)
    print('VOLCANIC_CONIFER_SAVED',MESH_PATH,[mesh.get_num_triangles(i) for i in range(4)])


if __name__=='__main__':build()
