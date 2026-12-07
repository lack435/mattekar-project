"""Check saved marker topology, finish, shader tiers and live permanent bindings."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from settlement_marker_source import ROOT, validate_source


def verify_facing(mesh, level):
    """Use the saved triangles, not the input JSON: both closed pieces must face out."""
    description = mesh.get_static_mesh_description(level)
    volume = 0.0
    for index in range(description.get_triangle_count()):
        triangle = unreal.TriangleID(index)
        positions = [description.get_vertex_position(description.get_vertex_instance_vertex(
            description.get_triangle_vertex_instance(triangle, corner))) for corner in range(3)]
        a, b, c = positions
        # UE computes cross(C-A,B-A), opposite to the source's right-handed cross.
        volume += unreal.MathLibrary.dot_vector_vector(a, unreal.MathLibrary.cross_vector_vector(b, c)) / 6
    if volume >= 0:
        raise RuntimeError(f'Inward-facing saved marker: {mesh.get_name()} LOD{level}')
    print('MARKER_FACING', mesh.get_name(), level, 'outward', round(volume, 2))


def saved():
    record, _parts = validate_source()
    for name in ('Column', 'Figure'):
        mesh = unreal.load_asset(ROOT + '/SM_' + name)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved marker LOD chain: ' + name)
        if [mesh.get_num_triangles(level) for level in range(4)] != record['triangles'][name]:
            raise RuntimeError('Saved marker topology mismatch: ' + name)
        if any(mesh.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Unexpected marker draw sections: ' + name)
        for level in range(4):
            verify_facing(mesh, level)
        if mesh.get_material(0).get_path_name() != ROOT + '/M_Bronze.M_Bronze':
            raise RuntimeError('Marker has an unexpected saved material')
        if mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError('Marker unexpectedly uses Nanite')
    import surface_shader_variants as contract
    master = ROOT + '/M_Bronze'
    if unreal.load_asset(master).get_editor_property('two_sided'):
        raise RuntimeError('Two-sided marker material can hide inward-facing geometry')
    for path in [master] + [contract.authored_variant_path(master, tier) for tier in contract.TIERS]:
        material = unreal.load_asset(path)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(path + ': ' + str(errors))
        print('MARKER_SHADER', path, unreal.MaterialEditingLibrary.get_statistics(material))
    print('MARKER_SAVED_PASS: two meshes, eight LODs, five material shader maps')


def live():
    from art_preview_session import TAG
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent marker bindings')
    count = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Temporary art preview is still active')
        parts = [part for part in actor.get_components_by_class(unreal.StaticMeshComponent)
                 if part.static_mesh and part.static_mesh.get_path_name().startswith(ROOT + '/SM_')]
        if not parts:
            continue
        if len(parts) != 2 or any(part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
                                  or not part.get_editor_property('visible') for part in parts):
            raise RuntimeError('Permanent marker lost a part or added collision')
        if not actor.get_component_by_class(unreal.AcSettlementMarkerMotionComponent):
            raise RuntimeError('Permanent marker has no native motion driver')
        if parts[0].get_material(0) != parts[1].get_material(0):
            raise RuntimeError('Marker pieces do not share the same finish/weather binding')
        count += 1
    if not count:
        raise RuntimeError('No resident permanent marker to verify')
    print('MARKER_LIVE_PASS', count, 'native motion drivers; no temporary preview')


if __name__ == '__main__':
    live() if len(sys.argv) > 1 and sys.argv[1] == 'live' else saved()
