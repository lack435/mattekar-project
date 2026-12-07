"""Rebuild the biome tall fern (species/forest-tall-fern, #4234) from public SourceArt.

An upright clump on the Academy fern's construction. Its material is a copy of the Academy
fern's (the original tissue maps, leaf surface and weather) with its own bend-and-flutter
wind node from wind.hlsl. Run in the editor, not during PIE:

    py "<repo>/ue/Tools/import_forest_tall_fern.py"

The biome profile binds the saved mesh and material (AcBiomeP2AssetGen -CornerAccentsOnly).
"""
import hashlib
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.biome import corner_accents_v1
from material_graph_edit import batch
from temperate_conifer_authored_lods import install

ASSET = 'forest-tall-fern-v3'
ROOT = '/Game/Mattekar/Rendition/WorldArt/ForestTallFern'
MATERIAL = ROOT+'/M_ForestTallFern'
DONOR = '/Game/Mattekar/Rendition/WorldArt/AcademyFern/M_AcademyFern'
# The donor's rooted bend node; its body is replaced whole by wind.hlsl.
BEND_MARKER = 'float3 Torque=cross(Rest,Load);'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the forest tall fern')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/ForestTallFern'
    records = []
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        assert record['provenance'] == 'ProjectAuthored' and record['spdx_license'] == 'MIT'
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if digest(source/(name+suffix)) != record[key]['sha256']:
                raise ValueError('Forest tall fern payload differs: '+name+suffix)
        records.append(record)
    # The colony placer spaces the species by its radius: a wider plant overlaps its neighbours.
    radius_cm = corner_accents_v1.RADII_CM[corner_accents_v1.SPECIES.index('species/forest-tall-fern')]
    vertices = json.loads((source/(ASSET+'.mesh.json')).read_bytes())['vertices']
    widest_cm = max(math.hypot(x, y) for x, y, _z in vertices)*100
    if widest_cm > radius_cm:
        raise ValueError(f'Forest tall fern spans {widest_cm:.1f} cm, past its {radius_cm} cm placement radius')
    surface = records[0]['surface']
    assert surface['material'] == MATERIAL and surface['donor_material'] == DONOR
    wind = source/surface['wind_shader']
    if digest(wind) != surface['wind_shader_sha256']:
        raise ValueError('Forest tall fern wind differs from provenance')

    material = unreal.load_asset(MATERIAL)
    if material is None:
        donor = unreal.load_asset(DONOR)
        assert isinstance(donor, unreal.Material), 'Import the Academy fern first'
        material = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset('M_ForestTallFern', ROOT, donor)
    assert isinstance(material, unreal.Material)
    nodes = [node for node in unreal.MaterialEditingLibrary.get_material_expressions(material)
        if isinstance(node, unreal.MaterialExpressionCustom) and BEND_MARKER in node.get_editor_property('code')]
    assert len(nodes) == 1, 'Expected one rooted bend node'
    names = [str(item.get_editor_property('input_name')) for item in nodes[0].get_editor_property('inputs')]
    assert names == ['End', 'Pivot', 'Force', 'Mask', 'Position'], names
    with batch(material) as change:
        nodes[0].set_editor_property('code', wind.read_bytes().decode('ascii'))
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
    nanite.enabled = False
    mesh.set_editor_property('nanite_settings', nanite)
    install(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    # Presentation only: the camera queries the lightest level, and the bend and flutter
    # stay inside the padded bounds.
    mesh.set_editor_property('lod_for_collision', 3)
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(140, 140, 140))
    for level, record in enumerate(records):
        assert mesh.get_num_triangles(level) == record['geometry']['triangles']
        assert editor.get_num_uv_channels(mesh, level) == 3
        assert mesh.get_num_sections(level) == 1
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    print('FOREST_TALL_FERN_SAVED', [mesh.get_num_triangles(level) for level in range(4)])


if __name__ == '__main__':
    build()
