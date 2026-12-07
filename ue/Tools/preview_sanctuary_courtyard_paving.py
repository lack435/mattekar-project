"""Bounded paving audition for native Sanctuary courtyard slabs at 1444.

Reuses the accepted cut-stone kit and saved materials, with no saved binding.
Prepare authored geometry outside PIE, then apply; restore removes the preview.
"""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG, valid, world, xyz
from import_trader_shack import create_mesh
from preview_sanctuary_stepped_fortress import DetailSession
from preview_sanctuary_watchtower import batches

STATE = '_sanctuary_courtyard_paving_sessions'
PREPARED = '_sanctuary_courtyard_paving_meshes'
PAVING = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_2'


def prepare(path, lod=0):
    if world():
        raise RuntimeError('Stop PIE before preparing the authored paving')
    document = json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema'] != 'mattekar.sanctuary-courtyard-paving.study.v1' or document['identity'] != '010011C6':
        raise ValueError('Expected the authored Sanctuary courtyard paving')
    finish = unreal.load_asset(document['material'])
    if not finish:
        raise RuntimeError('Missing accepted cut-stone paving finish')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    meshes = [create_mesh(chunk,finish,'') for chunk in batches(document['levels'][lod])]
    setattr(unreal,PREPARED,meshes)
    print('COURTYARD_PAVING_PREPARED',len(meshes),'batches',sum(mesh.get_num_triangles(0) for mesh in meshes),'triangles')


def restore():
    for session in getattr(unreal, STATE, []):
        session.restore()
    setattr(unreal, STATE, [])


def apply():
    current = world()
    if not current:
        raise RuntimeError('Start PIE at the 1444 courtyard platforms')
    meshes = getattr(unreal,PREPARED,[])
    if not meshes or not all(valid(mesh) for mesh in meshes):
        raise RuntimeError('Prepare the authored paving outside PIE first')
    finish = unreal.load_asset(PAVING)
    if not finish:
        raise RuntimeError('Missing accepted Sanctuary paving')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    restore()
    origin = xyz(unreal.GameplayStatics.get_world_origin_location(current))
    sources = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            continue
        for source in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not source.static_mesh or not source.component_has_tag('AcSource_0x010011C6'):
                continue
            point = [a+b for a, b in zip(xyz(source.get_world_location()), origin)]
            if int(point[0]//19200) != 0x14 or int(-point[1]//19200) != 0x44:
                continue
            if source.get_num_materials() != 1 or source.component_has_tag('CragstoneAuthoredBound'):
                raise RuntimeError('Unexpected courtyard source or permanent owner')
            sources.append(source)
    if len(sources) != 2:
        raise RuntimeError('Wait for both 1444 courtyard slabs: '+str(len(sources)))
    sessions = []
    setattr(unreal, STATE, sessions)
    try:
        for source in sources:
            session = DetailSession(dict(component=source.get_path_name(), materials={0: PAVING}, lod=0),meshes)
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('COURTYARD_PAVING_APPLIED', len(sessions), PAVING)


def baseline(enabled=True):
    for session in getattr(unreal, STATE, []):
        session.baseline = enabled
        session.settle_frames = 0
        if session.tick_handle is not None:
            session.state = 'settling'


def status():
    sessions = getattr(unreal, STATE, [])
    return dict(owners=len(sessions), ready=sum(s.status()['ready_for_capture'] for s in sessions),
                detail_batches=sum(len(session.details) for session in sessions),
                errors=[s.status() for s in sessions if s.error or s.state.startswith('suspended')])


def camera(release=False):
    sessions = getattr(unreal, STATE, [])
    if release:
        for session in sessions:
            session.release_camera()
        return
    if len(sessions) != 2 or status()['ready'] != 2:
        raise RuntimeError('Wait for both paving owners before framing the overview')
    centres = [s.pairs[0]['source'].get_world_location() for s in sessions]
    centre = (centres[0]+centres[1])*.5
    eye = centre+unreal.Vector(2600, -2800, 2000)
    rotation = unreal.MathLibrary.find_look_at_rotation(eye, centre)
    origin = xyz(unreal.GameplayStatics.get_world_origin_location(world()))
    sessions[0].lock_camera(dict(position_cm=[a+b for a, b in zip(xyz(eye), origin)],
                                 rotation=[rotation.pitch, rotation.yaw, rotation.roll], fov=70))


def audit():
    sessions = getattr(unreal, STATE, [])
    if len(sessions) != 2 or status()['ready'] != 2:
        raise RuntimeError('Wait for both paving owners before auditing')
    pairs = [pair for session in sessions for pair in session.pairs]
    for pair in pairs:
        source = pair['source']
        if source.static_mesh != pair['mesh'] or source.get_collision_enabled() != pair['collision']:
            raise RuntimeError('Native mesh or collision changed')
        if any(source.get_material(i) != finish for i, finish in enumerate(pair['materials'])):
            raise RuntimeError('Native material mutated')
        if not source.get_world_transform().equals(pair['placements'][0]):
            raise RuntimeError('Native placement moved')
        for clone, selected in pair['clones']:
            if clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Paving preview acquired collision')
    restore()
    for pair in pairs:
        source = pair['source']
        if source.is_visible() != pair['visible'] or source.get_editor_property('hidden_in_game') != pair['hidden']:
            raise RuntimeError('Native visibility failed to restore')
    print('COURTYARD_PAVING_AUDIT_PASS', len(pairs), 'native meshes, transforms, materials, collision and restoration')


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if action == 'prepare':
        prepare(sys.argv[2])
    elif action in ('baseline', 'replacement'):
        baseline(action == 'baseline')
    elif action in ('camera', 'release'):
        camera(action == 'release')
    else:
        {'apply': apply, 'restore': restore, 'audit': audit, 'status': lambda: None}[action]()
    print('COURTYARD_PAVING_STATUS', status())
