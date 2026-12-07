"""Rebuild the accepted strap-leaf rosette exclusively from public SourceArt."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
ASSET = 'academy-strap-leaf-rosette'
ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
MATERIAL = ROOT + '/M_AcademyRosette'
MESH = ROOT + '/' + ASSET + '/StaticMeshes/' + ASSET


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the rosette')
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    records = []
    for level in range(4):
        name = ASSET + ('-lod' + str(level) if level else '')
        record = json.loads((source / (name + '.provenance.json')).read_bytes())
        if (record['status'] != 'accepted' or record['target_setups'] != ['0x0200009E']
                or record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT'):
            raise ValueError('Expected the accepted authored rosette identity')
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if hashlib.sha256((source / (name + suffix)).read_bytes()).hexdigest() != record[key]['sha256']:
                raise ValueError('Rosette payload hash mismatch: ' + name + suffix)
        records.append(record)
    def checked_file(item):
        path = source / item['relative_path']
        if hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
            raise ValueError('Rosette surface payload hash mismatch: '+path.name)
        return path
    recipe = json.loads(checked_file(records[0]['material_recipe']).read_bytes())
    if recipe['target_setups'] != ['0x0200009E'] or recipe['authored_revision'] != records[0]['authored_revision']:
        raise ValueError('Rosette material recipe identity differs')
    textures = {}
    for kind in ('albedo', 'normal', 'roughness'):
        path = checked_file(records[0]['textures'][kind])
        task = unreal.AssetImportTask()
        for key, value in dict(filename=str(path), destination_path=ROOT,
                destination_name='T_AcademyRosette'+kind.title(), automated=True,
                replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
            task.set_editor_property(key, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT+'/T_AcademyRosette'+kind.title())
        if not isinstance(texture, unreal.Texture2D):
            raise RuntimeError('Cannot import rosette '+kind)
        texture.set_editor_property('srgb', kind == 'albedo')
        texture.set_editor_property('compression_settings', {'albedo': unreal.TextureCompressionSettings.TC_DEFAULT,
            'normal': unreal.TextureCompressionSettings.TC_NORMALMAP,
            'roughness': unreal.TextureCompressionSettings.TC_MASKS}[kind])
        assert unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
        textures[kind.title()] = texture
    assets_path = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_path = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None, assets_path)
    mesh_pipeline = pipeline.get_editor_property('mesh_pipeline')
    common = pipeline.get_editor_property('common_meshes_properties')
    previous = (mesh_pipeline.get_editor_property('generate_lightmap_u_vs'),
                common.get_editor_property('use_full_precision_u_vs'),
                common.get_editor_property('use_high_precision_tangent_basis'))
    package = pipeline.get_outermost()
    was_dirty = package in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages()
    try:
        mesh_pipeline.set_editor_property('generate_lightmap_u_vs', False)
        common.set_editor_property('use_full_precision_u_vs', True)
        common.set_editor_property('use_high_precision_tangent_basis', False)
        params = unreal.ImportAssetParameters()
        params.is_automated, params.replace_existing = True, True
        params.override_pipelines = [unreal.SoftObjectPath(assets_path), unreal.SoftObjectPath(gltf_path)]
        manager = unreal.InterchangeManager.get_interchange_manager_scripted()
        if not manager.import_asset(ROOT, manager.create_source_data(str(source / (ASSET + '.glb'))), params):
            raise RuntimeError('Rosette GLB import failed')
        manager.wait_until_all_tasks_done(False)
        mesh = unreal.load_asset(MESH)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Rosette mesh was not imported')
        # Clear Interchange's initial fast-build flag through the supported rebuild path.
        nanite = mesh.get_editor_property('nanite_settings')
        nanite.enabled = True
        mesh.set_editor_property('nanite_settings', nanite)
        nanite.enabled = False
        mesh.set_editor_property('nanite_settings', nanite)
        material = unreal.load_asset(MATERIAL)
        if material is None:
            material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                'M_AcademyRosette', ROOT, unreal.Material, unreal.MaterialFactoryNew())
        from academy_rosette_material import build as build_material
        build_material(material, textures, recipe)
        assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
        mesh.set_material(0, material)
        import temperate_conifer_authored_lods
        temperate_conifer_authored_lods.install(mesh)
        editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        if (counts != [r['geometry']['triangles'] for r in records]
                or any(mesh.get_num_sections(i) != 1 or editor.get_num_uv_channels(mesh, i) != 1 for i in range(4))):
            raise RuntimeError('Rosette topology or blade UVs changed during import')
        editor.remove_collisions(mesh)
        # The drawn leaves own no collider (native placement and AC gameplay collision stay
        # authoritative), but the saved mesh still cooks coarse LOD3 triangles: every Rendition mesh
        # keeps a camera body an owner can turn on, and owners opt out per component
        # (AcAuthoredMeshCollision, #4247).
        body = mesh.get_editor_property('body_setup')
        body.set_editor_property('agg_geom', unreal.KAggregateGeom())
        body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        body.set_editor_property('never_needs_cooked_collision_data', False)
        mesh.set_editor_property('lod_for_collision', 3)
        for key in ('positive_bounds_extension', 'negative_bounds_extension'):
            mesh.set_editor_property(key, unreal.Vector(*([recipe['maximum_wind_offset_cm']]*3)))
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
        for folder in ('Materials', 'Textures'):
            path = ROOT + '/' + ASSET + '/' + folder
            if unreal.EditorAssetLibrary.does_directory_exist(path):
                assert unreal.EditorAssetLibrary.delete_directory(path)
        print('ROSETTE_IMPORT_PASS', counts, unreal.MaterialEditingLibrary.get_statistics(material))
    finally:
        mesh_pipeline.set_editor_property('generate_lightmap_u_vs', previous[0])
        common.set_editor_property('use_full_precision_u_vs', previous[1])
        common.set_editor_property('use_high_precision_tangent_basis', previous[2])
        if not was_dirty:
            unreal.EditorLoadingAndSavingUtils.reload_packages(
                [package], unreal.ReloadPackagesInteractionMode.ASSUME_POSITIVE)


if __name__ == '__main__':
    build()
