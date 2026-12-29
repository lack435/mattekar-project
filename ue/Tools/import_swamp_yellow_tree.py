"""Rebuild the approved wetland tree entirely from public SourceArt."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

TOOLS=Path(__file__).resolve().parent
sys.path.insert(0,str(TOOLS))
ASSET='temperate-swamp-yellow-tree'
ROOT='/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def checked(path,identity):
    if hashlib.sha256(path.read_bytes()).hexdigest()!=identity:
        raise RuntimeError('Wetland source hash mismatch: '+path.name)
    return path


def texture(record,name):
    task=unreal.AssetImportTask()
    path=checked(SOURCE/record['file'],record['sha256'])
    for key,value in dict(filename=str(path),destination_path=ROOT+'/'+ASSET+'/Textures',
            destination_name=name,automated=True,replace_existing=True,save=False,
            factory=unreal.TextureFactory()).items():task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result=unreal.load_asset(ROOT+'/'+ASSET+'/Textures/'+name)
    if not result:raise RuntimeError('Wetland texture import failed: '+name)
    result.set_editor_property('srgb',record['srgb'])
    result.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_BC7)
    result.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    result.set_editor_property('never_stream',False)
    return result


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the wetland tree')
    record=json.loads((SOURCE/(ASSET+'.provenance.json')).read_bytes())
    if record['provenance']!='ProjectAuthored' or record['spdx_license']!='MIT':
        raise RuntimeError('Wetland tree must be project-authored MIT source')
    glb=checked(SOURCE/(ASSET+'.glb'),record['export']['sha256'])
    checked(SOURCE/(ASSET+'.mesh.json'),record['promotion']['sha256'])
    surface=record['surface']
    bark=texture(surface['bark'],'T_SwampYellowBark')
    leaf=texture(surface['leaf_detail'],'T_SwampYellowLeafDetail')
    shader=checked(SOURCE/surface['bark_shader']['file'],surface['bark_shader']['sha256']).read_text(encoding='ascii')
    from swamp_yellow_tree_material import build as build_material
    materials=[]
    asset_tools=unreal.AssetToolsHelpers.get_asset_tools()
    shared_leaf=surface.get('shared_leaf_master')
    bark_mat=unreal.load_asset(ROOT+'/M_SwampYellowBark') or asset_tools.create_asset(
        'M_SwampYellowBark',ROOT,unreal.Material,unreal.MaterialFactoryNew())
    build_material(bark_mat,'Bark',bark,leaf,shader)
    materials.append(bark_mat)
    if shared_leaf:
        leaf_mat=unreal.load_asset(shared_leaf)
        if not leaf_mat:raise RuntimeError('Missing shared wetland leaf master: '+shared_leaf)
        materials.append(leaf_mat)
    else:
        leaf_mat=unreal.load_asset(ROOT+'/M_SwampYellowLeaves') or asset_tools.create_asset(
            'M_SwampYellowLeaves',ROOT,unreal.Material,unreal.MaterialFactoryNew())
        build_material(leaf_mat,'Leaves',bark,leaf,shader)
        materials.append(leaf_mat)
    assets='/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf='/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline=unreal.load_object(None,assets)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    common=pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs',True)
    common.set_editor_property('use_high_precision_tangent_basis',False)
    parameters=unreal.ImportAssetParameters()
    parameters.is_automated=True;parameters.replace_existing=True
    parameters.override_pipelines=[unreal.SoftObjectPath(assets),unreal.SoftObjectPath(gltf)]
    manager=unreal.InterchangeManager.get_interchange_manager_scripted()
    assert manager.import_asset(ROOT,manager.create_source_data(str(glb)),parameters)
    manager.wait_until_all_tasks_done(False)
    mesh=unreal.load_asset(ROOT+'/'+ASSET+'/StaticMeshes/'+ASSET)
    if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Wetland mesh import failed')
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=value,
        material_slot_name=role) for role,value in zip(('Bark','Leaves'),materials)])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite=mesh.get_editor_property('nanite_settings')
    nanite.enabled=True;mesh.set_editor_property('nanite_settings',nanite)
    nanite.enabled=False;nanite.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles=1;nanite.fallback_relative_error=0
    editor.set_nanite_settings(mesh,nanite,apply_changes=True)
    from temperate_conifer_authored_lods import install
    install(mesh)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision',3)
    padding=max(140,record['geometry']['maximum_wind_offset_cm'])
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(padding,padding,padding))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(padding,padding,padding))
    counts=[]
    for level in range(len(record['lod']['screen_sizes'])):
        name=ASSET+('-lod'+str(level) if level else '')
        expected=json.loads((SOURCE/(name+'.provenance.json')).read_bytes())['geometry']['triangles']
        count=mesh.get_num_triangles(level)
        if count!=expected or editor.get_num_uv_channels(mesh,level)!=3:
            raise RuntimeError('Wetland LOD topology/UV mismatch: '+str(level))
        if {editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))}!={0,1}:
            raise RuntimeError('Wetland LOD lost bark or leaf section')
        counts.append(count)
    to_save=[bark,leaf,bark_mat,mesh] if shared_leaf else [bark,leaf,*materials,mesh]
    for value in to_save:
        if not unreal.EditorAssetLibrary.save_loaded_asset(value,only_if_is_dirty=False):
            raise RuntimeError('Wetland save failed: '+value.get_path_name())
    unused=ROOT+'/'+ASSET+'/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        if not unreal.EditorAssetLibrary.delete_directory(unused):raise RuntimeError('Cannot remove unused GLB material stubs')
    print('WETLAND_TREE_SAVED',counts)


if __name__=='__main__':build()
