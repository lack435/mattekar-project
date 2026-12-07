"""Reversible architectural study for the remaining 3A11 Sanctuary modules."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG, valid, world, xyz
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import batches
from preview_sanctuary_stepped_fortress import DetailSession

STATE = '_sanctuary_inland_sessions'
PREPARED = '_sanctuary_inland_meshes'
ROOM_FINISHES = '_sanctuary_inland_room_finishes'
ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/'
EXPECTED = {'010041E6': 4, '010041F5': 1, '01004190': 4, '010041F2': 1, '020014FB': 4}


def prepare(path, lod=0):
    if world():
        raise RuntimeError('Stop PIE before preparing the inland fortress study')
    document = json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema'] != 'mattekar.sanctuary-inland-fortress.study.v1':
        raise ValueError('Expected an authored inland fortress study')
    finishes = {}
    for family, label in (('pillar', 'PillarStone'), ('canopy', 'CanopyStone')):
        if not document.get(family+'_shader'):
            continue
        from import_sanctuary_tapered_pillars import make_finish
        shader_path = Path(unreal.Paths.project_saved_dir()).resolve()/'ArtPreview'/('inland-'+family+'-stone.hlsl')
        shader_path.parent.mkdir(parents=True, exist_ok=True)
        shader_path.write_text(document[family+'_shader'], encoding='ascii')
        stone = None
        if document.get(family+'_texture'):
            stone = unreal.RenderingLibrary.import_file_as_texture2d(None, document[family+'_texture'])
            if not stone:
                raise RuntimeError('Cannot load authored inland '+family+' mineral plate')
        finish = make_finish(shader_path, stone)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError('; '.join(errors))
        finishes[label] = finish
    room_finishes = {}
    if document.get('shaft_shader'):
        from coastal_fortress_materials import detail_tier
        from material_graph_edit import quiet
        from material_weather_intent import exempt
        from preview_holtburg_tavern_patch import material as build_material
        shader_path = Path(unreal.Paths.project_saved_dir()).resolve()/'ArtPreview'/'inland-shaft-stone.hlsl'
        shader_path.parent.mkdir(parents=True, exist_ok=True)
        shader_path.write_text(document['shaft_shader'], encoding='ascii')
        stone = unreal.RenderingLibrary.import_file_as_texture2d(None, document['shaft_texture'])
        if not stone:
            raise RuntimeError('Cannot load authored inland interior mineral plate')

        def extend(candidate):
            detail_tier(candidate)
            quiet(candidate, 'two_sided', False)

        for kind in (1, 2):
            finish = exempt(build_material({'stone': {'base': stone}}, shader_path, kind,
                                           model_space=True, extend=extend), 'interior')
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
            if errors:
                raise RuntimeError('; '.join(errors))
            if kind == 1:
                finishes['ShaftStone'] = finish
            else:
                room_finishes['SteppedFortress/M_Interior2'] = finish
    setattr(unreal, ROOM_FINISHES, room_finishes)
    prepared = {}
    for part in document['levels'][lod].values():
        material = finishes.get(part['material']) or unreal.load_asset(part['material'])
        if not material:
            raise RuntimeError('Missing shared Sanctuary finish: '+part['material'])
        owner = prepared.setdefault(part['owner'], dict(mode=part['mode'], meshes=[]))
        if owner['mode'] != part['mode']:
            raise ValueError('An authored owner mixes additive and replacement parts')
        owner['meshes'].extend(create_mesh(chunk, material, '') for chunk in batches(part['geometry']))
    setattr(unreal, PREPARED, prepared)
    print('INLAND_PREPARED', {key: sum(m.get_num_triangles(0) for m in row['meshes'])
                              for key, row in prepared.items()})


def restore():
    for session in getattr(unreal, STATE, []):
        session.restore()
    setattr(unreal, STATE, [])


def count(source):
    return source.get_instance_count() if isinstance(source, unreal.InstancedStaticMeshComponent) else 1


def in_scope(source, anchor):
    frames = [source.get_instance_transform(i, True) for i in range(count(source))] if isinstance(
        source, unreal.InstancedStaticMeshComponent) else [source.get_world_transform()]
    distances = [frame.translation.distance(anchor.get_world_location()) for frame in frames]
    if any(d <= 11000 for d in distances) and not all(d <= 11000 for d in distances):
        raise RuntimeError('Refusing an instance batch shared with another fortress')
    return bool(distances) and all(d <= 11000 for d in distances)


def exterior_materials(source):
    finishes = {'08000230': 'Hilltop/M_2', '08000232': 'Hilltop/M_2',
                '080006FB': 'SteppedFortress/M_Interior0', '080006DE': 'Coastal/M_NativeIron',
                '08000671': 'Coastal/M_Paving', '08000427': 'Coastal/M_Plaque',
                '080006C8': 'Hilltop/M_2', '080001F7': 'Coastal/M_Roof'}
    return slot_materials(source, finishes)


def slot_materials(source, finishes):
    result = {}
    for index, slot in enumerate(source.static_mesh.get_editor_property('static_materials')):
        label = str(slot.material_slot_name)
        surface = label.split('0x')[-1]
        if surface == '080000DF':
            continue
        if surface not in finishes:
            raise RuntimeError('Unexpected native slot: '+label)
        finish = finishes[surface]
        material = unreal.load_asset(ROOT+finish) if isinstance(finish, str) else finish
        if not material:
            raise RuntimeError('Missing shared finish '+str(finish))
        result[index] = material
    return result


def central_room(source, anchor):
    if source.component_has_tag('CragstoneAuthoredBound'):
        return False
    if source.get_world_location().distance(anchor.get_world_location()) > 1:
        return False
    labels = [str(slot.material_slot_name) for slot in source.static_mesh.get_editor_property('static_materials')]
    if not labels or not all(label.startswith('surface_0x') for label in labels):
        return False
    if any(str(tag).startswith('AcSource_0x') for tag in source.component_tags):
        return False
    low, high = source.get_local_bounds()
    return (-1061 <= low.x <= high.x <= 1061 and -1061 <= low.y <= high.y <= 1061
            and -7301 <= low.z <= high.z <= 1161)


def shaft_identity(source):
    low, high = source.get_local_bounds()
    if low.x > 959:
        side, centre = 0, -(low.y+high.y)*.5
    elif high.y < -959:
        side, centre = 1, -(low.x+high.x)*.5
    elif high.x < -959:
        side, centre = 2, (low.y+high.y)*.5
    elif low.y > 959:
        side, centre = 3, (low.x+high.x)*.5
    else:
        return None
    centres = (0, 400, 780, -400, -780)
    index = next((i for i, value in enumerate(centres) if abs(value-centre) < 1), None)
    if index is None:
        raise RuntimeError('Unrecognized shaft wall interval')
    return '062F%04X' % ((1, 7, 12, 17)[side]+index)


def apply():
    current = world()
    if not current:
        raise RuntimeError('Start PIE at 3A11 before applying the study')
    prepared = getattr(unreal, PREPARED, {})
    if not set(EXPECTED).issubset(prepared) or not all(valid(m) for row in prepared.values() for m in row['meshes']):
        raise RuntimeError('Prepare the authored architectural parts before PIE')
    restore()
    components = [c for actor in unreal.GameplayStatics.get_all_actors_of_class(current, unreal.Actor)
                  if TAG not in [str(tag) for tag in actor.tags]
                  for c in actor.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh]
    anchors = [c for c in components if c.component_has_tag('AcSource_0x010041F5')]
    if len(anchors) != 1:
        raise RuntimeError('Expected one nearby inland Sanctuary summit')
    anchor = anchors[0]
    found = [(identity, c) for c in components for identity in EXPECTED
             if c.component_has_tag('AcSource_0x'+identity) and in_scope(c, anchor)]
    totals = {identity: sum(count(c) for key, c in found if key == identity) for identity in EXPECTED}
    if totals != EXPECTED:
        raise RuntimeError('Wait for the complete architectural scope: '+str(totals))
    rooms = [c for c in components if central_room(c, anchor)]
    if len(rooms) != 22:
        raise RuntimeError('Wait for all 22 native central room sections: '+str(len(rooms)))
    sessions = []
    setattr(unreal, STATE, sessions)
    try:
        for identity, source in found:
            part = prepared[identity]
            meshes = part['meshes']
            config = dict(component=source.get_path_name())
            if part['mode'] == 'replace':
                config['mesh'] = meshes[0]
                details = meshes[1:]
            else:
                config['materials'] = exterior_materials(source)
                details = meshes
            session = DetailSession(config, details)
            session.semantic_identity = identity
            sessions.append(session)
            session.resume()
        finishes = {'08000230': 'SteppedFortress/M_Interior0', '080006FB': 'SteppedFortress/M_Interior0',
                    '08000232': 'SteppedFortress/M_Interior3', '080006FE': 'SteppedFortress/M_Interior2',
                    '080001F7': 'SteppedFortress/M_Interior2', '08000671': 'SteppedFortress/M_Interior2',
                    '080004DA': 'SteppedFortress/M_Interior2', '08000427': 'SteppedFortress/M_Interior0'}
        room_finishes = getattr(unreal, ROOM_FINISHES, {})
        finishes = {surface: room_finishes.get(finish, finish) for surface, finish in finishes.items()}
        for source in rooms:
            identity = shaft_identity(source)
            if identity and identity not in prepared:
                raise RuntimeError('Missing authored shaft wall '+identity)
            details = prepared[identity]['meshes'] if identity else []
            session = DetailSession(dict(component=source.get_path_name(), materials=slot_materials(source, finishes)), details)
            session.semantic_identity = identity or '062F'
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('INLAND_APPLIED', totals, 'central room sections', len(rooms))


def status():
    sessions = getattr(unreal, STATE, [])
    return dict(owners=len(sessions), ready=sum(s.status()['ready_for_capture'] for s in sessions),
                errors=[(s.semantic_identity, s.status()) for s in sessions if s.error or s.state.startswith('suspended')])


def baseline(enabled=True):
    for session in getattr(unreal, STATE, []):
        session.baseline = enabled
        session.settle_frames = 0
        if session.tick_handle is not None:
            session.state = 'settling'


def audit():
    sessions = getattr(unreal, STATE, [])
    if len(sessions) != 36 or not all(s.status()['ready_for_capture'] for s in sessions):
        raise RuntimeError('Wait for all 36 native owners before auditing')
    pairs = [pair for s in sessions for pair in s.pairs]
    for pair in pairs:
        source = pair['source']
        if source.static_mesh != pair['mesh'] or source.get_collision_enabled() != pair['collision']:
            raise RuntimeError('A native mesh or its collision changed')
        if any(source.get_material(i) != m for i, m in enumerate(pair['materials'])):
            raise RuntimeError('A native finish was mutated')
        if not source.get_world_transform().equals(pair['placements'][0]):
            raise RuntimeError('A native source transform moved')
        if any(clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
               for clone, selected in pair['clones']):
            raise RuntimeError('An authored preview acquired collision')
    restore()
    for pair in pairs:
        source = pair['source']
        if source.is_visible() != pair['visible'] or source.get_collision_enabled() != pair['collision']:
            raise RuntimeError('Native visibility or collision failed to restore')
    print('INLAND_AUDIT_PASS', len(pairs), 'native meshes, transforms, materials, collision and restoration')


def camera(kind=None):
    sessions = getattr(unreal, STATE, [])
    if not sessions:
        raise RuntimeError('Apply the inland study first')
    if kind is None:
        sessions[0].release_camera()
        return
    identity = {'outer_ramp': '010041E6', 'canopy': '010041F2'}.get(kind, '010041F5')
    source = next(s.pairs[0]['source'] for s in sessions if s.semantic_identity == identity)
    eye, target, fov = {'summit': ((1800, 1900, 2250), (0, 0, 1550), 70),
                        'shaft': ((0, 0, 780), (0, 900, 350), 85),
                        'shaft_depth': ((0, -350, 650), (500, 550, -4500), 85),
                        'overview': ((11000, 12500, 9500), (0, 0, -800), 65),
                          'outer_ramp': ((1800, 1900, 1600), (150, 0, 500), 70),
                          'canopy': ((1650, 1800, -650), (0, 0, -40), 50)}[kind]
    frame = source.get_world_transform()
    eye = unreal.MathLibrary.transform_location(frame, unreal.Vector(*eye))
    target = unreal.MathLibrary.transform_location(frame, unreal.Vector(*target))
    rotation = unreal.MathLibrary.find_look_at_rotation(eye, target)
    origin = unreal.GameplayStatics.get_world_origin_location(world())
    sessions[0].lock_camera(dict(position_cm=[a+b for a,b in zip(xyz(eye), xyz(origin))],
                                 rotation=[rotation.pitch, rotation.yaw, rotation.roll], fov=fov))


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if action == 'prepare':
        prepare(sys.argv[2])
    elif action in ('baseline', 'replacement'):
        baseline(action == 'baseline')
    elif action == 'camera':
        camera(sys.argv[2])
    elif action == 'release':
        camera()
    else:
        {'apply': apply, 'restore': restore, 'audit': audit, 'status': lambda: None}[action]()
    print('INLAND_STATUS', status())
