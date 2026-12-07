"""Save an accepted head from its self-contained public SourceArt payload."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art import ancient_head_catalog as head
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import model_normal, quiet, require_no_play_session
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather
import collision_lod


def build(identity=head.IDENTITY):
    require_no_play_session('Importing the permanent ancient head')
    spec = head.variants()[identity]
    data = head.validate_source(spec['source'], identity)
    texture = unreal.load_asset(head.STONE_TEXTURE)
    if not texture:
        raise RuntimeError('Missing shared Sanctuary mineral texture')
    def extend(candidate):
        model_normal(candidate)
        quiet(candidate, 'two_sided', False)
        quiet(candidate, 'dithered_lod_transition', True)
    candidate = material({'stone': {'base': texture}}, spec['source'] / 'stone.hlsl', 1,
                         model_space=True, exterior_weather={'response': weather.STONE}, extend=extend)
    finish = save_material(candidate, spec['material'])
    mesh = create_mesh(data['lods'][0], finish, spec['mesh'].split('.')[0])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    scratch_path = head.ASSET_ROOT + '/SM_ImportLOD'
    try:
        for level, geometry in enumerate(data['lods'][1:], 1):
            scratch = create_mesh(geometry, finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot install ancient head LOD ' + str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if mesh.get_num_lods() != 4 or not editor.set_lod_screen_sizes(mesh, data['screen_sizes']):
        raise RuntimeError('Cannot configure ancient head LODs')
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh, level, settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    collision_lod.apply(mesh)
    counts = [mesh.get_num_triangles(level) for level in range(4)]
    if counts != [len(level['triangles']) // 3 for level in data['lods']]:
        raise RuntimeError('Ancient head import changed topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ancient head')
    print('ANCIENT_HEAD_IMPORT_PASS', spec['mesh'], counts)


if __name__ == '__main__':
    build(head.TILTED_IDENTITY if len(sys.argv) > 1 and sys.argv[1] == 'tilted' else head.IDENTITY)
