"""Verify permanent grocer lighting in fresh Play without an art-lab audition."""
import json
from pathlib import Path

import unreal


def verify():
    assert not getattr(unreal, '_grocer_hidden_housings', None), 'Restore the private housing audition first'
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start Play near the Shoushi bamboo grocer')
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
    meshes = [c for a in actors for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    anchor = unreal.Vector(4201764 - origin.x, -1647036 - origin.y, 2004 - origin.z)
    shell = min((c for c in meshes if c.component_has_tag('ShoGrocerBound')),
                key=lambda c: (c.get_world_location() - anchor).length())
    assert (shell.get_world_location() - anchor).length() < 1
    frame = shell.get_world_transform()
    table = Path(unreal.Paths.project_plugins_dir()).resolve() / 'AcBridge/Resources/Lighting/prefab_light_slots_v1.json'
    family = next(f for f in json.loads(table.read_text())['prefabs'] if f['name'] == 'family-0384')
    assert not family.get('generated', False)
    assert [r['minimum'] for r in family['rooms']] == [3, 5]
    assert [r['gloomy_minimum'] for r in family['rooms']] == [1, 1]
    assert {c for r in family['rooms'] for c in r['cells']} == {f'0x0384{i:04X}' for i in range(9)}
    slots = [s for r in family['rooms'] for s in r['slots']]
    assert len(slots) == 11 and all(s['kind'] == 'fixture' and s['setup'] == '0x0200033A' for s in slots)
    native, added = [], []
    for component in meshes:
        local = frame.inverse_transform_location(component.get_world_location())
        if not (-550 < local.x < 800 and -550 < local.y < 800 and 0 < local.z < 800):
            continue
        is_slot = component.component_has_tag('MattekarPrefabLightSlot')
        if not is_slot and not component.component_has_tag('AcSource_0x02000338'):
            continue
        parts = [c for c in component.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('MattekarAuthoredProp')]
        lights = component.get_owner().get_components_by_class(unreal.PointLightComponent)
        assert len(parts) == len(lights) == 1
        part, light = parts[0], lights[0]
        assert part.static_mesh.get_path_name() == '/Game/Mattekar/Rendition/WorldArt/Sho/Lighting/SM_wall_lantern.SM_wall_lantern'
        assert part.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
        assert part.get_world_transform().is_near_equal(component.get_world_transform())
        assert not light.get_editor_property('hidden_in_game')
        if is_slot:
            assert component.component_has_tag('AcSource_0x0200033A'), 'Generated non-Sho lamp remains'
            assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
            assert abs(part.get_up_vector().z - 1) < .001 and part.is_visible()
            assert (light.get_world_location() - part.get_world_location() - unreal.Vector(0, 0, -28.25)).length() < .2
            slot = min(slots, key=lambda s: (local - unreal.Vector(*s['location'])).length())
            # Slot actor absolute float positions at 42 km quantize by up to .25 cm.
            assert (local - unreal.Vector(*slot['location'])).length() < .5
            rear = frame.inverse_transform_location(part.get_world_transform().transform_location(unreal.Vector(0, -10.6, -28.25)))
            wall_axis, wall_plane = (1, -500) if slot['yaw'] == 0 else (0, -500)
            assert abs(rear.to_tuple()[wall_axis] - wall_plane) < .5
            added.append(local)
        else:
            assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_ONLY
            assert light.is_visible(), 'Native emitter must remain enabled'
            assert part.is_visible() == (local.z < 700), 'Only upper housings are masked'
            native.append(local)
    assert len(native) == len(added) == 4, (len(native), len(added))
    for point in ((-387.5, -385, 747.5), (162.5, 160, 747.5), (-477.5, -472.5, 390), (755, -472.5, 290)):
        assert min((p - unreal.Vector(*point)).length() for p in native) < 1, ('native anchor', point)
    for point in ((150, -489.4, 635), (-489.4, 625, 280), (-489.4, 150, 280), (425, -489.4, 280)):
        assert min((p - unreal.Vector(*point)).length() for p in added) < .5, ('added mount', point)
    print('GROCER_SAVED_LIGHTING_VERIFIED: four native emitters; two upper housings masked; four wall-seated Sho additions; no audition')


if __name__ == '__main__':
    verify()
