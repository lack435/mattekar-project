"""Verify permanent tower owners in a fresh PIE without an audition."""
import json
import unreal

ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Tower/'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the Sho tower first')
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    assert not any(c.component_has_tag('MattekarArtPreviewSession') for c in components),'Transient art audition still active'
    exteriors=[c for c in components if c.component_has_tag('ShoTowerBound')]
    rooms=[c for c in components if c.component_has_tag('ShoTowerInteriorBound')]
    assert exteriors and rooms,'Missing permanent exterior/room route'
    shapes=set()
    for source in exteriors+rooms:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('ShoTowerAuthored')]
        assert len(details)==(3 if source in exteriors else 1),(source.get_path_name(),len(details))
        for detail in details:
            assert detail.is_visible() and source.static_mesh!=detail.static_mesh
            assert detail.static_mesh.get_path_name().startswith(ROOT)
            assert source.get_world_transform().is_near_equal(detail.get_world_transform())
            assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        if source in rooms:shapes.add(detail.static_mesh.get_name())
    assert shapes=={'SM_room_%08X'%i for i in range(0x03630000,0x0363000F)},shapes
    stairs={}
    for identity in ('020002F7','020002F8'):
        sources=[c for c in components if c.component_has_tag('AcSource_0x'+identity)]
        assert sources,'No native tower stair streamed: '+identity
        for source in sources:
            details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                     if c.static_mesh and c.static_mesh.get_path_name()==ROOT+'SM_stair_'+identity+'.SM_stair_'+identity]
            assert len(details)==1 and details[0].is_visible() and not source.is_visible()
            assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
            assert details[0].get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        stairs[identity]=len(sources)
    door_positions=[unreal.Vector(*p) for p in ((0,755,200),(0,-752.5,500),(0,755,500),(755,0,500),(-755,0,500))]
    doors=[]
    for source in exteriors:
        pose=source.get_world_transform()
        found=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
               for c in a.get_components_by_class(unreal.SkeletalMeshComponent)
               if any((pose.inverse_transform_location(c.get_world_location())-p).length()<2 for p in door_positions)]
        if len(found)==5:doors=found;break
    assert len(doors)==5,'Missing native moving door owners in the reviewed tower'
    report=dict(exteriors=len(exteriors),rooms=len(rooms),room_shapes=sorted(shapes),stairs=stairs,
                native_doors=len(doors),saved_only=True)
    print('SHO_TOWER_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
