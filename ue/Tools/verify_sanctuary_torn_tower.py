"""Verify the saved torn tower, without a transient audition. Optional: classic."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import payload

ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/TornTower/'


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE before checking the saved torn tower')
    expected = {}
    for name,part in payload('TornTower').items():
        expected.setdefault(part['identity'],set()).add('SM_'+name)
    owners = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview remains active')
        for piece in actor.get_components_by_class(unreal.StaticMeshComponent):
            if piece.component_has_tag('SanctuaryTornTowerAuthored'):
                owners.setdefault(piece.get_attach_parent(),[]).append(piece)
    identities = set()
    for source,pieces in owners.items():
        identity = next((key for key in expected if source.component_has_tag('AcSource_0x'+key)),None)
        if identity is None or {piece.static_mesh.get_name() for piece in pieces}!=expected[identity]:
            raise RuntimeError('Incorrect saved owner bundle')
        identities.add(identity)
        if source.is_visible()!=classic or not source.component_has_tag('CragstoneAuthoredBound'):
            raise RuntimeError('Incorrect native visibility or route claim')
        if source.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION:
            raise RuntimeError('Native source lost its collision')
        for piece in pieces:
            mesh = piece.static_mesh
            if not mesh.get_path_name().startswith(ROOT) or piece.is_visible()==classic:
                raise RuntimeError('Incorrect saved mesh or visibility')
            if not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('A saved part moved out of its native frame')
            if piece.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Automatic authored LODs are overridden')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored geometry has taken over pawn collision')
            if mesh.get_num_lods()!=4 or any(mesh.get_num_sections(level)!=1 for level in range(4)):
                raise RuntimeError('Saved mesh is missing its authored levels or finish')
            density = mesh.get_editor_property('static_materials')[0].get_editor_property('uv_channel_data')
            repeat = 280 if mesh.get_name().endswith('_fracture') else 83
            if abs(density.get_editor_property('local_uv_densities')[0]-repeat)>.01:
                raise RuntimeError('Saved projection has incorrect texture streaming density')
            wanted = unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
            if mesh.get_editor_property('lod_for_collision')!=wanted:
                raise RuntimeError('Incorrect camera collision LOD')
    if identities!=set(expected):
        raise RuntimeError('All six tower owners must be streamed: '+str(identities))
    print('TORN_TOWER_LIVE_PASS','Classic' if classic else 'Remastered',len(owners),
          'native owners;',sum(len(parts) for parts in owners.values()),
          'saved meshes; automatic LODs; native collision; no audition')
    return owners


if __name__=='__main__':
    live('classic' in sys.argv[1:])
