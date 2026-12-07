"""Save the accepted upper chamber and stairwell using shared indoor stone."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import collision_lod
from import_cragstone_structures import ROOT as BASE, SOURCE as SOURCES, payload as read_parts, save_mesh
from material_graph_edit import require_no_play_session
from validate_sho_inn import validate_building

FAMILY = 'LowShrineInterior'
SOURCE = SOURCES/FAMILY
ROOT = BASE+FAMILY+'/'
FINISH = BASE+'Hilltop/M_1'
SPECS = {'upper': ('03E40010',[10526,3952,3178,2092]),
         'stairs': ('03E4000E',[1866,1066,386,306])}


def payload():
    parts = read_parts(FAMILY)
    policies = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if set(parts) != set(SPECS) or set(policies) != set(SPECS):
        raise ValueError('Expected both fitted Sanctuary rooms')
    for name,(identity,counts) in SPECS.items():
        part = parts[name]
        if part['identity'] != identity or part['material'] != FINISH or len(part['lods']) != 3 or (
                [len(data['triangles'])//3 for data in [part['geometry'],*part['lods']]] != counts) or (
                policies[name] != dict(triangles=counts,sections=1)):
            raise ValueError('Invalid fitted Sanctuary part: '+name)
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted Sanctuary interiors')
    payload()
    material = unreal.load_asset(FINISH)
    if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
        raise RuntimeError('Missing shared saved indoor stone')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,data in read_parts(FAMILY).items():
        mesh = save_mesh(FAMILY,name,data,material,projected_repeat_centimeters=83)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('lod_for_collision',3)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save fitted Sanctuary '+name)
    validate()


def validate():
    require_no_play_session('Validating saved Sanctuary interiors')
    report = validate_building(payload,SOURCE,ROOT,'Low Sanctuary interior','SanctuaryLowInterior')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in SPECS:
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        if mesh.get_material(0) != unreal.load_asset(FINISH) or mesh.get_editor_property('lod_for_collision') != 3 or (
                unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 3):
            raise RuntimeError('Incorrect shared finish or query LOD: '+name)
        if any(abs(a-b)>.0001 for a,b in zip(editor.get_lod_screen_sizes(mesh),(1,.48,.20,.08))):
            raise RuntimeError('Incorrect distance LOD screens: '+name)
    material = unreal.load_asset(FINISH)
    statistics = unreal.MaterialEditingLibrary.get_statistics(material)
    if unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material) or (
            not 0 < statistics.num_pixel_shader_instructions <= 1200 or statistics.num_samplers > 4):
        raise RuntimeError('Shared indoor shader exceeds its verified cost')
    if unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError('Interior architecture must not emit ambient fill')
    report['shared_finish'] = dict(pixel=statistics.num_pixel_shader_instructions,
        vertex=statistics.num_vertex_shader_instructions,samplers=statistics.num_samplers)
    print('LOW_SHRINE_INTERIOR_VALIDATED',json.dumps(report))
    return report


if __name__ == '__main__':
    build()
