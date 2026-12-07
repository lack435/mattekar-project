"""Rebuild the biome's low fern clumps (species/fern-clump, -b and the Holtburg hill fern) from public SourceArt.

The forest tall fern's construction at a ground-cover budget (#4298 follow-up): connected, lobed pinnae on
oval stalks, nested authored levels and rooted wind. Both clumps wear M_ForestTallFern, the forest
fern's surface and wind, so import the tall fern first. Run in the editor, not during PIE:

    py "<repo>/ue/Tools/import_forest_fern_clumps.py"

The biome profile binds the saved meshes and material (AcBiomeP2AssetGen).
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from temperate_conifer_authored_lods import install

ROOT = '/Game/Mattekar/Rendition/WorldArt/ForestFernClump'
ASSETS = ('forest-fern-clump-v2', 'forest-fern-clump-b-v2')
MATERIAL = '/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def import_clump(asset, material, source):
    records = []
    for level in range(4):
        name = asset+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        if record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT':
            raise ValueError(f'{name} must have original MIT provenance')
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            if digest(source/(name+suffix)) != record[key]['sha256']:
                raise ValueError(f'{name}{suffix} differs from its provenance')
        if record['surface']['material'] != MATERIAL:
            raise ValueError(f'{name} names a different surface')
        records.append(record)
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
    if not manager.import_asset(ROOT, manager.create_source_data(str(source/(asset+'.glb'))), parameters):
        raise RuntimeError(f'{asset} import failed')
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError(f'{asset} mesh is missing')
    mesh.set_material(0, material)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = False
    mesh.set_editor_property('nanite_settings', nanite)
    install(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    # Presentation only: the camera queries the lightest level, and the bend and flutter stay inside
    # the padded bounds the biome's instanced copies swap by.
    mesh.set_editor_property('lod_for_collision', 3)
    padding = records[0]['geometry']['maximum_wind_offset_cm']
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(padding, padding, padding))
    for level, record in enumerate(records):
        if (mesh.get_num_triangles(level) != record['geometry']['triangles']
                or editor.get_num_uv_channels(mesh, level) != 3 or mesh.get_num_sections(level) != 1):
            raise RuntimeError(f'{asset} LOD{level} changed its geometry, wind UVs or sections')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError(f'{asset} save failed')
    unused = f'{ROOT}/{asset}/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        assert unreal.EditorAssetLibrary.delete_directory(unused)
    print('FERN_CLUMP_SAVED', asset, [mesh.get_num_triangles(level) for level in range(4)])


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the fern clumps')
    material = unreal.load_asset(MATERIAL)
    if not isinstance(material, unreal.Material):
        raise RuntimeError('Import the forest tall fern (import_forest_tall_fern.py) first')
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/ForestFernClump'
    for asset in ASSETS:
        import_clump(asset, material, source)


if __name__ == '__main__':
    build()
