"""Check saved courtyard routing in fresh PIE at 1444; optional: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import ROOT, payload


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE at 1444')
    part = payload('CourtyardPaving')['courtyard_paving']
    expected = [len(level['triangles'])//3 for level in [part['geometry'], *part['lods']]]
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    owners = []
    pieces = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            point = component.get_world_location()
            if int((point.x+origin.x)//19200) != 0x14 or int(-(point.y+origin.y)//19200) != 0x44:
                continue
            if component.component_has_tag('AcSource_0x010011C6'):
                owners.append(component)
            if component.component_has_tag('SanctuaryCourtyardPavingAuthored'):
                pieces.append(component)
    if len(owners) != 2 or len(pieces) != 2:
        raise RuntimeError('Wait for both saved courtyard owners: '+str((len(owners),len(pieces))))
    for source in owners:
        attached = [piece for piece in pieces if piece.get_attach_parent() == source]
        if len(attached) != 1 or not source.component_has_tag('CragstoneAuthoredBound'):
            raise RuntimeError('Incorrect route ownership')
        piece = attached[0]
        mesh = piece.static_mesh
        if not source.is_visible() or piece.is_visible() == classic:
            raise RuntimeError('Incorrect native or rendition visibility')
        if not mesh.get_path_name().startswith(ROOT+'CourtyardPaving/'):
            raise RuntimeError('Dressing is not the permanent saved asset')
        if not piece.get_world_transform().equals(source.get_world_transform()):
            raise RuntimeError('Paving moved out of its native frame')
        if piece.get_editor_property('forced_lod_model') != 0:
            raise RuntimeError('Automatic LODs overridden')
        if source.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY:
            raise RuntimeError('Native slab collision changed')
        if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
            raise RuntimeError('Dressing acquired gameplay collision')
        if piece.get_editor_property('affect_dynamic_indirect_lighting') or piece.get_editor_property('affect_distance_field_lighting'):
            raise RuntimeError('Dressing duplicates native GI ownership')
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected:
            raise RuntimeError('Saved authored LODs differ from source')
        if mesh.get_material(0).get_path_name().split('.')[0] != part['material']:
            raise RuntimeError('Saved finish changed')
        if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Incorrect camera collision LOD')
        finish = source.get_material(0)
        while isinstance(finish, unreal.MaterialInstance):
            finish = finish.get_editor_property('parent')
        if (finish.get_path_name().split('.')[0] == ROOT+'Hilltop/M_2') == classic:
            raise RuntimeError('Native slab finish did not follow the rendition')
    print('COURTYARD_PAVING_LIVE_PASS', 'Classic' if classic else 'Remastered',
          'two saved owners; four automatic LODs', expected, '; native collision; no preview')


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
