"""Verify permanent ancient-head assets and saved-only native identity routing."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art import ancient_head_catalog as head
from art_preview_session import TAG, source_tag
from material_graph_edit import require_no_play_session
import surface_shader_variants as tiers


def saved():
    require_no_play_session('Verifying saved ancient-head assets')
    for identity, spec in head.variants().items():
        verify_saved(identity, spec)


def verify_saved(identity, spec):
    data = head.validate_source(spec['source'], identity)
    mesh = unreal.load_asset(spec['mesh'])
    if not mesh or mesh.get_num_lods() != 4:
        raise RuntimeError('Missing ancient head LOD chain')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    counts = [mesh.get_num_triangles(i) for i in range(4)]
    if counts != [len(level['triangles']) // 3 for level in data['lods']]:
        raise RuntimeError('Ancient head topology changed')
    screens = list(editor.get_lod_screen_sizes(mesh))
    if len(screens) != 4 or any(abs(a-b) > .0001 for a, b in zip(screens, data['screen_sizes'])):
        raise RuntimeError('Ancient head LOD thresholds changed')
    if any(mesh.get_num_sections(i) != 1 for i in range(4)) or mesh.get_editor_property('nanite_settings').enabled:
        raise RuntimeError('Ancient head must have one section and no Nanite')
    if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('Ancient head must retain native gameplay collision')
    if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Ancient head camera queries need the validated coarse LOD')
    master = unreal.load_asset(spec['material'])
    if mesh.get_material(0) != master or not master.get_editor_property('dithered_lod_transition'):
        raise RuntimeError('Ancient head material or LOD binding changed')
    costs = {}
    for label, path in [('Master', spec['material'])] + [
            (tier, tiers.authored_variant_path(spec['material'], tier)) for tier in tiers.TIERS]:
        material = unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Invalid saved ancient head shader: ' + path)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        costs[label] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    print('ANCIENT_HEAD_SAVED_PASS', json.dumps(dict(identity=f'{identity:08X}', triangles=counts, screens=screens,
          collision_lod=mesh.get_editor_property('lod_for_collision'), surface_costs=costs)))


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE at the Sanctuary heads before checking saved routing')
    specs = head.variants()
    seen = {identity: [] for identity in specs}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in {str(tag) for tag in actor.tags}:
            raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            tags = {str(tag) for tag in component.component_tags}
            identity = next((key for key in specs if source_tag(key) in tags), None)
            if identity is None:
                continue
            if not component.static_mesh or component.static_mesh.get_path_name() != specs[identity]['mesh']:
                raise RuntimeError(f'Head {identity:08X} did not select the saved replacement')
            if component.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Permanent ancient head has a forced preview LOD')
            seen[identity].append(component.get_path_name())
    if any(not rows for rows in seen.values()):
        raise RuntimeError('This check requires upright and tilted heads to be resident')
    print('ANCIENT_HEAD_LIVE_PASS', json.dumps(seen), 'saved mesh; automatic LODs; no preview')


if __name__ == '__main__':
    live() if len(sys.argv) > 1 and sys.argv[1] == 'live' else saved()
