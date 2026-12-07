"""Save the accepted Sanctuary short, capital and fallen pieces from public inputs."""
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
from preview_sanctuary_watchtower import batches

FAMILY = 'RuinAssemblies'
SOURCE = SOURCES / FAMILY
ROOT = BASE + FAMILY + '/'
IDENTITIES = {'short_support': '0200024B', 'capital': '01000B53', 'fallen_support': '0200024C'}
STONE = BASE + 'Tapered/M_Stone'


def payload():
    parts = read_parts(FAMILY)
    if set(parts) != set(IDENTITIES):
        raise ValueError('Incomplete Sanctuary ruin payload')
    policies = json.loads((SOURCE / 'counts.json').read_text(encoding='ascii'))
    if set(policies) != set(parts):
        raise ValueError('Incomplete Sanctuary budgets')
    for name, part in parts.items():
        finish = ROOT + 'M_Capital' if name == 'capital' else STONE
        if part['identity'] != IDENTITIES[name] or part['material'] != finish or len(part['lods']) != 3:
            raise ValueError('Invalid Sanctuary identity, material or LOD count: ' + name)
        levels = [part['geometry'], *part['lods']]
        counts = [len(data['triangles'])//3 for data in levels]
        for data in levels:
            list(batches(data))
            if len(data['vertices']) > 20000 or len(data['triangles']) > 90000:
                raise ValueError('Sanctuary mesh exceeds budget: ' + name)
        if counts != policies[name]['triangles'] or policies[name]['sections'] != 1 or any(
                far >= near for near, far in zip(counts, counts[1:])):
            raise ValueError('Sanctuary LOD budget mismatch: ' + name)
    return json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted Sanctuary ruin assemblies')
    payload()
    parts = read_parts(FAMILY)
    stone = unreal.load_asset(STONE)
    if not stone:
        raise RuntimeError('Missing accepted Sanctuary pedestal finish')
    capital = promote(make_finish(SOURCE / 'capital-stone.hlsl'), ROOT + 'M_Capital')
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, part in parts.items():
        mesh = save_mesh(FAMILY, name, part, capital if name == 'capital' else stone)
        editor.remove_collisions(mesh)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        expected = [len(data['triangles'])//3 for data in [part['geometry'], *part['lods']]]
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected or any(
                mesh.get_num_sections(i) != 1 for i in range(4)):
            raise RuntimeError('Saved Sanctuary topology differs from the accepted source: ' + name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save Sanctuary mesh: ' + name)
        print('SANCTUARY_RUIN_SAVED', name, expected, 'collision LOD', mesh.get_editor_property('lod_for_collision'))


if __name__ == '__main__':
    build()
