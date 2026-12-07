"""Check saved-only low shrine rooms in a real streamed placement."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_sanctuary_low_interior import ROOT, SPECS

BOUNDS = {'upper': (-367.551,-375.819,40,366.369,358.127,435.775),
          'stairs': (-110,-530,-480,90,146,20),
          'reveal': (-140,293.15,40,120,380,340)}


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE at a low Sanctuary shrine')
    found = set()
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Retire art auditions before checking saved rooms')
        for source in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not source.static_mesh:
                continue
            low,high = source.get_local_bounds()
            name = next((name for name,bounds in BOUNDS.items()
                         if all(abs(a-b)<.1 for a,b in zip((*low.to_tuple(),*high.to_tuple()),bounds))),None)
            if not name:
                continue
            if not source.component_has_tag('CragstoneAuthoredBound') or not source.is_visible():
                raise RuntimeError('Missing saved route or source light ownership: '+name)
            materials = [source.get_material(i).get_path_name() for i in range(source.get_num_materials())]
            masked = any('M_NativeHidden' in path for path in materials)
            if name != 'reveal' and masked == classic:
                raise RuntimeError('Incorrect native surface mask: '+name+' '+str(materials))
            if name == 'reveal':
                for slot in range(source.get_num_materials()):
                    material = source.get_material(slot)
                    while isinstance(material,unreal.MaterialInstance):
                        material = material.get_editor_property('parent')
                    authored = material and material.get_path_name().startswith(
                        '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_2.')
                    if authored == classic:
                        raise RuntimeError('Incorrect reveal material: '+str(materials))
            pieces = [part for part in actor.get_components_by_class(unreal.StaticMeshComponent)
                      if part.get_attach_parent()==source and part.component_has_tag('CragstoneAuthored')]
            if len(pieces) != (0 if name=='reveal' else 1):
                raise RuntimeError('Incorrect saved part count: '+name)
            for part in pieces:
                mesh = part.static_mesh
                if mesh.get_path_name().split('.')[0] != ROOT+'SM_'+name or (
                        [mesh.get_num_triangles(i) for i in range(4)] != SPECS[name][1]):
                    raise RuntimeError('Incorrect saved mesh or LODs: '+name)
                if part.is_visible()==classic or part.get_editor_property('forced_lod_model')!=0 or (
                        not part.get_world_transform().equals(source.get_world_transform())):
                    raise RuntimeError('Incorrect visibility, LOD or frame: '+name)
                if part.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                    raise RuntimeError('Authored room took gameplay collision: '+name)
            if source.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
                raise RuntimeError('Native query collision changed: '+name)
            found.add(name)
    if found != set(BOUNDS):
        raise RuntimeError('Stream all three fitted/reveal cells: '+str(found))
    print('LOW_SHRINE_INTERIOR_LIVE_PASS','Classic' if classic else 'Remastered',sorted(found),
          'saved-only; automatic LODs; native collision; source visibility retained')


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
