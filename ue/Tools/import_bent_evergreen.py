"""Rebuild the approved bent evergreen entirely from public SourceArt."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

TOOLS=Path(__file__).resolve().parent
sys.path.insert(0,str(TOOLS))
ASSET='temperate-bent-evergreen-tree'
ROOT='/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def checked(path,identity):
    if hashlib.sha256(path.read_bytes()).hexdigest()!=identity:
        raise RuntimeError('Bent evergreen source hash mismatch: '+path.name)
    return path


def texture(record,name):
    task=unreal.AssetImportTask()
    path=checked(SOURCE/record['file'],record['sha256'])
    for key,value in dict(filename=str(path),destination_path=ROOT+'/'+ASSET+'/Textures',
            destination_name=name,automated=True,replace_existing=True,save=False,
            factory=unreal.TextureFactory()).items():task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result=unreal.load_asset(ROOT+'/'+ASSET+'/Textures/'+name)
    if not result:raise RuntimeError('Bent evergreen texture import failed: '+name)
    result.set_editor_property('srgb',record['srgb'])
    result.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_BC7)
    result.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    result.set_editor_property('never_stream',False)
    return result


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the bent evergreen')
    record=json.loads((SOURCE/(ASSET+'.provenance.json')).read_bytes())
    if record['provenance']!='ProjectAuthored' or record['spdx_license']!='MIT':
        raise RuntimeError('Bent evergreen tree must be project-authored MIT source')
    glb=checked(SOURCE/(ASSET+'.glb'),record['export']['sha256'])
    checked(SOURCE/(ASSET+'.mesh.json'),record['promotion']['sha256'])
    surface=record['surface']
    textures=[texture(surface[role],name) for role,name in (('bark_base','T_BentBarkBase'),
        ('bark_fields','T_BentBarkFields'),('needles','T_BentNeedles'))]
    textures[2].set_editor_property('do_scale_mips_for_alpha_coverage',True)
    textures[2].set_editor_property('alpha_coverage_thresholds',unreal.Vector4(0,0,0,.333))
    shader=checked(SOURCE/surface['bark_shader']['file'],surface['bark_shader']['sha256']).read_text(encoding='ascii')
    from bent_evergreen_material import build as build_material
    materials=[]
    asset_tools=unreal.AssetToolsHelpers.get_asset_tools()
    for role in ('Bark','Leaves'):
        name='M_BentEvergreen'+role
        material=unreal.load_asset(ROOT+'/'+name) or asset_tools.create_asset(
            name,ROOT,unreal.Material,unreal.MaterialFactoryNew())
        build_material(material,role,textures,shader,ROOT+'/'+ASSET);materials.append(material)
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
    if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Bent evergreen mesh import failed')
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
    padding=max(320,record['geometry']['maximum_wind_offset_cm'])
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(padding,padding,padding))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(padding,padding,padding))
    counts=[]
    for level in range(4):
        name=ASSET+('-lod'+str(level) if level else '')
        expected=json.loads((SOURCE/(name+'.provenance.json')).read_bytes())['geometry']['triangles']
        count=mesh.get_num_triangles(level)
        if count!=expected or editor.get_num_uv_channels(mesh,level)!=3:
            raise RuntimeError('Bent evergreen LOD topology/UV mismatch: '+str(level))
        if {editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))}!={0,1}:
            raise RuntimeError('Bent evergreen LOD lost bark or leaf section')
        counts.append(count)
    for value in [*textures,*materials,mesh]:
        if not unreal.EditorAssetLibrary.save_loaded_asset(value,only_if_is_dirty=False):
            raise RuntimeError('Bent evergreen save failed: '+value.get_path_name())
    unused=ROOT+'/'+ASSET+'/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        if not unreal.EditorAssetLibrary.delete_directory(unused):raise RuntimeError('Cannot remove unused GLB material stubs')
    print('BENT_EVERGREEN_SAVED',counts)


if __name__=='__main__':build()
