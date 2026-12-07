"""Check the permanent A953 assembly in fresh PIE. Optional: classic."""
from collections import Counter
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import payload

ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AscendingTowers/'


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE at A953 before checking the saved assembly')
    expected = {}
    for name,part in payload('AscendingTowers').items():
        expected.setdefault(part['identity'],set()).add('SM_'+name)
    owners = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview remains active')
        for piece in actor.get_components_by_class(unreal.StaticMeshComponent):
            if piece.component_has_tag('SanctuaryAscendingTowersAuthored'):
                owners.setdefault(piece.get_attach_parent(),[]).append(piece)
    identities = Counter()
    for source,pieces in owners.items():
        names = {piece.static_mesh.get_name() for piece in pieces}
        identity = next((key for key,values in expected.items() if names==values),None)
        if identity is None:
            raise RuntimeError('Incomplete saved owner bundle: '+str(names))
        identities[identity] += 1
        if source.is_visible()!=classic or not source.component_has_tag('CragstoneAuthoredBound'):
            raise RuntimeError('Incorrect native visibility or route claim')
        if source.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
            raise RuntimeError('Native source collision changed')
        for piece in pieces:
            mesh = piece.static_mesh
            if not mesh.get_path_name().startswith(ROOT) or piece.is_visible()==classic:
                raise RuntimeError('Incorrect saved mesh or visibility')
            if not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Saved part moved out of its native frame')
            if piece.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Automatic authored LODs are overridden')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored geometry has taken over gameplay collision')
            if mesh.get_num_lods()!=4 or any(mesh.get_num_sections(level)!=1 for level in range(4)):
                raise RuntimeError('Missing authored levels or saved finish')
            finish = mesh.get_material(0)
            if not finish or finish.get_path_name().split('.')[0]!='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Lighthouse/M_Stone':
                raise RuntimeError('Saved part has a transient or incorrect finish')
            if not piece.get_material(0):
                raise RuntimeError('Live surface tier or weather binding is missing')
            density = mesh.get_editor_property('static_materials')[0].get_editor_property('uv_channel_data')
            if abs(density.get_editor_property('local_uv_densities')[0]-83)>.01:
                raise RuntimeError('Incorrect projection streaming density')
            if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
                raise RuntimeError('Incorrect camera collision LOD')
    if identities!=Counter({'01002D37':1,'01002D38':2,'01002D39':2,'02000EA7':4,'05570000':1}):
        raise RuntimeError('All ten A953 owners must be streamed: '+str(identities))
    print('ASCENDING_TOWERS_LIVE_PASS','Classic' if classic else 'Remastered',len(owners),
          'native owners;',sum(len(parts) for parts in owners.values()),
          'saved pieces; automatic LODs; native collision; no audition')
    return owners


if __name__=='__main__':
    live('classic' in sys.argv[1:])
