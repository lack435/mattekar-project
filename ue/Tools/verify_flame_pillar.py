"""Verify saved pillar assets and automatic native-bone/light bindings in PIE."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from flame_pillar_source import ROOT, validate_source


def saved():
    record, _data = validate_source()
    mesh = unreal.load_asset(ROOT + '/SM_FlamePillar')
    if not mesh or mesh.get_num_lods() != 3:
        raise RuntimeError('Missing saved flame-pillar LOD chain')
    if [mesh.get_num_triangles(level) for level in range(3)] != record['triangles']:
        raise RuntimeError('Saved flame-pillar topology mismatch')
    if any(mesh.get_num_sections(level) != 1 for level in range(3)):
        raise RuntimeError('Unexpected flame-pillar sections')
    for level in range(3):
        description = mesh.get_static_mesh_description(level)
        volume = 0.0
        for index in range(description.get_triangle_count()):
            triangle = unreal.TriangleID(index)
            a, b, c = [description.get_vertex_position(description.get_vertex_instance_vertex(
                description.get_triangle_vertex_instance(triangle, corner))) for corner in range(3)]
            volume += unreal.MathLibrary.dot_vector_vector(a, unreal.MathLibrary.cross_vector_vector(b, c)) / 6
        if volume >= 0:
            raise RuntimeError('Inward-facing saved flame pillar at LOD' + str(level))
    master = ROOT + '/M_FlamePillar'
    if mesh.get_material(0).get_path_name() != master + '.M_FlamePillar':
        raise RuntimeError('Unexpected saved pillar material')
    import surface_shader_variants as contract
    for path in [master] + [contract.authored_variant_path(master, tier) for tier in contract.TIERS]:
        finish = unreal.load_asset(path)
        if not finish:
            raise RuntimeError('Missing saved pillar material: ' + path)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(path + ': ' + str(errors))
    if unreal.load_asset(master).get_editor_property('two_sided'):
        raise RuntimeError('Two-sided pillar can hide incorrect winding')
    print('FLAME_PILLAR_SAVED_PASS', record['triangles'], 'outward; saved finish and four shader tiers')


def live():
    from art_preview_session import TAG
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent pillar bindings')
    count = 0
    lit = 0
    sources = set()
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Temporary art audition is still active')
        parts = [part for part in actor.get_components_by_class(unreal.StaticMeshComponent)
                 if part.static_mesh and part.static_mesh.get_path_name() == ROOT + '/SM_FlamePillar.SM_FlamePillar']
        if not parts:
            continue
        lights = [light for light in actor.get_components_by_class(unreal.PointLightComponent)
                  if 'MattekarFlamePillarLight' in [str(tag) for tag in light.component_tags]]
        if any(light.get_attach_parent() not in parts for light in lights):
            raise RuntimeError('Detached pillar light')
        # A streamed landblock actor can hold several independently animated pillars.
        for part in parts:
            source = part.get_attach_parent()
            if source in sources:
                raise RuntimeError('Duplicate replacement on one native pillar')
            sources.add(source)
            if (part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
                    or not part.get_editor_property('visible') or str(part.get_attach_socket_name()) != 'Part00'):
                raise RuntimeError('Pillar lost its native bone, visibility or collision boundary')
            native = source.get_socket_transform('Part00', unreal.RelativeTransformSpace.RTS_WORLD)
            if (part.get_world_location() - native.translation).length() > .01:
                raise RuntimeError('Pillar position differs from native Part00')
            expected = native.rotation
            actual = part.get_world_transform().rotation
            dot = sum(getattr(expected, axis) * getattr(actual, axis) for axis in ('x', 'y', 'z', 'w'))
            if abs(abs(dot) - 1) > 1e-5:
                raise RuntimeError('Pillar rotation differs from native Part00')
            owned = [light for light in lights if light.get_attach_parent() == part]
            if len(owned) > 1:
                raise RuntimeError('Duplicate pillar light')
            lit += sum(light.get_editor_property('visible') and light.get_editor_property('intensity') > 0 for light in owned)
            count += 1
    if not count or not lit:
        raise RuntimeError('No permanent illuminated pillar near the player')
    print('FLAME_PILLAR_LIVE_PASS', count, 'native Part00 replacements;', lit, 'nearby lights; no audition')


if __name__ == '__main__':
    live() if len(sys.argv) > 1 and sys.argv[1] == 'live' else saved()
