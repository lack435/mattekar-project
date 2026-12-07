"""Saved corner palm payload, shader cost and native Setup-only routing checks."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art import corner_palm_catalog as palm
from art_preview_session import TAG, source_tag
import surface_shader_variants as tiers


def saved():
    data = palm.validate_source()
    mesh = unreal.load_asset(palm.MESH_PATH)
    if not mesh or mesh.get_num_lods() != 4:
        raise RuntimeError('Missing corner palm LOD chain')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    counts = [mesh.get_num_triangles(i) for i in range(4)]
    if counts != [len(g['triangles']) // 3 for g in data['lods']]:
        raise RuntimeError('Corner palm topology changed')
    screens = editor.get_lod_screen_sizes(mesh)
    if len(screens) != 4 or any(abs(a-b) > .0001 for a, b in zip(screens, data['screen_sizes'])):
        raise RuntimeError('Corner palm screen thresholds changed')
    if any(mesh.get_num_sections(i) != 1 for i in range(4)) or mesh.get_editor_property('nanite_settings').enabled:
        raise RuntimeError('Corner palm must have one section and no Nanite')
    if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('Corner palm must retain native gameplay collision')
    if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Corner palm query collision must use the validated coarse LOD')
    master = unreal.load_asset(palm.MATERIAL_PATH)
    if mesh.get_material(0) != master or not master.get_editor_property('dithered_lod_transition'):
        raise RuntimeError('Corner palm material or dithered LOD binding changed')
    costs = {}
    for label, path in [('Master', palm.MATERIAL_PATH)] + [
            (tier, tiers.authored_variant_path(palm.MATERIAL_PATH, tier)) for tier in tiers.TIERS]:
        material = unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Invalid saved corner palm shader: ' + path)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        costs[label] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    print('CORNER_PALM_SAVED_PASS', json.dumps(dict(triangles=counts, screens=list(screens),
          collision_lod=mesh.get_editor_property('lod_for_collision'), surface_costs=costs)))


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE at a native corner palm before checking saved routing')
    seen = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        tags = {str(tag) for tag in actor.tags}
        if tags.intersection({TAG, 'CornerBroadleafPalm219OutdoorPreview'}):
            raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if source_tag(palm.IDENTITY) not in {str(tag) for tag in component.component_tags}:
                continue
            if not component.static_mesh or component.static_mesh.get_path_name() != palm.MESH_PATH:
                raise RuntimeError('Native corner palm did not select the saved replacement')
            if component.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Permanent corner palm has a forced preview LOD')
            seen.append(component.get_path_name())
    if not seen:
        raise RuntimeError('No native corner palm is resident')
    print('CORNER_PALM_LIVE_PASS', json.dumps(seen), 'saved mesh; automatic LODs; no preview')


if __name__ == '__main__':
    live() if len(sys.argv) > 1 and sys.argv[1] == 'live' else saved()
