"""Import the accepted brush/stone mesh and its continuous fieldstone surface."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import authored_surface_tiers

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSET = 'temperate-shrub-stones'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the brush')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    records = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert record['provenance']=='ProjectAuthored' and record['spdx_license']=='MIT'
        for suffix,key in (('.glb','export'),('.mesh.json','promotion')):
            if hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest()!=record[key]['sha256']:
                raise ValueError('Brush source differs from provenance: '+name+suffix)
        records.append(record)
    from shrub_stone_material import build as build_stone
    stone = build_stone(source)
    paths = [ROOT+'/M_temperate_world_fern',stone.get_path_name().split('.')[0]]
    if records[0]['surface']['shared_materials']!=paths:
        raise ValueError('Unexpected brush family surfaces')
    materials = [unreal.load_asset(path) for path in paths]
    assert all(materials), 'Import the existing fern and stone surfaces first'
    authored_surface_tiers.verify_shader_maps(materials)
    assets = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None,assets)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    common = pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs',True)
    common.set_editor_property('use_high_precision_tangent_basis',False)
    parameters = unreal.ImportAssetParameters()
    parameters.is_automated = True
    parameters.replace_existing = True
    parameters.override_pipelines = [unreal.SoftObjectPath(assets),unreal.SoftObjectPath(gltf)]
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    assert manager.import_asset(ROOT,manager.create_source_data(str(source/(ASSET+'.glb'))),parameters)
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    assert isinstance(mesh,unreal.StaticMesh)
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=material,
        material_slot_name=role) for role,material in zip(('Foliage','Stone'),materials)])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = True
    mesh.set_editor_property('nanite_settings',nanite)
    nanite.enabled = False
    nanite.fallback_target = unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles = 1
    nanite.fallback_relative_error = 0
    editor.set_nanite_settings(mesh,nanite,apply_changes=True)
    from temperate_conifer_authored_lods import install
    install(mesh)
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh,level)
        settings.recompute_normals = False
        settings.recompute_tangents = False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision',3)
    padding = records[0]['geometry']['maximum_wind_offset_cm']
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(padding,padding,padding))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(padding,padding,padding))
    for level,record in enumerate(records):
        assert mesh.get_num_triangles(level)==record['geometry']['triangles']
        assert editor.get_num_uv_channels(mesh,level)==3
        assert {editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))}=={0,1}
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False)
    unused = ROOT+'/'+ASSET+'/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        assert unreal.EditorAssetLibrary.delete_directory(unused)
    print('SHRUB_STONES_BRUSH_SAVED',[mesh.get_num_triangles(i) for i in range(4)])


if __name__=='__main__':
    build()
