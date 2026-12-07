"""Save the accepted fractured level and sloping Sanctuary bridges."""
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

FAMILY = 'FloatingBridges'
SOURCE = SOURCES / FAMILY
ROOT = BASE + FAMILY + '/'
SCREENS = (1, .48, .20, .08)
IDENTITIES = {'level': '010029F7', 'slope': '010029F8'}


def payload():
    parts = read_parts(FAMILY)
    policies = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if set(parts) != set(IDENTITIES) or set(policies) != set(parts):
        raise ValueError('Incomplete floating bridge pair')
    for name, part in parts.items():
        if part['identity'] != IDENTITIES[name] or part['material'] != ROOT+'M_Stone' or len(part['lods']) != 3:
            raise ValueError('Invalid floating bridge identity, material or LODs: '+name)
        levels = [part['geometry'], *part['lods']]
        counts = [len(data['triangles'])//3 for data in levels]
        if any(len(data['vertices']) > 20000 or len(data['triangles']) > 30000 for data in levels):
            raise ValueError('Floating bridge exceeds saved mesh budget: '+name)
        if counts != policies[name]['triangles'] or policies[name]['sections'] != 1 or any(
                far >= near for near, far in zip(counts, counts[1:])):
            raise ValueError('Floating bridge LOD budget mismatch: '+name)
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted floating Sanctuary bridges')
    payload()
    finish = promote(make_finish(SOURCE/'stone.hlsl'), ROOT+'M_Stone')
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, part in read_parts(FAMILY).items():
        mesh = save_mesh(FAMILY, name, part, finish)
        editor.remove_collisions(mesh)
        # The coarsest authored level retains the full profile, closed crack bed
        # and major fissures. Native collision continues to own gameplay.
        mesh.set_editor_property('lod_for_collision', 3)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        expected = [len(data['triangles'])//3 for data in [part['geometry'], *part['lods']]]
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected or any(
                mesh.get_num_sections(i) != 1 for i in range(4)):
            raise RuntimeError('Saved floating bridge differs from source: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save floating bridge mesh: '+name)
        print('FLOATING_BRIDGE_SAVED', name, expected, 'query LOD', mesh.get_editor_property('lod_for_collision'))


if __name__ == '__main__':
    build()
