"""Rebuild the accepted yellow wildflower exclusively from public SourceArt."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
ASSET = 'academy-yellow-wildflower'
ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
MATERIAL = ROOT + '/M_AcademyYellowFlower'
MESH = ROOT + '/' + ASSET + '/StaticMeshes/' + ASSET


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the flower')
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    records = []
    for level in range(4):
        name = ASSET + ('-lod' + str(level) if level else '')
        record = json.loads((source / (name + '.provenance.json')).read_bytes())
        if (record['status'] != 'accepted' or record['target_setups'] != ['0x020003F8']
                or record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT'):
            raise ValueError('Expected the accepted authored flower identity')
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if hashlib.sha256((source / (name + suffix)).read_bytes()).hexdigest() != record[key]['sha256']:
                raise ValueError('Flower payload hash mismatch: ' + name + suffix)
        records.append(record)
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
            raise RuntimeError('Flower GLB import failed')
        manager.wait_until_all_tasks_done(False)
        mesh = unreal.load_asset(MESH)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Flower mesh was not imported')
        # Clear Interchange's initial fast-build flag through the supported rebuild path.
        nanite = mesh.get_editor_property('nanite_settings')
        nanite.enabled = True
        mesh.set_editor_property('nanite_settings', nanite)
        nanite.enabled = False
        mesh.set_editor_property('nanite_settings', nanite)
        material = unreal.load_asset(MATERIAL)
        if material is None:
            material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                'M_AcademyYellowFlower', ROOT, unreal.Material, unreal.MaterialFactoryNew())
        from academy_flower_material import build as build_material
        build_material(material)
        assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
        mesh.set_material(0, material)
        import temperate_conifer_authored_lods
        temperate_conifer_authored_lods.install(mesh)
        editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        if (counts != [r['geometry']['triangles'] for r in records]
                or any(mesh.get_num_sections(i) != 1 or editor.get_num_uv_channels(mesh, i) != 1 for i in range(4))):
            raise RuntimeError('Flower topology or blade UVs changed during import')
        editor.remove_collisions(mesh)
        sphere = unreal.KSphereElem()
        sphere.set_editor_property('radius', 59.7)
        sphere.set_editor_property('center', unreal.Vector(0, 0, 59.7))
        geometry = unreal.KAggregateGeom()
        geometry.set_editor_property('sphere_elems', [sphere])
        body = mesh.get_editor_property('body_setup')
        body.set_editor_property('agg_geom', geometry)
        body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
        body.set_editor_property('never_needs_cooked_collision_data', False)
        mesh.set_editor_property('lod_for_collision', 3)
        for key in ('positive_bounds_extension', 'negative_bounds_extension'):
            mesh.set_editor_property(key, unreal.Vector(12, 12, 12))
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
        for folder in ('Materials', 'Textures'):
            path = ROOT + '/' + ASSET + '/' + folder
            if unreal.EditorAssetLibrary.does_directory_exist(path):
                assert unreal.EditorAssetLibrary.delete_directory(path)
        print('FLOWER_IMPORT_PASS', counts, unreal.MaterialEditingLibrary.get_statistics(material))
    finally:
        mesh_pipeline.set_editor_property('generate_lightmap_u_vs', previous[0])
        common.set_editor_property('use_full_precision_u_vs', previous[1])
        common.set_editor_property('use_high_precision_tangent_basis', previous[2])
        if not was_dirty:
            unreal.EditorLoadingAndSavingUtils.reload_packages(
                [package], unreal.ReloadPackagesInteractionMode.ASSUME_POSITIVE)


if __name__ == '__main__':
    build()
