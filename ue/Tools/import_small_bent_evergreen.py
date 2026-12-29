"""Rebuild the smaller evergreen from public source and the family's saved surfaces."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_bent_evergreen import checked, ROOT, SOURCE

ASSET = 'temperate-small-bent-evergreen-tree'


def build(asset=ASSET):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing ' + asset)
    records = []
    for level in range(4):
        name = asset + ('-lod' + str(level) if level else '')
        record = json.loads((SOURCE / (name + '.provenance.json')).read_bytes())
        if record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT':
            raise RuntimeError(asset + ' requires project-authored MIT source')
        checked(SOURCE / (name + '.glb'), record['export']['sha256'])
        checked(SOURCE / (name + '.mesh.json'), record['promotion']['sha256'])
        records.append(record)
    paths = [ROOT + '/M_BentEvergreen' + role for role in ('Bark', 'Leaves')]
    surface = records[0].get('surface', {})
    if 'shared_materials' in surface and surface['shared_materials'] != paths:
        raise RuntimeError('Unexpected surfaces for ' + asset)
    materials = [unreal.load_asset(path) for path in paths]
    if not all(materials):
        raise RuntimeError('Import the bent evergreen family surfaces first')
    for material in materials:
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(str(errors))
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
    assert manager.import_asset(ROOT, manager.create_source_data(str(SOURCE / (asset + '.glb'))), parameters)
    manager.wait_until_all_tasks_done(False)
    mesh = unreal.load_asset(ROOT + '/' + asset + '/StaticMeshes/' + asset)
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError(asset + ' mesh import failed')
    mesh.set_editor_property('static_materials', [unreal.StaticMaterial(material_interface=material,
        material_slot_name=role) for role, material in zip(('Bark', 'Leaves'), materials)])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    nanite = mesh.get_editor_property('nanite_settings')
    nanite.enabled = True
    mesh.set_editor_property('nanite_settings', nanite)
    nanite.enabled = False
    nanite.fallback_target = unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    nanite.fallback_percent_triangles = 1
    nanite.fallback_relative_error = 0
    editor.set_nanite_settings(mesh, nanite, apply_changes=True)
    from temperate_conifer_authored_lods import install
    install(mesh)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision', 3)
    min_pad = 320 if asset == 'temperate-bent-evergreen-tree' else 240
    padding = max(min_pad, records[0]['geometry']['maximum_wind_offset_cm'])
    mesh.set_editor_property('positive_bounds_extension', unreal.Vector(padding, padding, padding))
    mesh.set_editor_property('negative_bounds_extension', unreal.Vector(padding, padding, padding))
    for level, record in enumerate(records):
        assert mesh.get_num_triangles(level) == record['geometry']['triangles']
        assert editor.get_num_uv_channels(mesh, level) == 3
        assert {editor.get_lod_material_slot(mesh, level, section)
                for section in range(mesh.get_num_sections(level))} == {0, 1}
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    unused = ROOT + '/' + asset + '/Materials'
    if unreal.EditorAssetLibrary.does_directory_exist(unused):
        assert unreal.EditorAssetLibrary.delete_directory(unused)
    print('BENT_EVERGREEN_MESH_SAVED', asset, [mesh.get_num_triangles(i) for i in range(4)])


if __name__ == '__main__':
    build()
