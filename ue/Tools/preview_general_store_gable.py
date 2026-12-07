"""Audition fitted store timber on the existing native presentation components.

Console: py <file> <authored timber.json>, or restore.
Native World Art visibility, placement and streaming ownership remain in charge.
"""
import json
from pathlib import Path
import sys
import time
import unreal

STATE = '_store_gable_audition'
ASSET = '/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/SM_timber'


def set_mesh(component, mesh):
    # Runtime SetStaticMesh refuses a registered static component. Temporarily
    # permit the swap, then restore its original mobility in the same frame.
    mobility = component.get_editor_property('mobility')
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    try:
        component.set_static_mesh(mesh)
        if component.static_mesh != mesh:
            raise RuntimeError('Store timber mesh swap was refused')
    finally:
        component.set_mobility(mobility)


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for component in state['components']:
        if unreal.SystemLibrary.is_valid(component) and component.static_mesh == state['mesh']:
            set_mesh(component, state['original'])
    setattr(unreal, STATE, None)
    print('STORE_GABLE_RESTORED')


def preview(path):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    original = unreal.load_asset(ASSET)
    data = json.loads(Path(path).read_text(encoding='ascii'))
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']], original.get_material(0), vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh or mesh.get_num_triangles(0) != len(data['triangles'])//3:
        raise RuntimeError('Missing fitted timber render geometry')
    restore()
    state = dict(original=original, mesh=mesh, components=[], tick=None, scanned=0)
    setattr(unreal, STATE, state)
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        if time.monotonic()-state['scanned'] < 1:
            return
        state['scanned'] = time.monotonic()
        state['components'] = [c for c in state['components'] if unreal.SystemLibrary.is_valid(c)]
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                if component.static_mesh != original:
                    continue
                if component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Expected presentation-only store timber')
                set_mesh(component, mesh)
                state['components'].append(component)
                print('STORE_GABLE_BOUND', component.get_path_name())
    def safe_tick(delta):
        try:
            tick(delta)
        except Exception:
            restore()
            raise
    try:
        tick(0)
        state['tick'] = unreal.register_slate_post_tick_callback(safe_tick)
    except Exception:
        restore()
        raise
    print('STORE_GABLE_READY', len(state['components']), 'loaded stores;', mesh.get_num_triangles(0), 'triangles')


if __name__ == '__main__':
    if sys.argv[1:] == ['restore']:
        restore()
    else:
        preview(sys.argv[1])
