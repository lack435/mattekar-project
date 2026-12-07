"""Check permanent lighthouse routing in fresh PIE; optional argument: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_lighthouse import ROOT, BASE


def live(classic=False, floating=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent lighthouse routing')
    count = 0
    identity = 'AcSource_0x01002A06' if floating else 'AcSource_0x010011F3'
    root = BASE+'FloatingLighthouse/' if floating else ROOT
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Retire the art preview before checking permanent routing')
        components = actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            if not source.component_has_tag(identity):
                continue
            pieces = [piece for piece in components if piece.get_attach_parent() == source and
                      piece.component_has_tag('CragstoneAuthored')]
            paths = {piece.static_mesh.get_path_name().split('.')[0] for piece in pieces if piece.static_mesh}
            if paths != {root + 'SM_walls', root + 'SM_details'} or len(pieces) != 2:
                raise RuntimeError('Incomplete saved lighthouse bundle')
            if source.is_visible() != classic:
                raise RuntimeError('Incorrect native lighthouse visibility')
            if source.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Native lighthouse lost its collision')
            for piece in pieces:
                if piece.is_visible() == classic or not piece.get_world_transform().equals(source.get_world_transform()):
                    raise RuntimeError('Lighthouse visibility or local frame differs')
                if piece.get_editor_property('forced_lod_model') != 0:
                    raise RuntimeError('Lighthouse distance LOD is forced')
                if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                    raise RuntimeError('Authored lighthouse has taken over pawn collision')
                if not isinstance(piece.get_material(0), unreal.MaterialInstanceDynamic):
                    raise RuntimeError('Missing live exterior weather wrapper')
                mesh = piece.static_mesh
                if mesh.get_num_lods() != 4 or any(mesh.get_num_sections(i) != 1 for i in range(4)):
                    raise RuntimeError('Incomplete saved lighthouse LODs')
            count += 1
    if not count:
        raise RuntimeError('Stream a Sanctuary lighthouse before checking its routing')
    print('LIGHTHOUSE_LIVE_PASS', count, 'saved towers;', 'Classic' if classic else 'Remastered',
          'automatic LODs; native collision; no audition')
    return count


if __name__ == '__main__':
    live('classic' in sys.argv[1:], 'floating' in sys.argv[1:])
