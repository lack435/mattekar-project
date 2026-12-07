"""Verify permanent Black Swan routes in a fresh PIE without an audition."""
import json
import unreal

ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/BlackSwan/'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the Black Swan Inn first')
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    assert not any(c.component_has_tag('MattekarArtPreviewSession') for c in components),'Transient art audition still active'
    exteriors=[c for c in components if c.component_has_tag('ShoBlackSwanBound')]
    rooms=[c for c in components if c.component_has_tag('ShoBlackSwanInteriorBound')]
    assert exteriors and rooms,'Missing permanent exterior/room route'
    shapes=set()
    for source in exteriors+rooms:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('ShoBlackSwanAuthored')]
        assert len(details)==(2 if source in exteriors else 1),(source.get_path_name(),len(details))
        for detail in details:
            assert detail.is_visible() and source.static_mesh!=detail.static_mesh
            assert detail.static_mesh.get_path_name().startswith(ROOT)
            assert source.get_world_transform().is_near_equal(detail.get_world_transform())
            assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        if source in rooms:shapes.add(detail.static_mesh.get_name())
    assert shapes=={'SM_room_%08X'%i for i in range(0x03660000,0x03660008)},shapes
    stairs=[c for c in components if c.component_has_tag('AcSource_0x02000303')]
    assert stairs,'No native Black Swan stair streamed'
    for source in stairs:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.static_mesh and c.static_mesh.get_path_name()==ROOT+'SM_stair_02000303.SM_stair_02000303']
        assert len(details)==1 and details[0].is_visible() and not source.is_visible()
        assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
        assert details[0].get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
    report=dict(exteriors=len(exteriors),rooms=len(rooms),room_shapes=sorted(shapes),stairs=len(stairs),saved_only=True)
    print('BLACK_SWAN_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
