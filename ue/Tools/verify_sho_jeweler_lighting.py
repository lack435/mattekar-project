"""Verify permanent jeweler lighting in fresh Play without a private audition."""
import json
from pathlib import Path
import unreal


def verify():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start Play near the Shoushi jeweler')
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
    meshes = [c for a in actors for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    anchor = unreal.Vector(4191648, -1650288, 2000)
    absolute = lambda c: c.get_world_location() + unreal.Vector(origin.x, origin.y, origin.z)
    shell = min((c for c in meshes if c.component_has_tag('ShoJewelerBound')),
                key=lambda c: (absolute(c) - anchor).length())
    assert (absolute(shell) - anchor).length() < 1
    frame = shell.get_world_transform()
    native, added = [], []
    table = Path(unreal.Paths.project_plugins_dir()).resolve() / 'AcBridge/Resources/Lighting/prefab_light_slots_v1.json'
    family = next(f for f in json.loads(table.read_text())['prefabs'] if f['name'] == 'family-0355')
    assert not family.get('generated', False)
    assert [r['minimum'] for r in family['rooms']] == [7, 4]
    assert [r['gloomy_minimum'] for r in family['rooms']] == [1, 1]
    assert {c for r in family['rooms'] for c in r['cells']} == {f'0x0355{i:04X}' for i in range(15)}
    slots = [s for r in family['rooms'] for s in r['slots']]
    assert len(slots) == 15 and all(s['kind'] == 'fixture' and s['setup'] == '0x0200033A' for s in slots)
    for component in meshes:
        local = unreal.MathLibrary.inverse_transform_location(frame, component.get_world_location())
        if abs(local.x) > 1100 or abs(local.y) > 800 or not 0 < local.z < 850:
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
        assert abs(part.get_up_vector().z - 1) < .001
        assert part.get_world_transform().is_near_equal(component.get_world_transform())
        assert (light.get_world_location() - part.get_world_location() - unreal.Vector(0, 0, -28.25)).length() < .2
        if is_slot:
            assert component.component_has_tag('AcSource_0x0200033A'), 'Generated non-Sho lamp remains'
            assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
            added.append(local)
        else:
            assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_ONLY
            native.append(local)
    assert len(native) == 4 and len(added) == 7, (len(native), len(added))
    for point in ((-620, -702.5, 300), (625, 700, 307.5), (482.5, 477.5, 670), (-480, -475, 670)):
        assert min((p - unreal.Vector(*point)).length() for p in native) < 1, ('retail pose', point)
    for point in ((-957.5, 450, 300), (957.5, -450, 300), (325, -481.3, 295),
                  (-325, 481.3, 295), (-521.3, 0, 300), (482.8, -325, 670), (-477.5, 325, 670)):
        assert min((p - unreal.Vector(*point)).length() for p in added) < 1, ('new mount', point)
    print('JEWELER_SAVED_LIGHTING_VERIFIED: four retail fixtures; seven added Sho lanterns; no audition')


if __name__ == '__main__':
    verify()
