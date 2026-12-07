"""Save the accepted V3 Sanctuary floating post from standalone public inputs."""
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

FAMILY = 'FloatingPosts'
SOURCE = SOURCES/FAMILY
ROOT = BASE+FAMILY+'/'
SCREENS = (1, .48, .20, .08)
COUNTS = (2064, 1152, 336, 144)


def payload():
    parts = read_parts(FAMILY)
    policies = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if set(parts) != {'post'} or set(policies) != {'post'}:
        raise ValueError('Expected the standalone floating post')
    part = parts['post']
    if part['identity'] != '01002A03' or part['material'] != ROOT+'M_Stone' or len(part['lods']) != 3:
        raise ValueError('Invalid floating post identity, finish or LODs')
    levels = [part['geometry'], *part['lods']]
    if [len(data['triangles'])//3 for data in levels] != list(COUNTS) or (
            policies['post'] != dict(triangles=list(COUNTS), sections=1)):
        raise ValueError('Floating post LOD budget mismatch')
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted Sanctuary floating post')
    payload()
    finish = promote(make_finish(SOURCE/'stone.hlsl'), ROOT+'M_Stone')
    mesh = save_mesh(FAMILY, 'post', read_parts(FAMILY)['post'], finish)
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    # LOD3 retains the closed cap, neck and hanging blade. Native gameplay
    # collision remains on the source; this body serves presentation queries.
    mesh.set_editor_property('lod_for_collision', 3)
    collision_lod.apply(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != list(COUNTS) or any(
            mesh.get_num_sections(i) != 1 for i in range(4)):
        raise RuntimeError('Saved floating post differs from source')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save floating post')
    print('FLOATING_POST_SAVED', list(COUNTS), 'query LOD', mesh.get_editor_property('lod_for_collision'))


if __name__ == '__main__':
    build()
