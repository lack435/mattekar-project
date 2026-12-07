"""Build approved scenery from the self-contained SourceArt payload."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.cloud_scenery_catalog import SOURCE,ASSET_ROOT,ROUTES,validate_source
from import_shared_town_art import save_material
import preview_cloud_dark_mound as mound
import preview_cloud_vegetation as vegetation

STAGING = '/Game/_LocalArtAuditions/CloudSavedImport'


def import_maps(setup,level):
    maps = {}
    for channel in ('base','rough','normal'):
        stem = ('mound' if setup=='020003E3' else 'lod'+str(level))+'_'+channel
        task = unreal.AssetImportTask()
        for key,value in dict(filename=str(SOURCE/setup/(stem+'.png')),
                destination_path=ASSET_ROOT+'/Textures/'+setup,destination_name='T_'+stem,
                automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(task.destination_path+'/'+task.destination_name)
        if not texture:
            raise RuntimeError('Cannot import cloud map '+setup+'/'+stem)
        texture.set_editor_property('srgb',channel=='base')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT
            if channel=='base' else unreal.TextureCompressionSettings.TC_BC7)
        texture.set_editor_property('never_stream',False)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Cannot save cloud map '+stem)
        maps[channel] = texture
    return maps


def surfaces(setup,record):
    name = ROUTES[setup].rsplit('/',1)[1].replace('SM_','M_',1)
    materials = []
    for level in range(1 if setup=='020003E3' else 4):
        maps = import_maps(setup,level)
        candidate = mound.build_surface(maps) if setup=='020003E3' else vegetation.build_surface(maps,record)
        path = ASSET_ROOT+'/Materials/'+name+('' if setup=='020003E3' else '_LOD'+str(level))
        materials.append(save_material(candidate,path))
    return materials


def import_level(setup,level):
    assets_pipe = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_pipe = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None,assets_pipe)
    mesh_pipeline = pipeline.get_editor_property('mesh_pipeline')
    properties = pipeline.get_editor_property('common_meshes_properties')
    original = (mesh_pipeline.generate_lightmap_u_vs,properties.use_full_precision_u_vs,
                properties.use_high_precision_tangent_basis)
    try:
        mesh_pipeline.set_editor_property('generate_lightmap_u_vs',False)
        properties.set_editor_property('use_full_precision_u_vs',True)
        properties.set_editor_property('use_high_precision_tangent_basis',False)
        params = unreal.ImportAssetParameters()
        params.set_editor_property('is_automated',True)
        params.set_editor_property('replace_existing',True)
        params.set_editor_property('override_pipelines',[unreal.SoftObjectPath(assets_pipe),unreal.SoftObjectPath(gltf_pipe)])
        manager = unreal.InterchangeManager.get_interchange_manager_scripted()
        destination = STAGING+'/'+setup+'/Lod'+str(level)
        if not manager.import_asset(destination,
                unreal.InterchangeManager.create_source_data(str(SOURCE/setup/('lod'+str(level)+'.glb'))),params):
            raise RuntimeError('Cloud GLB import failed')
        manager.wait_until_all_tasks_done(False)
        meshes = [unreal.load_asset(p) for p in unreal.EditorAssetLibrary.list_assets(destination,recursive=True)]
        meshes = [m for m in meshes if isinstance(m,unreal.StaticMesh)]
        if len(meshes)!=1:
            raise RuntimeError('Expected one setup-space cloud mesh')
        mesh = meshes[0]
        settings = mesh.get_editor_property('nanite_settings')
        # Clear Interchange fast-build before saving normal source models/LODs.
        settings.enabled = True
        mesh.set_editor_property('nanite_settings',settings)
        settings.enabled = False
        mesh.set_editor_property('nanite_settings',settings)
        return mesh
    finally:
        mesh_pipeline.set_editor_property('generate_lightmap_u_vs',original[0])
        properties.set_editor_property('use_full_precision_u_vs',original[1])
        properties.set_editor_property('use_high_precision_tangent_basis',original[2])


def collision(mesh,record):
    unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).remove_collisions(mesh)
    body = mesh.get_editor_property('body_setup')
    geometry = unreal.KAggregateGeom()
    contract = record['collision']
    if contract:
        sphere = unreal.KSphereElem()
        sphere.set_editor_property('center',unreal.Vector(*contract['sphere_center_cm']))
        sphere.set_editor_property('radius',contract['sphere_radius_cm'])
        geometry.set_editor_property('sphere_elems',[sphere])
    body.set_editor_property('agg_geom',geometry)
    # Keep the native analytic core where one exists. Other scenery uses the
    # project's existing camera/weather triangle queries, never player physics.
    body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX
        if contract else unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property('never_needs_cooked_collision_data',False)
    body.set_editor_property('double_sided_geometry',True)


def build_mesh(setup,record,materials):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    levels = [import_level(setup,i) for i in range(4)]
    path = ASSET_ROOT+'/'+ROUTES[setup]
    mesh = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else None
    if not mesh:
        mesh = unreal.EditorAssetLibrary.duplicate_asset(levels[0].get_path_name(),path)
    if not mesh:
        raise RuntimeError('Cannot create saved cloud mesh '+path)
    for level in range(4):
        if editor.set_lod_from_static_mesh(mesh,level,levels[level],0,True)!=level:
            raise RuntimeError('Cannot install cloud LOD '+str(level))
        build = editor.get_lod_build_settings(mesh,level)
        if (not build.use_full_precision_u_vs or build.generate_lightmap_u_vs
                or editor.get_num_uv_channels(mesh,level)!=(1 if setup=='020003E3' else 3)
                or mesh.get_num_triangles(level)!=record['triangles'][level]):
            raise RuntimeError('Cloud LOD geometry/precision changed')
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=m,
        material_slot_name='Surface'+str(i)) for i,m in enumerate(materials)])
    for level in range(4):
        slot = 0 if setup=='020003E3' else level
        editor.set_lod_material_slot(mesh,slot,level,0)
        if editor.get_lod_material_slot(mesh,level,0)!=slot:
            raise RuntimeError('Cloud LOD surface atlas assignment failed')
    if setup!='020003E3':
        # Declare the per-LOD atlases for the reduced-LOD section rule (#3548).
        unreal.EditorAssetLibrary.set_metadata_tag(mesh,'MattekarLodSurfaces','PerLodAtlas')
    if not editor.set_lod_screen_sizes(mesh,record['screen_sizes']):
        raise RuntimeError('Cannot install cloud LOD screen sizes')
    bound = record['maximum_local_displacement_cm']
    for direction in ('positive','negative'):
        mesh.set_editor_property(direction+'_bounds_extension',unreal.Vector(bound,bound,bound))
    collision(mesh,record)
    if setup!='020003E3':
        vegetation.validate_import(mesh,record)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save cloud mesh '+path)
    print('CLOUD_SAVED',setup,record['triangles'],mesh.get_path_name())
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent cloud scenery')
    payload = validate_source()
    if vegetation.biome_motion_mf_state(vegetation.WEATHER)!='current':
        raise RuntimeError('Saved biome motion function is not current')
    for setup,record in payload['assets'].items():
        materials = surfaces(setup,record)
        build_mesh(setup,record,materials)
    print('CLOUD_SCENERY_IMPORT_PASS',list(payload['routes']))


if __name__=='__main__':
    build()
