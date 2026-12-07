"""Save the accepted low Sanctuary shrine using its public standalone payload."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from import_cragstone_structures import ROOT as BASE, SOURCE as SOURCES, payload as read_parts, save_mesh
from material_graph_edit import require_no_play_session

FAMILY = 'LowShrine'
SOURCE = SOURCES/FAMILY
ROOT = BASE+FAMILY+'/'
FINISH = BASE+'Lighthouse/M_Stone'
SCREENS = (1, .48, .20, .08)
COUNTS = (16588, 12152, 3598, 1542)


def payload():
    parts = read_parts(FAMILY)
    policies = json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if set(parts) != {'shrine'} or set(policies) != {'shrine'}:
        raise ValueError('Expected the standalone low Sanctuary shrine')
    part = parts['shrine']
    if part['identity'] != '0100110A' or part['material'] != FINISH or len(part['lods']) != 3:
        raise ValueError('Invalid low shrine identity, shared finish or LODs')
    if [len(data['triangles'])//3 for data in [part['geometry'], *part['lods']]] != list(COUNTS) or (
            policies['shrine'] != dict(triangles=list(COUNTS), sections=1)):
        raise ValueError('Low shrine LOD budget mismatch')
    return json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Saving the accepted low Sanctuary shrine')
    payload()
    finish = unreal.load_asset(FINISH)
    if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
        raise RuntimeError('Missing shared saved Lighthouse finish')
    # Role/course UVs are shader selectors. Streaming uses the material's real
    # 83 cm projection, as in the accepted audition, instead of their UV density.
    mesh = save_mesh(FAMILY, 'shrine', read_parts(FAMILY)['shrine'], finish, projected_repeat_centimeters=83)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    # The validated far level retains the apron, shell, cap and complete entrance.
    # This is a camera/weather query body; gameplay stays on the native source.
    mesh.set_editor_property('lod_for_collision', 3)
    collision_lod.apply(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != list(COUNTS) or any(
            mesh.get_num_sections(i) != 1 for i in range(4)):
        raise RuntimeError('Saved shrine differs from the accepted source')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save low Sanctuary shrine')
    print('LOW_SHRINE_SAVED', list(COUNTS), 'one shared opaque finish; query LOD3')


if __name__ == '__main__':
    build()
