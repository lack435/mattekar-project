"""Verify the saved inn route in Play without applying a transient audition."""
import json
import unreal


def verify():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start editor Play near an inn first')
    components = [component for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
                  for component in actor.get_components_by_class(unreal.StaticMeshComponent)]
    sources = [c for c in components if c.component_has_tag('AcSource_0x01000D36')]
    expected = [(-1050, -1050, 350), (-850, -950, 750), (850, -950, 750), (1050, -1050, 350),
                (1050, 1050, 350), (850, 850, 750), (-850, 850, 750), (-1050, 1050, 350)]
    if not sources:
        raise RuntimeError('No streamed inn exterior')
    reports = []
    for source in sources:
        assert source.component_has_tag('ShoInnBound'), 'Inn source did not bind saved assets'
        details = [c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                   if c.component_has_tag('ShoInnAuthored')]
        assert len(details)==1, ('Expected one saved inn mesh', len(details))
        detail = details[0]
        assert detail.static_mesh.get_path_name()=='/Game/Mattekar/Rendition/WorldArt/Sho/Inn/SM_exterior.SM_exterior'
        assert detail.is_visible() and detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert source.get_world_transform().is_near_equal(detail.get_world_transform())
        assert source.static_mesh!=detail.static_mesh, 'Native collision mesh replaced'
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        corners = []
        for component in components:
            if not component.component_has_tag('AcSource_0x010009D2'):
                continue
            local = unreal.MathLibrary.inverse_transform_location(source.get_world_transform(), component.get_world_location())
            if not any((local-unreal.Vector(*position)).length()<1 for position in expected):
                continue
            assert all('M_hidden' in component.get_material(i).get_base_material().get_name() for i in range(component.get_num_materials())), component.get_path_name()
            corners.append(component)
        assert len(corners)==8, ('Expected eight fitted native corners', len(corners))
        reports.append(dict(source=source.get_path_name(), detail=detail.get_path_name(), corners=8,
            native_collision=str(source.get_collision_enabled()), triangles=[detail.static_mesh.get_num_triangles(i) for i in range(detail.static_mesh.get_num_lods())],
            sections=[detail.static_mesh.get_num_sections(i) for i in range(detail.static_mesh.get_num_lods())]))
    rooms = [c for c in components if c.component_has_tag('ShoInnInteriorBound')]
    room_counts = {}
    for source in rooms:
        details = [c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                   if c.component_has_tag('ShoInnAuthored') and c.static_mesh.get_name().startswith('SM_room_0364')]
        assert len(details)==1, ('Expected one saved room', source.get_path_name(), len(details))
        detail = details[0]
        assert detail.is_visible() and source.static_mesh!=detail.static_mesh
        assert source.get_world_transform().is_near_equal(detail.get_world_transform())
        assert detail.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
        assert all('M_hidden' in source.get_material(i).get_base_material().get_name() for i in range(source.get_num_materials()))
        name = detail.static_mesh.get_name()
        room_counts[name] = room_counts.get(name, 0)+1
    assert set(room_counts)=={'SM_room_0364%04X'%i for i in range(8)}, ('Missing streamed rooms', room_counts)
    stairs = [c for c in components if c.component_has_tag('AcSource_0x020002FE')]
    assert stairs, 'No streamed inn stair'
    for source in stairs:
        details = [c for c in source.get_owner().get_components_by_class(unreal.StaticMeshComponent)
                   if c.static_mesh and c.static_mesh.get_path_name()=='/Game/Mattekar/Rendition/WorldArt/Sho/Inn/SM_stair_020002FE.SM_stair_020002FE']
        assert len(details)==1 and details[0].is_visible() and not source.is_visible(), 'Stair replacement did not bind'
        assert source.get_world_transform().is_near_equal(details[0].get_world_transform())
        assert details[0].get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)==unreal.CollisionResponseType.ECR_IGNORE
    report = dict(exteriors=reports, rooms=room_counts, stairs=len(stairs), saved_only=True)
    from pathlib import Path
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from manifest_io import write_json_atomic
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoInnLiveVerification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_INN_LIVE_VERIFIED', json.dumps(report))
    return report


if __name__=='__main__':
    verify()
