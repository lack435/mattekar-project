"""Verify permanent Sanctuary ruin ownership in the currently streamed world."""
from collections import Counter
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_ruin_assemblies import IDENTITIES, ROOT


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent Sanctuary routing')
    expected = {'AcSource_0x' + identity: name for name, identity in IDENTITIES.items()}
    counts = Counter()
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Retire the art preview before checking permanent routing')
        components = actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            identities = [str(tag) for tag in source.component_tags if str(tag) in expected]
            if not identities:
                continue
            name = expected[identities[0]]
            pieces = [piece for piece in components if piece.get_attach_parent() == source and
                      'CragstoneAuthored' in [str(tag) for tag in piece.component_tags]]
            if len(pieces) != 1 or source.is_visible():
                raise RuntimeError('Incomplete saved Sanctuary replacement: ' + name)
            piece = pieces[0]
            mesh = piece.static_mesh
            if not mesh or mesh.get_path_name().split('.')[0] != ROOT + 'SM_' + name:
                raise RuntimeError('Wrong or transient Sanctuary mesh: ' + name)
            if not piece.is_visible() or not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Sanctuary local frame differs: ' + name)
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Sanctuary distance LOD is forced: ' + name)
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored Sanctuary visual has taken over pawn collision')
            if source.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Native Sanctuary source lost its collision')
            finish = piece.get_material(0)
            if not isinstance(finish, unreal.MaterialInstanceDynamic):
                raise RuntimeError('Missing live exterior weather wrapper: ' + name)
            if mesh.get_num_lods() != 4 or any(mesh.get_num_sections(i) != 1 for i in range(4)):
                raise RuntimeError('Incomplete saved Sanctuary LODs: ' + name)
            counts[name] += 1
    if set(counts) != set(IDENTITIES):
        raise RuntimeError('Stream a site containing all three Sanctuary ruin pieces: ' + str(counts))
    print('SANCTUARY_RUIN_LIVE_PASS', dict(counts), 'saved meshes; automatic LODs; native collision; no audition')
    return dict(counts)


if __name__ == '__main__':
    live()
