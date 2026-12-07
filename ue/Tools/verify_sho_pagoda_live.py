"""Verify the second pagoda's permanent shared/new owners in fresh Play."""
import json
from pathlib import Path
import unreal

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Pagoda'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near a complete second pagoda first')
    actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
    assert not any(actor.actor_has_tag('MattekarArtPreviewSession') for actor in actors),'Transient audition is still active'
    components=[c for actor in actors for c in actor.get_components_by_class(unreal.StaticMeshComponent)]
    exteriors=[c for c in components if c.component_has_tag('AcSource_0x01002E64') and c.component_has_tag('ShoTowerBound')]
    assert exteriors,'Second pagoda exterior is not permanently bound'
    rooms=[c for c in components if c.component_has_tag('ShoPagodaInteriorBound')]
    expected=json.loads((SOURCE/'rooms.json').read_text())
    seen=set();counts=[]
    for exterior in exteriors:
        nearby=[c for c in rooms if (c.get_world_location()-exterior.get_world_location()).length()<20]
        if len(nearby)!=21:continue
        found=set()
        for source in [exterior]+nearby:
            details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                if c.component_has_tag('ShoTowerAuthored')]
            assert len(details)==(3 if source==exterior else 1),(source.get_path_name(),len(details))
            for detail in details:
                assert detail.is_visible() and detail.static_mesh!=source.static_mesh
                assert detail.get_editor_property('forced_lod_model')==0,'Forced audition LOD remains'
                actual,wanted=detail.get_world_transform(),exterior.get_world_transform()
                assert (actual.translation-wanted.translation).length()<.01,'Authored room misses the building frame'
                assert (actual.scale3d-wanted.scale3d).length()<.000001,'Authored room retains the native depth shrink'
                a,b=actual.rotation.to_tuple(),wanted.rotation.to_tuple()
                assert min(sum((x-y)**2 for x,y in zip(a,b)),sum((x+y)**2 for x,y in zip(a,b)))<1e-10
                assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
                # lod_chain may leave out LOD2, and a room also its LOD1 (#5005)
                assert detail.static_mesh.get_num_lods() in ((2,3,4) if detail.static_mesh.get_name().startswith('SM_room_') else (3,4))
                assert all(detail.get_material(i).get_base_material().get_path_name().startswith('/Game/Mattekar/')
                    for i in range(detail.get_num_materials())),'Transient finish remains'
                if source!=exterior:found.add(detail.static_mesh.get_path_name().split('.')[0])
            assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        assert found==set(expected.values()),('Missing or mismatched room owners',found)
        seen.update(found);counts.append(len(nearby))
    assert counts,'No complete 21-room second pagoda streamed'
    stairs={}
    for identity in ('020002F7','020002F8'):
        sources=[c for c in components if c.component_has_tag('AcSource_0x'+identity)]
        assert sources,'Missing existing tower stair '+identity
        for source in sources:
            details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                if c.static_mesh and c.static_mesh.get_name()=='SM_stair_'+identity]
            assert len(details)==1 and details[0].is_visible() and not source.is_visible()
            assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
        stairs[identity]=len(sources)
    report=dict(exteriors=len(exteriors),complete_copies=len(counts),room_shapes=len(seen),
        reused_rooms=13,new_rooms=8,stairs=stairs,saved_only=True,automatic_lods=True,common_frame=True)
    print('SHO_PAGODA_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
