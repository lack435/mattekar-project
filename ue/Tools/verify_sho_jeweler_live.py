"""Verify permanent jeweler routes in a fresh PIE without an audition."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_smith import distant_bake, expected_chain  # noqa: E402

ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Jeweler/'
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Jeweler'


def verify():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play near the Sho jeweler and allow its rooms to stream first')
    actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
    assert not any('MattekarArtPreviewSession' in [str(t) for t in a.tags] for a in actors),'Transient art audition still active'
    components=[c for a in actors
                for c in a.get_components_by_class(unreal.StaticMeshComponent)]
    assert not any(c.component_has_tag('MattekarArtPreviewSession') for c in components),'Transient art audition still active'
    exteriors=[c for c in components if c.component_has_tag('ShoJewelerBound')]
    rooms=[c for c in components if c.component_has_tag('ShoJewelerInteriorBound')]
    assert exteriors and rooms,'Missing permanent exterior/room route'
    policy=json.loads((SOURCE/'counts.json').read_text())['exterior']
    exterior=unreal.load_asset(ROOT+'SM_exterior')
    triangles,sections=expected_chain('exterior',policy,source=SOURCE,root=ROOT)
    assert [exterior.get_num_triangles(i) for i in range(exterior.get_num_lods())]==triangles
    assert [exterior.get_num_sections(i) for i in range(exterior.get_num_lods())]==sections
    # Collision takes the deepest authored level, never the distant bake.
    close=len(triangles)-(1 if distant_bake(SOURCE,ROOT,'exterior') else 0)
    assert exterior.get_editor_property('lod_for_collision')==close-1
    shapes=set()
    for source in exteriors+rooms:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.component_has_tag('ShoJewelerAuthored')]
        assert len(details)==(2 if source in exteriors else 1),(source.get_path_name(),len(details))
        for detail in details:
            assert detail.is_visible() and source.static_mesh!=detail.static_mesh
            assert detail.static_mesh.get_path_name().startswith(ROOT)
            assert source.get_world_transform().is_near_equal(detail.get_world_transform())
            assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        if source in rooms:shapes.add(detail.static_mesh.get_name())
    assert shapes=={'SM_room_%08X'%i for i in range(0x03550000,0x0355000F)},shapes
    stairs=[c for c in components if c.component_has_tag('AcSource_0x02000291')]
    assert stairs,'No native jeweler stair streamed'
    for source in stairs:
        details=[c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                 if c.static_mesh and c.static_mesh.get_path_name()==ROOT+'SM_stair_02000291.SM_stair_02000291']
        assert len(details)==1 and details[0].is_visible() and not source.is_visible()
        assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
        assert details[0].get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
    report=dict(exteriors=len(exteriors),rooms=len(rooms),room_shapes=sorted(shapes),stairs=len(stairs),saved_only=True)
    print('JEWELER_LIVE_VERIFIED',json.dumps(report))
    return report


if __name__=='__main__':verify()
