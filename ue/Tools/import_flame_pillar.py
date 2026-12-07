"""Save the accepted flame pillar and its three authored distance levels."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from flame_pillar_source import ROOT, SOURCE, validate_source
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session
from preview_flame_pillar import material


def build():
    require_no_play_session('Saving the flame pillar')
    record, data = validate_source()
    candidate = material(SOURCE)
    candidate.set_editor_property('dithered_lod_transition', True)
    finish = save_material(candidate, ROOT + '/M_FlamePillar')
    path = ROOT + '/SM_FlamePillar'
    mesh = create_mesh(data['lods'][0], finish, path)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for level, geometry in enumerate(data['lods'][1:], 1):
        scratch = create_mesh(geometry, finish, '')
        if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
            raise RuntimeError('Cannot install flame-pillar LOD')
    if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, record['screen_sizes']):
        raise RuntimeError('Cannot configure flame-pillar LODs')
    for level in range(3):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh, level, settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    counts = [mesh.get_num_triangles(level) for level in range(3)]
    if counts != record['triangles'] or any(mesh.get_num_sections(level) != 1 for level in range(3)):
        raise RuntimeError('Flame-pillar import changed topology or sections')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save flame pillar')
    print('FLAME_PILLAR_IMPORT_PASS', counts)


if __name__ == '__main__':
    build()
