"""Verify permanent Sho inn mounts and slot fixtures in editor Play."""
import json
from pathlib import Path
import sys
import unreal

MOUNTS=[((-831,-681,292),(-833.8,-300,280),-90),
        ((-640,635,495),(-480,833.8,280),180),
        ((630,-679,492),(833.8,-420,280),90),
        ((-284,-331,987),(-633.8,-300,735),-90),
        ((287,289,990),(633.8,250,735),90)]


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start editor Play near a Sho inn')
    if getattr(unreal,'_sho_inn_lighting_preview',None):raise RuntimeError('Restore the temporary lighting audition first')
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    buildings=[c for c in components if c.component_has_tag('ShoInnBound')]
    native=[c for c in components if c.component_has_tag('AcSource_0x02000338')]
    report=[]
    for building in buildings:
        frame=building.get_world_transform();matched=0
        for source in native:
            poses=[source.get_instance_transform(i,True) for i in range(source.get_instance_count())] if isinstance(source,unreal.InstancedStaticMeshComponent) else [source.get_world_transform()]
            for index,pose in enumerate(poses):
                local=unreal.MathLibrary.inverse_transform_location(frame,pose.translation)
                match=next((m for m in MOUNTS if (local-unreal.Vector(*m[0])).length()<1),None)
                if not match:continue
                parts=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent) if c.component_has_tag('MattekarAuthoredProp')]
                assert len(parts)==1,('Expected one saved fixture',source.get_path_name())
                part=parts[0]
                drawn=part.get_instance_transform(index,True) if isinstance(part,unreal.InstancedStaticMeshComponent) else part.get_world_transform()
                expected=unreal.MathLibrary.transform_location(frame,unreal.Vector(*match[1]))
                assert (drawn.translation-expected).length()<.2,('Incorrect permanent mount',match,drawn.translation)
                direction=unreal.MathLibrary.transform_direction(frame,unreal.MathLibrary.get_right_vector(unreal.Rotator(yaw=match[2])))
                actual=unreal.MathLibrary.transform_direction(drawn,unreal.Vector(0,1,0))
                assert (direction-actual).length()<.001,'Lantern glazing faces away from room'
                assert part.is_visible() and part.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
                emitter=unreal.MathLibrary.transform_location(drawn,unreal.Vector(0,0,-28.25))
                lights=source.get_owner().get_components_by_class(unreal.PointLightComponent)
                assert any((light.get_world_location()-emitter).length()<.2 for light in lights),'Native emitter did not follow'
                matched+=1
        slots=[]
        for source in components:
            if not source.component_has_tag('MattekarPrefabLightSlot'):continue
            local=unreal.MathLibrary.inverse_transform_location(frame,source.get_world_location())
            if abs(local.x)>900 or abs(local.y)>950 or not -60<local.z<1200:continue
            assert source.component_has_tag('AcSource_0x0200033A'),'Generated non-Sho fixture remains'
            slots.append([round(local.x,1),round(local.y,1),round(local.z,1)])
        report.append(dict(building=building.get_path_name(),retained_mounts=matched,sho_slots=slots))
    assert any(r['retained_mounts']==5 and len(r['sho_slots'])==2 for r in report),'Canonical seven-lantern layout is not loaded'
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from manifest_io import write_json_atomic
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoInnLightingVerification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_INN_LIGHTING_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
