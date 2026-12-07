"""Save the approved vent from public hash-checked source inputs, with four authored LODs."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_vent_catalog import SOURCE,ROOT,ASSET,MESH_PATH,validate_source
import volcanic_vent_material


def import_mesh(source,root,manager,parameters):
    if not manager.import_asset(root,manager.create_source_data(str(source)),parameters):
        raise RuntimeError('Cannot import '+source.name)
    manager.wait_until_all_tasks_done(False)
    mesh=unreal.load_asset(root+'/'+source.stem+'/StaticMeshes/'+source.stem)
    if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Missing imported '+source.stem)
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the permanent vent')
    record=validate_source();tools=unreal.AssetToolsHelpers.get_asset_tools()
    task=unreal.AssetImportTask()
    for name,value in dict(filename=str(SOURCE/'vent-crust-surface.png'),destination_path=ROOT+'/Textures',
            destination_name='T_VentCrustSurface',automated=True,replace_existing=True,save=False,
            factory=unreal.TextureFactory()).items():task.set_editor_property(name,value)
    tools.import_asset_tasks([task]);texture=unreal.load_asset(ROOT+'/Textures/T_VentCrustSurface')
    assert isinstance(texture,unreal.Texture2D)
    for name,value in dict(srgb=False,compression_settings=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
            mip_gen_settings=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP,
            address_x=unreal.TextureAddress.TA_WRAP,address_y=unreal.TextureAddress.TA_WRAP,never_stream=False).items():
        texture.set_editor_property(name,value)
    materials=[]
    for role in ('Rock','Lava'):
        name='M_Vent'+role;material=unreal.load_asset(ROOT+'/Materials/'+name)
        if not material:material=tools.create_asset(name,ROOT+'/Materials',unreal.Material,unreal.MaterialFactoryNew())
        volcanic_vent_material.build(material,role,SOURCE,texture);materials.append(material)
    assets='/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf='/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline=unreal.load_object(None,assets)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    common=pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs',True);common.set_editor_property('use_high_precision_tangent_basis',False)
    parameters=unreal.ImportAssetParameters();parameters.is_automated=True;parameters.replace_existing=True
    parameters.override_pipelines=[unreal.SoftObjectPath(assets),unreal.SoftObjectPath(gltf)]
    manager=unreal.InterchangeManager.get_interchange_manager_scripted()
    mesh=import_mesh(SOURCE/record['lods'][0]['file'],ROOT,manager,parameters)
    slots=[unreal.StaticMaterial(material_interface=m,material_slot_name=role)
           for role,m in zip(('Rock','Lava'),materials)]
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
    temporary='/Game/__VolcanicVentLODImport'
    for level in range(1,4):
        lod=import_mesh(SOURCE/record['lods'][level]['file'],temporary,manager,parameters)
        lod.set_editor_property('static_materials',slots)
        assert editor.set_lod_from_static_mesh(mesh,level,lod,0,True)==level
    assert mesh.get_num_lods()==4 and editor.set_lod_screen_sizes(mesh,record['screen_sizes'])
    for level,lod in enumerate(record['lods']):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_high_precision_tangent_basis=False
        settings.generate_lightmap_u_vs=False;settings.recompute_normals=False;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,level,settings)
        assert mesh.get_num_triangles(level)==lod['triangles']
        assert editor.get_num_uv_channels(mesh,level)==2 and mesh.get_num_sections(level)==2
    editor.remove_collisions(mesh);mesh.set_editor_property('lod_for_collision',3)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    for value in (texture,*materials,mesh):
        assert unreal.EditorAssetLibrary.save_loaded_asset(value,only_if_is_dirty=False)
    assert unreal.EditorAssetLibrary.delete_directory(temporary)
    unused=ROOT+'/'+ASSET+'/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        assert unreal.EditorAssetLibrary.delete_directory(unused)
    print('VOLCANIC_VENT_SAVED',MESH_PATH,[mesh.get_num_triangles(i) for i in range(4)])


if __name__=='__main__':build()
