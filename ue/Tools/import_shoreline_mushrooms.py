"""Save the four shoreline mushroom forms using the shared giant mushroom surface."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_giant_mushrooms import MATERIAL, ROOT
from material_graph_edit import require_no_play_session
import section_preserving_lods
from tree_mesh_import import import_mesh

FORMS = ('shoreline-tall-parasol', 'shoreline-flat-cap', 'shoreline-bell-cap', 'pale-bank-mushroom')


def verify_render_uvs(mesh, level):
    # Generated LODs only have render data. The editor's source UV count is zero there.
    target = unreal.DynamicMesh()
    _, result = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, target, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if result != unreal.GeometryScriptOutcomePins.SUCCESS or target.get_num_uv_sets() != 3:
        raise ValueError(f'Missing shoreline render UVs in {mesh.get_name()} LOD {level}')


def build():
    require_no_play_session('Importing shoreline mushrooms')
    source = Path(unreal.Paths.project_dir()).resolve() / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    material = unreal.load_asset(ROOT + '/' + MATERIAL)
    if not material:
        raise RuntimeError('Missing shared giant mushroom material')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in FORMS:
        glb = source / (name + '.glb')
        record = json.loads(glb.with_suffix('.provenance.json').read_bytes())
        if (record['asset_id'] != name or record['provenance'] != 'ProjectAuthored' or
                record['spdx_license'] != 'MIT' or hashlib.sha256(glb.read_bytes()).hexdigest() != record['export']['sha256']):
            raise ValueError('Invalid shoreline mushroom payload: ' + name)
        mesh = import_mesh(ROOT, name, glb)
        mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
            material_interface=material, material_slot_name='GiantMushroom')])
        editor.remove_collisions(mesh)
        mesh.set_editor_property('has_navigation_data', False)
        padding = record['geometry']['maximum_wind_offset_cm']
        for prop in ('positive_bounds_extension', 'negative_bounds_extension'):
            mesh.set_editor_property(prop, unreal.Vector(padding, padding, padding))
        section_preserving_lods.build(mesh, [(1., 1.), (.45, .45), (.16, .20), (.045, .075)], weighted=True)
        counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        if (counts[0] != record['geometry']['triangles'] or any(a <= b for a, b in zip(counts, counts[1:])) or
                mesh.get_material(0) != material):
            raise ValueError('Shoreline mesh lost topology or material: ' + name)
        for level in range(len(counts)):
            verify_render_uvs(mesh, level)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save ' + name)
        unused = ROOT + '/' + name + '/Materials'
        if unreal.EditorAssetLibrary.does_directory_exist(unused) and not unreal.EditorAssetLibrary.delete_directory(unused):
            raise RuntimeError('Cannot remove unused glTF materials for ' + name)
        print('SHORELINE_MUSHROOM_SAVED', name, counts)


if __name__ == '__main__':
    build()
