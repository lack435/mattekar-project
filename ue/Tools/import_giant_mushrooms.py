"""Save the approved four-form fungal family from public SourceArt, outside PIE."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from giant_mushroom_material import build as build_material
from temperate_conifer_authored_lods import install as install_lods

ROOT='/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSETS=tuple('giant-mushroom-'+shape for shape in ('parasol','flatcap','bellcap','dome'))
MATERIAL='M_GiantMushroom'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the giant mushrooms')
    source=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    tools=unreal.AssetToolsHelpers.get_asset_tools()
    material=unreal.load_asset(ROOT+'/'+MATERIAL)
    if material is None:
        material=tools.create_asset(MATERIAL,ROOT,unreal.Material,unreal.MaterialFactoryNew())
    build_material(material)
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
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in ASSETS:
        record=json.loads((source/(name+'.provenance.json')).read_bytes())
        if record['provenance']!='ProjectAuthored' or record['spdx_license']!='MIT':
            raise RuntimeError('Invalid fungal payload license/source')
        for suffix,key in (('.glb','export'),('.mesh.json','promotion')):
            if hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest()!=record[key]['sha256']:
                raise RuntimeError('Fungal payload integrity mismatch: '+name+suffix)
        if not manager.import_asset(ROOT,manager.create_source_data(str(source/(name+'.glb'))),parameters):
            raise RuntimeError('Fungal import failed: '+name)
        manager.wait_until_all_tasks_done(False)
        mesh=unreal.load_asset(ROOT+'/'+name+'/StaticMeshes/'+name)
        if not isinstance(mesh,unreal.StaticMesh):raise RuntimeError('Missing fungal mesh: '+name)
        # Clear Interchange's fast-build flag without reducing the authored topology.
        settings=mesh.get_editor_property('nanite_settings')
        settings.enabled=True;mesh.set_editor_property('nanite_settings',settings)
        settings.enabled=False
        settings.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
        settings.fallback_percent_triangles=1;settings.fallback_relative_error=0
        editor.set_nanite_settings(mesh,settings,apply_changes=True)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('has_navigation_data',False)
        mesh.set_editor_property('static_materials',[unreal.StaticMaterial(
            material_interface=material,material_slot_name='GiantMushroom')])
        install_lods(mesh)
        for level in range(4):
            lod_name=name+('-lod'+str(level) if level else '')
            expected=json.loads((source/(lod_name+'.provenance.json')).read_bytes())
            if mesh.get_num_triangles(level)!=expected['geometry']['triangles'] or editor.get_num_uv_channels(mesh,level)!=3:
                raise RuntimeError('Fungal LOD lost topology or semantic UVs: '+lod_name)
            for section in range(mesh.get_num_sections(level)):
                editor.set_lod_material_slot(mesh,level,section,0)
        padding=record['geometry']['maximum_wind_offset_cm']
        for key in ('positive_bounds_extension','negative_bounds_extension'):
            mesh.set_editor_property(key,unreal.Vector(padding,padding,padding))
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save fungal mesh: '+name)
        # The glTF preview material is superseded by the shared saved master.
        imported_materials=ROOT+'/'+name+'/Materials'
        if unreal.EditorAssetLibrary.does_directory_exist(imported_materials):
            if not unreal.EditorAssetLibrary.delete_directory(imported_materials):
                raise RuntimeError('Cannot remove unused fungal import materials')
        print('GIANT_MUSHROOM_SAVED',name,[mesh.get_num_triangles(i) for i in range(4)])
    if not unreal.EditorAssetLibrary.save_loaded_asset(material,only_if_is_dirty=False):
        raise RuntimeError('Cannot save fungal material')
    print('GIANT_MUSHROOM_FAMILY_SAVED')


if __name__=='__main__':build()
