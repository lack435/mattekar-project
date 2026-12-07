"""Verify saved grocer ownership in fresh PIE, with no temporary audition."""
import json
import unreal

ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Grocer/'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the grocer first')
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    assert not any(c.component_has_tag('MattekarArtPreviewSession') for c in components),'Transient audition still active'
    exteriors=[c for c in components if c.component_has_tag('ShoGrocerBound')]
    rooms=[c for c in components if c.component_has_tag('ShoGrocerInteriorBound')]
    assert exteriors and rooms,'Missing permanent grocer route'
    shapes=set()
    expected=set()
    for source in exteriors+rooms:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('ShoGrocerAuthored')]
        assert len(details)==(3 if source in exteriors else 1),(source.get_path_name(),len(details))
        for detail in details:
            assert detail.is_visible() and source.static_mesh!=detail.static_mesh
            assert detail.static_mesh.get_path_name().startswith(ROOT)
            assert detail.get_editor_property('forced_lod_model')==0,'Forced preview LOD remains'
            assert source.get_world_transform().is_near_equal(detail.get_world_transform())
            assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        if source in exteriors:
            shingled=any(c.static_mesh.get_path_name().startswith(ROOT+'Shingled/') for c in details)
            first=0x04D30000 if shingled else 0x03840000
            expected.update('SM_room_%08X'%(0x03840002 if i==2 else first+i) for i in range(9))
        if source in rooms:shapes.add(details[0].static_mesh.get_name())
    assert shapes==expected,(shapes,expected)
    stairs=[c for c in components if c.component_has_tag('AcSource_0x0200030C')]
    assert stairs,'Missing native grocer stair'
    for source in stairs:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.static_mesh and c.static_mesh.get_path_name()==ROOT+'SM_stair_0200030C.SM_stair_0200030C']
        assert len(details)==1 and details[0].is_visible() and not source.is_visible()
        assert details[0].get_editor_property('forced_lod_model')==0,'Forced stair LOD remains'
        assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
        assert details[0].get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
    report=dict(exteriors=len(exteriors),rooms=len(rooms),room_shapes=sorted(shapes),stairs=len(stairs),saved_only=True)
    print('SHO_GROCER_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
