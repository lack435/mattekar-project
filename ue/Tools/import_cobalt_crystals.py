"""Save the approved six-shape family, its origin variants and three authored LODs from public inputs.

`build()` rebuilds the material, texture and every form. `build(meshes_only=True)` saves the forms
against the existing saved material and texture.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.cobalt_crystal_catalog import (SOURCE,ROOT,ORIGIN_VARIANTS,validate_source,
    variant_root,unreal_offset_cm)
from material_graph_edit import require_no_play_session
import cobalt_crystal_material

MATERIAL=ROOT+'/Materials/M_CobaltMineral'
TEXTURE=ROOT+'/Textures/T_CobaltMineralInterior'
TEMPORARY='/Game/__CobaltCrystalLODImport'


def build(meshes_only=False):
    require_no_play_session('Crystal family import')
    record=validate_source()
    if meshes_only:
        texture=unreal.load_asset(TEXTURE);material=unreal.load_asset(MATERIAL)
        assert isinstance(texture,unreal.Texture2D) and isinstance(material,unreal.Material)
    else:
        texture,material=build_material(record)
    manager=unreal.InterchangeManager.get_interchange_manager_scripted()
    pipeline_path='/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    pipeline=unreal.load_object(None,pipeline_path)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    common=pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs',True);common.set_editor_property('use_high_precision_tangent_basis',False)
    parameters=unreal.ImportAssetParameters();parameters.is_automated=True;parameters.replace_existing=True
    parameters.override_pipelines=[unreal.SoftObjectPath(pipeline_path),unreal.SoftObjectPath('/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline')]
    def import_mesh(path,root):
        assert manager.import_asset(root,manager.create_source_data(str(path)),parameters)
        manager.wait_until_all_tasks_done(False)
        mesh=unreal.load_asset(root+'/'+path.stem+'/StaticMeshes/'+path.stem)
        if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Missing crystal mesh '+path.stem)
        mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=material,material_slot_name='Mineral')])
        return mesh
    forms=[(ROOT,name,(0,0,0)) for name in record['assets']]
    forms+=[(variant_root(identity),name,offset) for identity,(name,offset) in ORIGIN_VARIANTS.items()]
    try:
        for root,name,offset in forms:
            # An origin variant is the same authored LOD chain translated at import, never re-authored.
            pipeline.set_editor_property('import_offset_translation',unreal.Vector(*unreal_offset_cm(offset)))
            save_form(record,root,name,import_mesh)
    finally:
        pipeline.set_editor_property('import_offset_translation',unreal.Vector(0,0,0))
    assert unreal.EditorAssetLibrary.delete_directory(TEMPORARY)
    if not meshes_only:
        for asset in (texture,material):assert unreal.EditorAssetLibrary.save_loaded_asset(asset,only_if_is_dirty=False)
    print('COBALT_CRYSTAL_FAMILY_SAVED',len(forms))


def build_material(record):
    tools=unreal.AssetToolsHelpers.get_asset_tools()
    task=unreal.AssetImportTask();task.filename=str(SOURCE/record['material']['interior_map'])
    task.destination_path=ROOT+'/Textures';task.destination_name='T_CobaltMineralInterior'
    task.automated=True;task.replace_existing=True;task.save=False;task.factory=unreal.TextureFactory()
    tools.import_asset_tasks([task]);texture=unreal.load_asset(TEXTURE)
    assert isinstance(texture,unreal.Texture2D)
    texture.set_editor_property('srgb',False)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_MASKS)
    texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION)
    texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    texture.set_editor_property('never_stream',True)
    texture.set_editor_property('max_texture_size',0)
    texture.set_editor_property('resize_during_build_x',1256)
    texture.set_editor_property('resize_during_build_y',1256)
    material=unreal.load_asset(MATERIAL)
    if not material:material=tools.create_asset('M_CobaltMineral',ROOT+'/Materials',unreal.Material,unreal.MaterialFactoryNew())
    cobalt_crystal_material.build(material,texture,SOURCE,record['material'])
    return texture,material


def save_form(record,root,name,import_mesh):
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    asset=record['assets'][name]
    mesh=import_mesh(SOURCE/asset['lods'][0]['file'],root)
    nanite=mesh.get_editor_property('nanite_settings');nanite.enabled=True
    mesh.set_editor_property('nanite_settings',nanite);nanite.enabled=False
    nanite.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles=1;nanite.fallback_relative_error=0
    editor.set_nanite_settings(mesh,nanite,apply_changes=True)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
    settings=unreal.StaticMeshReductionSettings();settings.percent_triangles=1;settings.screen_size=1
    options.reduction_settings=[settings]
    assert editor.set_lods_with_notification(mesh,options,False)==1
    for level in (1,2):
        lod=import_mesh(SOURCE/asset['lods'][level]['file'],TEMPORARY)
        assert editor.set_lod_from_static_mesh(mesh,level,lod,0,True)==level
    assert editor.set_lod_screen_sizes(mesh,record['screen_sizes'])
    for level,lod in enumerate(asset['lods']):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.recompute_normals=False;settings.generate_lightmap_u_vs=False
        settings.use_full_precision_u_vs=True;settings.use_high_precision_tangent_basis=False
        editor.set_lod_build_settings(mesh,level,settings)
        assert mesh.get_num_triangles(level)==lod['triangles'] and editor.get_num_uv_channels(mesh,level)==1
        for section in range(mesh.get_num_sections(level)):editor.set_lod_material_slot(mesh,level,section,0)
    editor.remove_collisions(mesh);mesh.set_editor_property('has_navigation_data',False)
    mesh.set_editor_property('lod_for_collision',2)
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False)
    for folder in ('Materials','Textures'):
        path=root+'/'+name+'/'+folder
        if unreal.EditorAssetLibrary.does_directory_exist(path):assert unreal.EditorAssetLibrary.delete_directory(path)
    print('COBALT_CRYSTAL_SAVED',root,name,[mesh.get_num_triangles(i) for i in range(3)])


if __name__=='__main__':build()
