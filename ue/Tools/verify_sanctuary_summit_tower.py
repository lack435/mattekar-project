"""Verify saved-only tower presentation in PIE; optional argument: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG

ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SummitTower/'


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE before verifying the saved tower')
    owners = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview is still active')
        for piece in actor.get_components_by_class(unreal.StaticMeshComponent):
            if piece.component_has_tag('SanctuarySummitTowerAuthored'):
                owners.setdefault(piece.get_attach_parent(), []).append(piece)
    exterior_count = 0
    for source, pieces in owners.items():
        names = {piece.static_mesh.get_name() for piece in pieces}
        exterior = source.component_has_tag('AcSource_0x01003700')
        if exterior:
            if names != {'SM_walls', 'SM_fins', 'SM_paving'}:
                raise RuntimeError('Incomplete saved exterior bundle')
            exterior_count += 1
        elif names not in ({'SM_chamber'}, {'SM_threshold'}):
            raise RuntimeError('Unexpected summit room bundle: '+str(names))
        if source.is_visible() != classic or not source.component_has_tag('CragstoneAuthoredBound'):
            raise RuntimeError('Incorrect native visibility or route claim')
        if source.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION:
            raise RuntimeError('Native source lost its collision')
        for piece in pieces:
            mesh = piece.static_mesh
            if not mesh.get_path_name().startswith(ROOT):
                raise RuntimeError('A tower mesh is not a saved asset')
            if piece.is_visible() == classic or not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Incorrect saved visibility or owner-local frame')
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Automatic tower LODs are overridden')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored geometry has taken over pawn collision')
            if mesh.get_num_lods() != 4 or any(mesh.get_num_sections(level) != 1 for level in range(4)):
                raise RuntimeError('Saved mesh is missing its authored levels or finish')
            if mesh.get_editor_property('lod_for_collision') != 3:
                raise RuntimeError('Tower camera body uses a dense detail level')
    if not exterior_count:
        raise RuntimeError('No saved summit-tower exterior is streamed')
    print('SUMMIT_TOWER_LIVE_PASS', 'Classic' if classic else 'Remastered',
          len(owners), 'native owners;', sum(len(parts) for parts in owners.values()),
          'saved meshes; automatic LODs; native collision; no audition')
    return owners


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
