"""Save the accepted guardian from the standalone public authored payload."""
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

FAMILY = 'Guardian'
SOURCE = SOURCES/FAMILY
ROOT = BASE+FAMILY+'/'
SCREENS = (1, .48, .20, .08)


def payload():
    parts = read_parts(FAMILY)
    if set(parts) != {'guardian'}:
        raise ValueError('Incomplete guardian payload')
    part = parts['guardian']
    counts = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    levels = [part['geometry'], *part['lods']]
    triangles = [len(data['triangles'])//3 for data in levels]
    if (part['identity'] != '02000398' or part['material'] != ROOT+'M_Stone' or len(levels) != 4
            or set(counts) != {'guardian'} or triangles != counts['guardian']['triangles']
            or counts['guardian']['sections'] != 1 or triangles[0] > 10000
            or any(far >= near for near, far in zip(triangles, triangles[1:]))):
        raise ValueError('Guardian identity/LOD budget mismatch')
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted Sanctuary guardian')
    payload()
    finish = promote(make_finish(SOURCE/'stone.hlsl'), ROOT+'M_Stone')
    unreal.load_module('StaticMeshEditor')
    mesh = save_mesh(FAMILY, 'guardian', read_parts(FAMILY)['guardian'], finish)
    unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision', 2)
    collision_lod.apply(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save guardian mesh')
    print('GUARDIAN_SAVED', [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


if __name__ == '__main__':
    build()
