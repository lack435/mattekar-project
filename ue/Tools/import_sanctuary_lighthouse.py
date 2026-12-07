"""Save the accepted Sanctuary lighthouse from standalone authored payloads."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import promote
from import_cragstone_structures import ROOT as BASE, SOURCE as SOURCES, payload as read_parts, save_mesh
from import_sanctuary_tapered_pillars import make_finish
from material_graph_edit import require_no_play_session

FAMILY = 'Lighthouse'
SOURCE = SOURCES / FAMILY
ROOT = BASE + FAMILY + '/'
SCREENS = (1, .65, .25, .09)


def payload(family=FAMILY, identity='010011F3'):
    source = SOURCES / family
    root = BASE + family + '/'
    parts = read_parts(family)
    if set(parts) != {'walls', 'details'}:
        raise ValueError('Incomplete Sanctuary lighthouse bundle')
    policies = json.loads((source / 'counts.json').read_text(encoding='ascii'))
    if set(policies) != set(parts):
        raise ValueError('Incomplete lighthouse budgets')
    for name, part in parts.items():
        if part['identity'] != identity or part['material'] != root + 'M_Stone' or len(part['lods']) != 3:
            raise ValueError('Invalid lighthouse identity, material or LOD count: ' + name)
        levels = [part['geometry'], *part['lods']]
        counts = [len(data['triangles'])//3 for data in levels]
        for data in levels:
            if len(data['vertices']) > 100000 or len(data['triangles']) > 300000:
                raise ValueError('Lighthouse mesh exceeds saved mesh budget: ' + name)
        if counts != policies[name]['triangles'] or policies[name]['sections'] != 1 or any(
                far >= near for near, far in zip(counts, counts[1:])):
            raise ValueError('Lighthouse LOD budget mismatch: ' + name)
    return json.loads((source / 'provenance.json').read_text(encoding='ascii'))


def build(floating=False):
    require_no_play_session('Saving the accepted Sanctuary lighthouse')
    family, identity = ('FloatingLighthouse', '01002A06') if floating else (FAMILY, '010011F3')
    source, root = SOURCES / family, BASE + family + '/'
    payload(family, identity)
    finish = promote(make_finish(source / 'stone.hlsl'), root + 'M_Stone')
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, part in read_parts(family).items():
        mesh = save_mesh(family, name, part, finish)
        editor.remove_collisions(mesh)
        # This validated level retains every ramp/landing and connector. Tiny paving
        # and carving bevels need not be duplicated into the camera/query body.
        mesh.set_editor_property('lod_for_collision', 2)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        expected = [len(data['triangles'])//3 for data in [part['geometry'], *part['lods']]]
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected or any(
                mesh.get_num_sections(i) != 1 for i in range(4)):
            raise RuntimeError('Saved lighthouse topology differs from source: ' + name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save lighthouse mesh: ' + name)
        print('LIGHTHOUSE_SAVED', name, expected, 'collision LOD', mesh.get_editor_property('lod_for_collision'))


if __name__ == '__main__':
    build('floating' in sys.argv[1:])
