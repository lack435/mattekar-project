"""Rebuild the accepted academy fern using only public SourceArt and saved donors."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch

ASSET = 'academy-low-open-fern'
ROOT = '/Game/Mattekar/Rendition/WorldArt/AcademyFern'
MATERIAL = ROOT+'/M_AcademyFern'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the academy fern')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/AcademyFern'
    records = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert record['provenance'] == 'ProjectAuthored' and record['spdx_license'] == 'MIT'
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest() != record[key]['sha256']:
                raise ValueError('Academy fern payload differs: '+name+suffix)
        records.append(record)
    surface = records[0]['surface']
    body = (source/surface['shader']).read_bytes()
    if hashlib.sha256(body).hexdigest() != surface['shader_sha256']:
        raise ValueError('Academy fern surface differs from provenance')
    assert surface['shared_materials'] == [MATERIAL]
    donor = unreal.load_asset(surface['donor_material'])
    assert isinstance(donor, unreal.Material), 'Import the existing world fern surface first'
    material = unreal.load_asset(MATERIAL)
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset('M_AcademyFern', ROOT, donor)
    assert isinstance(material, unreal.Material)
    nodes = [node for node in unreal.MaterialEditingLibrary.get_material_expressions(material)
        if isinstance(node, unreal.MaterialExpressionCustom) and 'float3 Tissue=' in node.get_editor_property('code')]
    assert len(nodes) == 1, 'Expected one fern tissue surface node'
    with batch(material) as change:
        nodes[0].set_editor_property('code', body.decode('ascii')+
            '\nMkOutDryRoughness=DryRoughness;MkOutDryNormal=DryNormal;MkOutTransmission=Transmission;return DryColor;')
    assert not change.errors, change.errors
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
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
    assert manager.import_asset(ROOT, manager.create_source_data(str(source/(ASSET+'.glb'))), parameters)
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    assert isinstance(mesh, unreal.StaticMesh)
    mesh.set_material(0, material)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = True
    mesh.set_editor_property('nanite_settings', nanite)
    nanite.enabled = False
    mesh.set_editor_property('nanite_settings', nanite)
    from temperate_conifer_authored_lods import install
    install(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision', 3)
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(140, 140, 140))
    for level, record in enumerate(records):
        assert mesh.get_num_triangles(level) == record['geometry']['triangles']
        assert editor.get_num_uv_channels(mesh, level) == 3
        assert mesh.get_num_sections(level) == 1
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    print('ACADEMY_FERN_SAVED', [mesh.get_num_triangles(level) for level in range(4)])


if __name__ == '__main__':
    build()
