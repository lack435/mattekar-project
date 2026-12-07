"""Placement-scoped coastal/Sanctuary study for the 0D4A stepped fortress.

Prepare authored geometry before PIE; apply in-world. Material-slot fit metadata
selects retained room shells only and never generates authored geometry.
"""
import json
from collections import Counter
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import Session, TAG, world, xyz
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import batches

STATE = '_sanctuary_stepped_fortress_sessions'
PREPARED = '_sanctuary_stepped_fortress_meshes'
FINISHES = '_sanctuary_stepped_fortress_interior_finishes'
ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/'
EXTERIORS = {'010034C6': 1, '010034CA': 4, '010034CD': 8,
             '010034D0': 4, '010034D3': 4, '010034D6': 4, '010034D9': 4}
ROOM_FAMILIES = {'010034C6': '05B4', '010034CA': '05B5', '010034CD': '05B6',
                 '010034D0': '05B7', '010034D3': '05B8', '010034D6': '05B9'}


class DetailSession(Session):
    def __init__(self, config, details):
        super().__init__(config)
        self.details = details

    def bind(self, targets):
        super().bind(targets)
        old_mesh, old_materials = self.mesh, self.materials
        try:
            self.materials = {}
            for pair, (_, placements, selected) in zip(self.pairs, targets):
                for mesh in self.details:
                    self.mesh = mesh
                    pair['clones'].append((self.clone(pair['source'], mesh, placements, selected, True), selected))
        except Exception:
            self.clear_bindings()
            raise
        finally:
            self.mesh, self.materials = old_mesh, old_materials


def prepare(path, lod=0):
    if world():
        raise RuntimeError('Stop PIE before preparing the authored study')
    document = json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema'] != 'mattekar.sanctuary-stepped-fortress.study.v1':
        raise ValueError('Expected the stepped-fortress study')
    finishes = {}
    if document.get('interior_shader'):
        from preview_holtburg_tavern_patch import material as build_material
        from material_graph_edit import quiet
        from material_weather_intent import exempt
        mineral = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
        if not mineral:
            raise RuntimeError('Missing shared Sanctuary mineral source')
        for kind in range(4):
            finish = build_material({'stone': {'base': mineral}}, Path(path), kind,
                                    model_space=True, shader_code=document['interior_shader'],
                                    extend=lambda material: quiet(material, 'two_sided', False))
            exempt(finish, 'interior')
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
            if errors:
                raise RuntimeError('; '.join(errors))
            finishes[kind] = finish
    setattr(unreal, FINISHES, finishes)
    prepared = {}
    for part in document['levels'][lod].values():
        finish = part['material']
        material = finishes.get(1) if finish == 'Interior' else unreal.load_asset(ROOT + ('Hilltop/M_1' if finish.startswith('../') else 'Coastal/' + finish))
        if not material:
            raise RuntimeError('Missing accepted kit finish: ' + finish)
        meshes = prepared.setdefault(part['owner'], [])
        meshes.extend(create_mesh(chunk, material, '') for chunk in batches(part['geometry']))
    setattr(unreal, PREPARED, prepared)
    print('STEPPED_PREPARED', {k: sum(m.get_num_triangles(0) for m in v) for k, v in prepared.items()})


def restore():
    for session in getattr(unreal, STATE, []):
        session.restore()
    setattr(unreal, STATE, [])


def material_for(surface, interior=False):
    if interior and getattr(unreal, FINISHES, {}):
        kind = 3 if surface in ('08000232', '080006C8') else 2 if surface in (
            '080001F7', '08000671', '080006FC', '080006FD', '080006FE') else 0
        return getattr(unreal, FINISHES)[kind]
    name = {'080001F7': 'M_Roof', '080006DE': 'M_NativeIron',
            '08000427': 'M_Plaque', '08000671': 'M_Paving',
            '080006C8': 'M_GalleryFloor', '080006FE': 'M_Paving',
            '080006FC': 'M_Paving', '080006FD': 'M_Paving'}.get(surface)
    # Room walking planes and ceilings use stone, including the shared 1F7 role.
    if interior and surface == '080001F7':
        name = 'M_Paving'
    return unreal.load_asset(ROOT + ('Coastal/' + name if name else 'Hilltop/M_2'))


def room_shape(component, shapes, module=None):
    bounds = [xyz(v) for v in component.get_local_bounds()]
    slots = {str(s.material_slot_name) for s in component.static_mesh.get_editor_property('static_materials')}
    for identity, fit in shapes.items():
        if module in ROOM_FAMILIES and not identity.startswith(ROOM_FAMILIES[module]):
            continue
        if slots == set(fit['slots']) and all(abs(a-b) < .5 for actual, target in zip(bounds, fit['bounds']) for a, b in zip(actual, target)):
            return identity, fit
    return None, None


def apply():
    if not world():
        raise RuntimeError('Start PIE at the stepped fortress')
    prepared = getattr(unreal, PREPARED)
    shapes = json.loads(Path(__file__).with_name('sanctuary_stepped_fortress_fit.json').read_text(encoding='ascii'))['shapes']
    restore()
    components = [c for a in unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.Actor)
                  if TAG not in [str(t) for t in a.tags]
                  for c in a.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh]
    anchors = [c for c in components if c.component_has_tag('AcSource_0x010034C6')]
    if len(anchors) != 1:
        raise RuntimeError('Expected one nearby central fortress')
    anchor = xyz(anchors[0].get_world_location())
    modules = [(xyz(c.get_world_location()), next(str(t)[11:] for t in c.component_tags
                if str(t).startswith('AcSource_0x'))) for c in components
               if any(c.component_has_tag('AcSource_0x'+identity) for identity in EXTERIORS)]
    sessions = []
    setattr(unreal, STATE, sessions)
    counts = {k: 0 for k in EXTERIORS}
    rooms = 0
    try:
        for component in components:
            point = xyz(component.get_world_location())
            if abs(point[2]-anchor[2]) > 3 or any(abs(point[i]-anchor[i]) > 7300 for i in (0, 1)):
                continue
            identity = next((str(t)[11:] for t in component.component_tags if str(t).startswith('AcSource_0x')), None)
            slots = component.static_mesh.get_editor_property('static_materials')
            if identity in EXTERIORS:
                counts[identity] += 1
                materials = {i: (unreal.load_asset(ROOT+'Coastal/M_HiddenRail')
                                 if identity == '010034D9' and str(s.material_slot_name).endswith('080006DE')
                                 else material_for(str(s.material_slot_name).split('0x')[-1])) for i, s in enumerate(slots)}
                details = prepared.get(identity, [])
            elif identity is None:
                module = next((identity for position, identity in modules
                               if all(abs(a-b) < 1 for a, b in zip(position[:2], point[:2]))), None)
                shape, fit = room_shape(component, shapes, module)
                if not shape:
                    continue
                rooms += 1
                materials = {i: material_for(fit['surfaces'][fit['slots'][str(s.material_slot_name)]], True) for i, s in enumerate(slots)}
                details = prepared.get(shape, [])
            else:
                continue
            session = DetailSession(dict(component=component.get_path_name(), materials=materials), details)
            session.semantic_identity = identity or shape
            sessions.append(session)
            session.resume()
        if counts != EXTERIORS or rooms < 47:
            raise RuntimeError('Incomplete fortress scope: ' + str((counts, rooms)))
    except Exception:
        restore()
        raise
    print('STEPPED_APPLIED', counts, 'rooms', rooms)


def baseline(enabled=True):
    for session in getattr(unreal, STATE, []):
        session.baseline = enabled
        session.settle_frames = 0
        if session.tick_handle is not None:
            session.state = 'settling'


def status():
    sessions = getattr(unreal, STATE, [])
    return dict(owners=len(sessions), ready=sum(s.status()['ready_for_capture'] for s in sessions),
                errors=[s.status() for s in sessions if s.error or s.state.startswith('suspended')],
                interior_shapes=dict(Counter(s.semantic_identity for s in sessions if s.semantic_identity.startswith('05'))),
                detail_batches=sum(len(s.details) for s in sessions))


def camera(bookmark=None):
    sessions = getattr(unreal, STATE, [])
    if not sessions:
        raise RuntimeError('Apply the study first')
    if bookmark is None:
        sessions[0].release_camera()
    else:
        sessions[0].lock_camera(bookmark)


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if action == 'prepare':
        prepare(sys.argv[2])
    elif action == 'apply':
        apply()
    elif action == 'restore':
        restore()
    elif action in ('baseline', 'replacement'):
        baseline(action == 'baseline')
    elif action == 'release':
        camera()
    print('STEPPED_STATUS', status())
