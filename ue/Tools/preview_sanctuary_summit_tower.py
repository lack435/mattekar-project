"""Placement-scoped reversible Sanctuary summit-tower geometry audition."""
import json
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import TAG, valid, world, xyz
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import TowerSession, batches

STATE = '_sanctuary_summit_tower_sessions'
PREPARED = '_sanctuary_summit_tower_meshes'
ROOMS = {'05EA0000': ((-300, -300, 6600), (300, 300, 7020)),
         '05EA0001': ((-90, -400, 6600), (95, -300, 6850))}


class RoomSession(TowerSession):
    """The tiny threshold can be culled; its lining rides the chamber preview.

    Hide the prior generic floor dressing and the threshold shell when present.
    Their collision, materials and owning presentation remain untouched.
    """
    def __init__(self, config, meshes):
        self.covered = []
        self.last_extra_scan = 0
        super().__init__(config, meshes)

    def clear_bindings(self):
        for component, previous in self.covered:
            if valid(component):
                component.set_hidden_in_game(previous, False)
        self.covered = []
        super().clear_bindings()

    def advance(self):
        super().advance()
        if not self.pairs:
            return
        source = self.pairs[0]['source']
        if time.monotonic()-self.last_extra_scan > .5:
            self.last_extra_scan = time.monotonic()
            for actor in unreal.GameplayStatics.get_all_actors_of_class(self.active_world, unreal.Actor):
                if TAG in [str(t) for t in actor.tags]:
                    continue
                for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                    if component == source or not component.static_mesh:
                        continue
                    if component.get_world_location().distance(source.get_world_location()) > 1:
                        continue
                    bounds = [xyz(v) for v in component.get_local_bounds()]
                    threshold = all(abs(a-b) < .5 for row, expected in zip(bounds, ROOMS['05EA0001'])
                                    for a, b in zip(row, expected))
                    dressing = component.component_has_tag('MattekarSanctuaryDungeon')
                    if (threshold or dressing) and all(component != old for old, _ in self.covered):
                        self.covered.append((component, component.get_editor_property('hidden_in_game')))
        for component, previous in self.covered:
            if valid(component):
                component.set_hidden_in_game(previous if self.baseline else True, False)


def prepare(path, level=0):
    if world():
        raise RuntimeError('Stop PIE before preparing the summit tower')
    document = json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema'] != 'mattekar.sanctuary-summit-tower.study.v1':
        raise ValueError('Expected an authored summit-tower study')
    result = {}
    for part in document['levels'][level].values():
        material = unreal.load_asset(part['material'])
        if not material:
            raise RuntimeError('Missing accepted lighthouse finish: ' + part['material'])
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError('; '.join(errors))
        result.setdefault(part['owner'], []).extend(create_mesh(chunk, material, '') for chunk in batches(part['geometry']))
    setattr(unreal, PREPARED, result)
    print('SUMMIT_TOWER_PREPARED', {owner: len(meshes) for owner, meshes in result.items()})


def restore():
    for session in getattr(unreal, STATE, []):
        session.restore()
    setattr(unreal, STATE, [])


def apply():
    current = world()
    prepared = getattr(unreal, PREPARED, {})
    if not current or set(prepared) != {'01003700', *ROOMS}:
        raise RuntimeError('Prepare all three owners, then start PIE at the tower')
    restore()
    components = [c for a in unreal.GameplayStatics.get_all_actors_of_class(current, unreal.Actor)
                  if TAG not in [str(t) for t in a.tags]
                  for c in a.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh]
    anchors = [c for c in components if c.component_has_tag('AcSource_0x01003700')]
    if len(anchors) != 1:
        raise RuntimeError('Expected one streamed summit tower')
    anchor = anchors[0]
    position = anchor.get_world_location()
    targets = {'01003700': anchor}
    for component in components:
        if component == anchor or component.get_world_location().distance(position) > 1:
            continue
        if any(str(t).startswith('AcSource_0x') for t in component.component_tags):
            continue
        bounds = [xyz(v) for v in component.get_local_bounds()]
        for identity, wanted in ROOMS.items():
            if all(abs(a-b) < .5 for row, expected in zip(bounds, wanted) for a, b in zip(row, expected)):
                if identity in targets:
                    raise RuntimeError('Ambiguous summit room ' + identity)
                targets[identity] = component
    if '05EA0000' not in targets:
        raise RuntimeError('Expected the summit chamber to be streamed')
    targets.pop('05EA0001', None)
    sessions = []
    setattr(unreal, STATE, sessions)
    try:
        for identity, component in targets.items():
            meshes = prepared[identity] + (prepared['05EA0001'] if identity == '05EA0000' else [])
            if not meshes or not all(valid(mesh) for mesh in meshes):
                raise RuntimeError('Prepared tower geometry expired')
            kind = RoomSession if identity == '05EA0000' else TowerSession
            session = kind(dict(component=component.get_path_name(), mesh=meshes[0]), meshes)
            session.semantic_identity = identity
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('SUMMIT_TOWER_APPLIED', len(sessions), 'owners')


def status():
    sessions = getattr(unreal, STATE, [])
    return dict(owners=len(sessions), ready=sum(s.status()['ready_for_capture'] for s in sessions),
                states={s.semantic_identity: s.status() for s in sessions})


def baseline(enabled=True):
    for session in getattr(unreal, STATE, []):
        session.baseline = enabled
        session.settle_frames = 0
        if session.tick_handle is not None:
            session.state = 'settling'


def camera(kind=None):
    sessions = getattr(unreal, STATE, [])
    if not sessions:
        raise RuntimeError('Apply the summit-tower preview first')
    if kind is None:
        sessions[0].release_camera()
        return
    source = sessions[0].pairs[0]['source']
    eye, target, fov = {
        'overview': ((-11000, 3000, 4500), (0, 0, 3500), 80),
        'ramp': ((-1600, 1800, 1900), (-650, 700, 1650), 75),
        'entry': ((0, -1050, 6800), (0, -320, 6750), 75),
        'inside': ((0, -210, 6760), (0, 260, 6780), 95),
        'deck': ((550, 700, 7700), (0, 0, 7100), 75),
    }[kind]
    frame = source.get_world_transform()
    location = unreal.MathLibrary.transform_location(frame, unreal.Vector(*eye))
    aim = unreal.MathLibrary.transform_location(frame, unreal.Vector(*target))
    rotation = unreal.MathLibrary.find_look_at_rotation(location, aim)
    origin = unreal.GameplayStatics.get_world_origin_location(world())
    sessions[0].lock_camera(dict(position_cm=[a+b for a, b in zip(xyz(location), xyz(origin))],
                                rotation=[rotation.pitch, rotation.yaw, rotation.roll], fov=fov))


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if action == 'prepare':
        prepare(sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 0)
    elif action == 'apply':
        apply()
    elif action == 'restore':
        restore()
    elif action in ('baseline', 'replacement'):
        baseline(action == 'baseline')
    elif action == 'view':
        camera(sys.argv[2])
    elif action == 'release':
        camera()
    print('SUMMIT_TOWER_STATUS', status())
