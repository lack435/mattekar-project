"""Rebuild the accepted upright fern from public payloads and the Academy surface."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from temperate_conifer_authored_lods import install

ASSET = 'temperate-upright-fern-v1'
ROOT = '/Game/Mattekar/Rendition/WorldArt/UprightFern'
MATERIAL = '/Game/Mattekar/Rendition/WorldArt/AcademyFern/M_AcademyFern'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the upright fern')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/UprightFern'
    records = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        if record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT':
            raise ValueError('Upright fern must have original MIT provenance')
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest() != record[key]['sha256']:
                raise ValueError('Upright fern payload differs: '+name+suffix)
        if record['surface']['shared_materials'] != [MATERIAL]:
            raise ValueError('Upright fern surface identity differs')
        records.append(record)
    material = unreal.load_asset(MATERIAL)
    if not material:
        raise RuntimeError('Import the accepted Academy fern material first')
    assets = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None, assets)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs', False)
    common = pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs', True)
    common.set_editor_property('use_high_precision_tangent_basis', False)
    parameters = unreal.ImportAssetParameters()
    parameters.is_automated = True
    parameters.replace_existing = True
    parameters.override_pipelines = [unreal.SoftObjectPath(assets), unreal.SoftObjectPath(gltf)]
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    if not manager.import_asset(ROOT, manager.create_source_data(str(source/(ASSET+'.glb'))), parameters):
        raise RuntimeError('Upright fern import failed')
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError('Upright fern mesh is missing')
    mesh.set_material(0, material)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = False
    mesh.set_editor_property('nanite_settings', nanite)
    install(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision', 3)
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(140, 140, 140))
    for level, record in enumerate(records):
        if (mesh.get_num_triangles(level) != record['geometry']['triangles']
                or editor.get_num_uv_channels(mesh, level) != 3 or mesh.get_num_sections(level) != 1):
            raise RuntimeError('Upright fern import changed its geometry or wind UVs')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Upright fern save failed')
    print('UPRIGHT_FERN_SAVED', [mesh.get_num_triangles(level) for level in range(4)])


if __name__ == '__main__':
    build()
