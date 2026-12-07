"""Save the accepted Sanctuary pillar from its standalone public payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cragstone_structures import payload,save_mesh
from material_graph_edit import require_no_play_session
from preview_sanctuary_watchtower import batches

FAMILY = 'Courtyard'
FINISH = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/M_Moss'


def build():
    require_no_play_session('Saving Sanctuary courtyard pillars')
    parts = payload(FAMILY)
    if set(parts)!={'pillar'}:
        raise ValueError('Expected the standalone Sanctuary pillar')
    part = parts['pillar']
    if part['identity']!='02000413' or part['material']!=FINISH or len(part['lods'])!=3:
        raise ValueError('Invalid Sanctuary pillar identity, finish or LOD count')
    expected = []
    for data in [part['geometry'],*part['lods']]:
        list(batches(data))
        if not data['vertices'] or len(data['vertices'])>20000 or len(data['triangles'])>90000:
            raise ValueError('Sanctuary pillar exceeds its mesh budget')
        expected.append(len(data['triangles'])//3)
    if any(a<=b for a,b in zip(expected,expected[1:])):
        raise ValueError('Sanctuary pillar LODs must reduce')
    finish = unreal.load_asset(FINISH)
    if not finish:
        raise RuntimeError('Missing shared Sanctuary moss finish')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    unreal.load_module('StaticMeshEditor')
    mesh = save_mesh(FAMILY,'pillar',part,finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    actual = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
    if actual!=expected or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Sanctuary pillar import changed topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save Sanctuary pillar')
    print('SANCTUARY_PILLAR_SAVED',mesh.get_path_name(),actual)


if __name__=='__main__':
    build()
