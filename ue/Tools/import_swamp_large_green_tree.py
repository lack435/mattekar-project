"""Save the approved large green wetland tree from public authored inputs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
ASSET='temperate-swamp-large-green-tree'
ROOT='/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def checked(path,identity):
    if hashlib.sha256(path.read_bytes()).hexdigest()!=identity:
        raise RuntimeError('Large green tree source hash mismatch: '+path.name)
    return path


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the large green tree')
    record=json.loads((SOURCE/(ASSET+'.provenance.json')).read_bytes())
    if record['provenance']!='ProjectAuthored' or record['spdx_license']!='MIT':
        raise RuntimeError('Large green tree requires project-authored MIT source')
    glb=checked(SOURCE/(ASSET+'.glb'),record['export']['sha256'])
    checked(SOURCE/(ASSET+'.mesh.json'),record['promotion']['sha256'])
    surface=record['surface']
    shader=checked(SOURCE/surface['bark_shader']['file'],surface['bark_shader']['sha256']).read_text(encoding='ascii')
    bark_texture=unreal.load_asset(surface['shared_bark_texture'])
    leaf_texture=unreal.load_asset(surface['shared_leaf_detail_texture'])
    leaves=unreal.load_asset(surface['shared_leaf_master'])
    if not all((bark_texture,leaf_texture,leaves)):
        raise RuntimeError('Missing shared authored wetland surfaces')
    name='M_SwampLargeGreenBark'
    bark=unreal.load_asset(ROOT+'/'+name) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name,ROOT,unreal.Material,unreal.MaterialFactoryNew())
    from swamp_yellow_tree_material import build as build_material
    build_material(bark,'Bark',bark_texture,leaf_texture,shader)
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
    if not manager.import_asset(ROOT,manager.create_source_data(str(glb)),parameters):
        raise RuntimeError('Large green tree GLB import failed')
    manager.wait_until_all_tasks_done(False)
    mesh=unreal.load_asset(ROOT+'/'+ASSET+'/StaticMeshes/'+ASSET)
    if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Missing large green tree mesh')
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=value,
        material_slot_name=role) for role,value in zip(('Bark','Leaves'),(bark,leaves))])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite=mesh.get_editor_property('nanite_settings');nanite.enabled=True
    mesh.set_editor_property('nanite_settings',nanite)
    nanite.enabled=False;nanite.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles=1;nanite.fallback_relative_error=0
    editor.set_nanite_settings(mesh,nanite,apply_changes=True)
    from temperate_conifer_authored_lods import install
    install(mesh)
    editor.remove_collisions(mesh);mesh.set_editor_property('lod_for_collision',3)
    padding=max(450,record['geometry']['maximum_wind_offset_cm'])
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(padding,padding,padding))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(padding,padding,padding))
    counts=[]
    for level in range(4):
        lod_name=ASSET+('-lod'+str(level) if level else '')
        expected=json.loads((SOURCE/(lod_name+'.provenance.json')).read_bytes())['geometry']['triangles']
        count=mesh.get_num_triangles(level)
        if count!=expected or editor.get_num_uv_channels(mesh,level)!=3:
            raise RuntimeError('Large green tree LOD topology/UV mismatch')
        if {editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))}!={0,1}:
            raise RuntimeError('Large green tree LOD lost a material section')
        counts.append(count)
    for value in (bark,mesh):
        if not unreal.EditorAssetLibrary.save_loaded_asset(value,only_if_is_dirty=False):
            raise RuntimeError('Cannot save large green tree asset: '+value.get_path_name())
    unused=ROOT+'/'+ASSET+'/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        if not unreal.EditorAssetLibrary.delete_directory(unused):raise RuntimeError('Cannot remove owned GLB material stubs')
    print('LARGE_GREEN_TREE_SAVED',counts)


if __name__=='__main__':build()
