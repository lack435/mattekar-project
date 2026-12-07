"""Verify saved level/sloping bridge routes in fresh PIE; optional: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_floating_bridges import ROOT, IDENTITIES


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE with both bridge variants streamed')
    counts = dict.fromkeys(IDENTITIES, 0)
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Retire the art preview before checking permanent routing')
        components = actor.get_components_by_class(unreal.MeshComponent)
        for source in components:
            pieces = [p for p in components if p.get_attach_parent() == source and p.component_has_tag('CragstoneAuthored')]
            if source.component_has_tag('AcSource_0x01002A03') and any(
                    p.static_mesh.get_path_name().startswith(ROOT) for p in pieces):
                raise RuntimeError('Independent end post incorrectly joined the bridge family')
            name = next((name for name, identity in IDENTITIES.items()
                         if source.component_has_tag('AcSource_0x'+identity)), None)
            if not name:
                continue
            if len(pieces) != 1 or pieces[0].static_mesh.get_path_name().split('.')[0] != ROOT+'SM_'+name:
                raise RuntimeError('Incorrect saved bridge variant: '+name)
            piece = pieces[0]
            if source.is_visible() != classic or piece.is_visible() == classic:
                raise RuntimeError('Incorrect bridge presentation visibility: '+name)
            if source.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Native bridge lost its collision: '+name)
            if not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Bridge frame differs: '+name)
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Bridge distance LOD is forced: '+name)
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Bridge presentation took pawn collision: '+name)
            if not isinstance(piece.get_material(0), unreal.MaterialInstanceDynamic):
                raise RuntimeError('Missing bridge weather wrapper: '+name)
            mesh = piece.static_mesh
            if mesh.get_num_lods() != 4 or any(mesh.get_num_sections(i) != 1 for i in range(4)):
                raise RuntimeError('Incomplete saved bridge LODs: '+name)
            counts[name] += 1
    if not all(counts.values()):
        raise RuntimeError('Stream both level and sloping bridges: '+str(counts))
    print('FLOATING_BRIDGES_LIVE_PASS', counts, 'Classic' if classic else 'Remastered',
          'automatic LODs; native collision; independent posts; no audition')
    return counts


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
