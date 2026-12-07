"""Verify permanent Black Swan lighting in fresh Play without a private audition."""
import json
from pathlib import Path
import unreal


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the Black Swan Inn')
    actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
    meshes=[c for a in actors for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    absolute=lambda c:c.get_world_location()+unreal.Vector(origin.x,origin.y,origin.z)
    shell=min((c for c in meshes if c.component_has_tag('ShoBlackSwanBound')),
        key=lambda c:(absolute(c)-unreal.Vector(4186800,-1637976,2000)).length())
    assert (absolute(shell)-unreal.Vector(4186800,-1637976,2000)).length()<1
    frame=shell.get_world_transform();native=[];added=[]
    table=Path(unreal.Paths.project_plugins_dir()).resolve()/'AcBridge/Resources/Lighting/prefab_light_slots_v1.json'
    family=next(f for f in json.loads(table.read_text())['prefabs'] if f['name']=='family-0366')
    assert not family.get('generated',False)
    assert [r['minimum'] for r in family['rooms']]==[4,4]
    slots=[s for r in family['rooms'] for s in r['slots']]
    assert len(slots)==8 and all(s['kind']=='fixture' and s['setup']=='0x0200033A' for s in slots)
    for component in meshes:
        local=unreal.MathLibrary.inverse_transform_location(frame,component.get_world_location())
        if abs(local.x)>1000 or abs(local.y)>1000 or not 0<local.z<1100:continue
        is_slot=component.component_has_tag('MattekarPrefabLightSlot')
        if not is_slot and not component.component_has_tag('AcSource_0x02000338'):continue
        parts=[c for c in component.get_owner().get_components_by_class(unreal.StaticMeshComponent)
               if c.component_has_tag('MattekarAuthoredProp')]
        lights=component.get_owner().get_components_by_class(unreal.PointLightComponent)
        assert len(parts)==len(lights)==1
        part=parts[0];light=lights[0]
        assert part.static_mesh.get_path_name()=='/Game/Mattekar/Rendition/WorldArt/Sho/Lighting/SM_wall_lantern.SM_wall_lantern'
        assert part.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
        assert abs(part.get_up_vector().z-1)<.001
        assert part.get_world_transform().is_near_equal(component.get_world_transform())
        expected=part.get_world_location()+unreal.Vector(0,0,-28.25)
        assert (light.get_world_location()-expected).length()<.2
        if is_slot:
            assert component.component_has_tag('AcSource_0x0200033A'),'Generated non-Sho lamp remains'
            assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
            added.append(local)
        else:
            assert component.get_collision_enabled()==unreal.CollisionEnabled.QUERY_ONLY
            native.append(local)
    assert len(native)==6 and len(added)==4,(len(native),len(added))
    for point in ((-830,327.5,407.5),(832.5,-330,405),(830.5,318,721.5),
                  (832,-326,721.5),(-127,425.5,407.5),(130,-422.5,407.5)):
        assert min((p-unreal.Vector(*point)).length() for p in native)<1,('retail pose',point)
    for point in ((-833.8,-290,405),(833.8,290,405),(-125,333.8,710),(-125,-333.8,710)):
        assert min((p-unreal.Vector(*point)).length() for p in added)<1,('new mount',point)
    print('BLACK_SWAN_SAVED_LIGHTING_VERIFIED: six unchanged retail fixtures; four added Sho lanterns; no audition')


if __name__=='__main__':verify()
