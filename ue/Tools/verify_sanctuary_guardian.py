"""Check permanent guardian routing in fresh PIE; optional argument: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_guardian import ROOT


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent guardian routing')
    count = 0
    setups = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags] or actor.actor_has_tag('GuardianInspectionNative'):
            raise RuntimeError('Retire the inspection display before checking permanent routing')
        components = actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            setup = next((identity for identity in ('02000397', '02000398')
                          if source.component_has_tag('AcSource_0x'+identity)), None)
            if setup is None:
                continue
            pieces = [piece for piece in components if piece.get_attach_parent() == source and
                      piece.component_has_tag('CragstoneAuthored')]
            if len(pieces) != 1 or pieces[0].static_mesh.get_path_name().split('.')[0] != ROOT+'SM_guardian':
                raise RuntimeError('Incomplete saved guardian bundle')
            piece = pieces[0]
            if source.is_visible() != classic or piece.is_visible() == classic:
                raise RuntimeError('Incorrect guardian presentation visibility')
            scale = .5 if setup == '02000397' else 1.
            fit = unreal.Transform(scale=unreal.Vector(scale, scale, scale))
            if not piece.get_relative_transform().equals(fit) or not piece.get_world_transform().equals(
                    unreal.MathLibrary.compose_transforms(fit, source.get_world_transform())):
                raise RuntimeError('Guardian differs from native frame')
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Guardian automatic LOD is overridden')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored guardian took over pawn collision')
            if setup == '02000398' and not isinstance(piece.get_material(0), unreal.MaterialInstanceDynamic):
                raise RuntimeError('Guardian lacks its exterior weather wrapper')
            if piece.static_mesh.get_num_lods() != 4:
                raise RuntimeError('Incomplete guardian LODs')
            count += 1
            setups[setup] = setups.get(setup, 0)+1
    if not count:
        raise RuntimeError('Stream a real Sanctuary guardian before checking its routing')
    print('GUARDIAN_LIVE_PASS', count, 'real saved placements;', 'Classic' if classic else 'Remastered',
          'automatic LODs; native frame with setup-specific visual scale; no audition', setups)
    return count


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
