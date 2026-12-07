"""Save the accepted floating disc's stone and violet/frame groups."""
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
from preview_flame_pillar import material as energy_finish

FAMILY = 'FloatingDisc'
SOURCE = SOURCES / FAMILY
ROOT = BASE + FAMILY + '/'
SCREENS = (1, .48, .20, .08)


def payload():
    parts = read_parts(FAMILY)
    policies = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if set(parts) != {'stone', 'energy'} or set(policies) != set(parts):
        raise ValueError('Incomplete floating disc bundle')
    for name, part in parts.items():
        expected = ROOT+('M_Stone' if name == 'stone' else 'M_Energy')
        if part['identity'] != '010029FF' or part['material'] != expected or len(part['lods']) != 3:
            raise ValueError('Invalid floating disc identity, material or LODs: '+name)
        levels = [part['geometry'], *part['lods']]
        counts = [len(data['triangles'])//3 for data in levels]
        if any(len(data['vertices']) > 100000 or len(data['triangles']) > 300000 for data in levels):
            raise ValueError('Floating disc exceeds saved mesh budget: '+name)
        if counts != policies[name]['triangles'] or policies[name]['sections'] != 1 or any(
                far >= near for near, far in zip(counts, counts[1:])):
            raise ValueError('Floating disc LOD budget mismatch: '+name)
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted floating Sanctuary disc')
    payload()
    finishes = dict(stone=promote(make_finish(SOURCE/'stone.hlsl'), ROOT+'M_Stone'),
                    energy=promote(energy_finish(SOURCE), ROOT+'M_Energy'))
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, part in read_parts(FAMILY).items():
        mesh = save_mesh(FAMILY, name, part, finishes[name])
        editor.remove_collisions(mesh)
        # Native collision owns gameplay. The third authored LOD retains the floor
        # and bowl for presentation queries without copying tiny bevels and pins.
        mesh.set_editor_property('lod_for_collision', 2)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        expected = [len(data['triangles'])//3 for data in [part['geometry'], *part['lods']]]
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected or any(
                mesh.get_num_sections(i) != 1 for i in range(4)):
            raise RuntimeError('Saved floating disc differs from source: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save floating disc mesh: '+name)
        print('FLOATING_DISC_SAVED', name, expected, 'query LOD', mesh.get_editor_property('lod_for_collision'))


if __name__ == '__main__':
    build()
