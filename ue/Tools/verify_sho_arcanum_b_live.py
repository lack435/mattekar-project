"""Verify saved Arcanum bindings in fresh Play near a complete streamed copy."""
import json
import unreal

ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/ArcanumB/'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the Arcanum first')
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    assert not any(c.component_has_tag('MattekarArtPreviewSession') for c in components),'Transient audition is still active'
    exteriors=[c for c in components if c.component_has_tag('ShoArcanumBBound')]
    rooms=[c for c in components if c.component_has_tag('ShoArcanumBInteriorBound')]
    assert exteriors and rooms,'Missing permanent Arcanum binding'
    shapes=set()
    for source in exteriors+rooms:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('ShoArcanumBAuthored')]
        assert len(details)==(3 if source in exteriors else 1),(source.get_path_name(),len(details))
        exterior=min(exteriors,key=lambda c:(c.get_world_location()-source.get_world_location()).length())
        for detail in details:
            assert detail.is_visible() and detail.static_mesh!=source.static_mesh
            assert detail.static_mesh.get_path_name().startswith(ROOT)
            assert detail.get_editor_property('forced_lod_model')==0,'Forced preview LOD remains'
            actual=detail.get_world_transform();expected=exterior.get_world_transform()
            assert (actual.translation-expected.translation).length()<.01,'Authored room translation misses exterior'
            assert (actual.scale3d-expected.scale3d).length()<.000001,'Authored room scale misses exterior'
            # Mirrored rotations retain float quaternion components. Comparing
            # their angular distance before normalization can reject even the
            # exact same 90-degree rotation; compare the two quaternion signs.
            a,b=actual.rotation.to_tuple(),expected.rotation.to_tuple()
            assert min(sum((x-y)**2 for x,y in zip(a,b)),sum((x+y)**2 for x,y in zip(a,b)))<1e-10,'Authored room rotation misses exterior'
            assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
            assert all(detail.get_material(i).get_base_material().get_path_name().startswith('/Game/Mattekar/')
                       for i in range(detail.get_num_materials())),'Temporary material binding'
        if source in rooms:shapes.add(details[0].static_mesh.get_name())
    assert shapes=={'SM_room_%08X'%i for i in range(0x04C50000,0x04C50007)},shapes
    report=dict(exteriors=len(exteriors),rooms=len(rooms),room_shapes=sorted(shapes),saved_only=True,
                automatic_lods=True,common_unshrunk_frame=True)
    print('SHO_ARCANUM_B_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
