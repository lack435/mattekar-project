"""Save the accepted marker and four authored LODs from public SourceArt."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from settlement_marker_source import ROOT, validate_source
from preview_settlement_portal_marker import bronze_material
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session


def build_material():
    """Refresh the shared finish and tiers without rebuilding the accepted meshes."""
    require_no_play_session('Saving the permanent marker finish')
    candidate = bronze_material()
    candidate.set_editor_property('dithered_lod_transition', True)
    surface = save_material(candidate, ROOT + '/M_Bronze')
    print('MARKER_MATERIAL_PASS', unreal.MaterialEditingLibrary.get_statistics(surface))
    return surface


def build():
    require_no_play_session('Saving permanent marker content')
    record, parts = validate_source()
    surface = build_material()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, lods in parts.items():
        path = ROOT + '/SM_' + name
        mesh = create_mesh(lods[0], surface, path)
        for level, geometry in enumerate(lods[1:], 1):
            scratch = create_mesh(geometry, surface, '')
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot install marker LOD: ' + name)
        if mesh.get_num_lods() != 4 or not editor.set_lod_screen_sizes(mesh, record['screen_sizes']):
            raise RuntimeError('Cannot configure marker LODs: ' + name)
        for level in range(4):
            settings = editor.get_lod_build_settings(mesh, level)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            settings.generate_lightmap_u_vs = False
            editor.set_lod_build_settings(mesh, level, settings)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        counts = [mesh.get_num_triangles(level) for level in range(4)]
        if counts != record['triangles'][name] or any(mesh.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Marker import changed topology/sections: ' + name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save marker: ' + name)
        print('MARKER_SAVED', name, counts)
    print('MARKER_IMPORT_PASS', unreal.MaterialEditingLibrary.get_statistics(surface))


if __name__ == '__main__':
    build()
