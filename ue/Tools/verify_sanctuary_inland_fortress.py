"""Check the permanent inland fortress in fresh PIE at 3A11. Optional: classic."""
from collections import Counter
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import ROOT, payload

FAMILY = ROOT+'InlandFortress/'
EXTERIORS = {'010041E6': 4, '010041F5': 1, '01004190': 4, '010041F2': 1, '020014FB': 4}


def master(finish):
    while isinstance(finish, unreal.MaterialInstance):
        finish = finish.get_editor_property('parent')
    return finish.get_path_name().split('.')[0] if finish else None


def live(classic=False):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE at 3A11')
    parts = payload('InlandFortress')
    expected = {}
    for name, part in parts.items():
        expected.setdefault(part['identity'], set()).add('SM_'+name)
    components = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview remains active')
        components.extend(c for c in actor.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh)
    anchor = [c for c in components if c.component_has_tag('AcSource_0x010041F5')]
    if len(anchor) != 1:
        raise RuntimeError('Expected one inland summit')
    anchor = anchor[0]
    owners = {}
    for piece in components:
        if piece.component_has_tag('SanctuaryInlandFortressAuthored'):
            source = piece.get_attach_parent()
            if source.get_world_location().distance(anchor.get_world_location()) < 11000:
                owners.setdefault(source, []).append(piece)
    identities = Counter()
    for source, pieces in owners.items():
        names = {piece.static_mesh.get_name() for piece in pieces}
        identity = next((key for key, values in expected.items() if names == values), None)
        if identity is None:
            raise RuntimeError('Incomplete saved owner bundle: '+str(names))
        identities[identity] += 1
        replacement = identity in ('01004190', '010041F2', '020014FB')
        if source.is_visible() != (classic or not replacement) or not source.component_has_tag('CragstoneAuthoredBound'):
            raise RuntimeError('Incorrect native visibility or route claim: '+identity)
        if source.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY:
            raise RuntimeError('Native source collision changed: '+identity)
        for piece in pieces:
            mesh = piece.static_mesh
            name = mesh.get_name()[3:]
            part = parts[name]
            if not mesh.get_path_name().startswith(FAMILY) or piece.is_visible() == classic:
                raise RuntimeError('Incorrect saved mesh or rendition visibility')
            if not piece.get_world_transform().equals(source.get_world_transform()):
                raise RuntimeError('Part moved out of the native frame')
            if piece.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Automatic LODs are overridden')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Authored geometry has gameplay collision')
            if not replacement and (piece.get_editor_property('affect_distance_field_lighting') or
                                    piece.get_editor_property('affect_dynamic_indirect_lighting')):
                raise RuntimeError('Shallow dressing duplicates native GI ownership')
            counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
            if counts != [len(level['triangles'])//3 for level in [part['geometry'], *part['lods']]]:
                raise RuntimeError('Missing or changed authored levels')
            if mesh.get_material(0).get_path_name().split('.')[0] != part['material']:
                raise RuntimeError('Incorrect saved finish')
            if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
                raise RuntimeError('Incorrect camera collision LOD')
    wanted = Counter(EXTERIORS)
    wanted.update({part['identity']: 1 for part in parts.values() if part['owner'] == 'interior'})
    if identities != wanted:
        raise RuntimeError('Wait for all authored owners: '+str(identities))
    # The top and bottom room sections receive only native-slot finishes.
    rooms = [c for c in components if c.component_has_tag('CragstoneAuthoredBound')
             and not any(str(tag).startswith('AcSource_0x') for tag in c.component_tags)
             and not c.component_has_tag('SanctuaryInlandFortressAuthored')
             and c.get_world_location().distance(anchor.get_world_location()) < 1]
    if len(rooms) != 22:
        raise RuntimeError('Expected all 22 central native room sections: '+str(len(rooms)))
    if not classic:
        for room in rooms:
            if not room.is_visible() or not all(room.get_material(i) for i in range(room.get_num_materials())):
                raise RuntimeError('A retained room surface is missing')
            for index, slot in enumerate(room.static_mesh.get_editor_property('static_materials')):
                surface = str(slot.material_slot_name).split('0x')[-1]
                if surface == '080000DF':
                    continue
                expected_finish = (ROOT+'SteppedFortress/M_Interior3' if surface == '08000232' else
                                   ROOT+'SteppedFortress/M_Interior0' if surface in ('08000230','080006FB','08000427')
                                   else FAMILY+'M_RoomPaving')
                if master(room.get_material(index)) != expected_finish:
                    raise RuntimeError('Incorrect native room finish: '+surface)
    print('INLAND_FORTRESS_LIVE_PASS', 'Classic' if classic else 'Remastered',
          len(owners)+2, 'native owners;', sum(len(values) for values in owners.values()),
          'saved pieces; four automatic LODs; native collision; no preview')
    return owners


if __name__ == '__main__':
    live('classic' in sys.argv[1:])
