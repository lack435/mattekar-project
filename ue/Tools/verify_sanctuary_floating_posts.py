"""Verify the saved exact post route in fresh PIE; optional: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_floating_posts import ROOT, COUNTS


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE with Sanctuary floating posts streamed')
    count = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Retire previews before verifying the permanent post route')
        components = actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            pieces = [p for p in components if p.get_attach_parent() == source and p.component_has_tag('CragstoneAuthored')]
            if not source.component_has_tag('AcSource_0x01002A03'):
                if any(p.static_mesh.get_path_name().startswith(ROOT) for p in pieces):
                    raise RuntimeError('Floating post attached to a different identity')
                continue
            if len(pieces) != 1 or pieces[0].static_mesh.get_path_name().split('.')[0] != ROOT+'SM_post':
                raise RuntimeError('Incorrect saved floating post')
            piece = pieces[0]
            if source.is_visible() != classic or piece.is_visible() == classic:
                raise RuntimeError('Incorrect floating post presentation visibility')
            if source.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY:
                raise RuntimeError('Native post lost its query collision')
            if not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Floating post owner frame differs')
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Floating post distance LOD is forced')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Floating post presentation took pawn collision')
            if not isinstance(piece.get_material(0), unreal.MaterialInstanceDynamic):
                raise RuntimeError('Missing floating post weather wrapper')
            mesh = piece.static_mesh
            if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != list(COUNTS) or any(
                    mesh.get_num_sections(i) != 1 for i in range(4)):
                raise RuntimeError('Incomplete saved floating post LODs')
            count += 1
    if not count:
        raise RuntimeError('Stream at least one real floating post')
    print('FLOATING_POSTS_LIVE_PASS', count, 'Classic' if classic else 'Remastered',
          'automatic LODs; native collision; exact identity; no audition')
    return count


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
