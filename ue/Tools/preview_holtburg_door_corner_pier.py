"""Reversible PIE fitting of the accepted masonry kit to the north door corner.

Run without arguments to show; 'restore' removes it. The stone and mortar sit
just proud of the wall. Existing room materials and collision are preserved.
"""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
from preview_holtburg_camera_collision import configure, valid

STATE = '_holtburg_tavern_door_corner_pier'
ASSETS = '/Game/Mattekar/Rendition/Holtburg/Tavern/'
OWNERS = ((3256200., -3459600., 9850.), (3256325., -3458850., 9555.))
# Six centimetres of relief keep even the recessed mortar ahead of the flat
# source surfaces at Y=-3459150 and X=3256050. The doorway starts at X<3255990.
LOW = (3255990., -3459156., 9400.)
SIZE = (66., 56., 310.)


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor):
            actor.destroy_actor()
    setattr(unreal, STATE, None)
    print('DOOR_CORNER_PIER_RESTORED')


def preview():
    source = validate()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE in the tavern first')
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    owners = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for c in actor.get_components_by_class(unreal.StaticMeshComponent):
            center, _, _ = unreal.SystemLibrary.get_component_bounds(c)
            absolute = (center.x + origin.x, center.y + origin.y, center.z + origin.z)
            for target in OWNERS:
                if all(abs(a - b) < 1 for a, b in zip(absolute, target)):
                    owners[target] = (c, absolute)
    if len(owners) != 2:
        raise RuntimeError('Both door corner wall owners must be loaded')
    restore()
    state = dict(actors=[], components=[], meshes=[], tick=None, restore=restore)
    setattr(unreal, STATE, state)
    try:
        build = runpy.run_path(str(source / 'study/replacement_pier.py'))['build']
        parts = [(name, data, 73., 'M_Mortar' if name == 'mortar' else 'M_StoneRelief')
                 for name, data in build(SIZE[0], SIZE[1], SIZE[2] - 73, seed=741).items()]
        base = runpy.run_path(str(source / 'study/plinth.py'))['build'](SIZE[0], SIZE[1], 73, 741)
        parts.append(('timber base', base, 0., 'M_Surface_7'))
        owner = owners[OWNERS[0]][0]
        for name, data, height, material_name in parts:
            mat = unreal.load_asset(ASSETS + material_name)
            if not mat:
                raise RuntimeError('Missing accepted material: ' + material_name)
            mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
                [unreal.LinearColor(*v) for v in data['colors']],
                [unreal.Vector2D(*v) for v in data['uvs']], mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError('Corner mesh failed: ' + name)
            transform = unreal.Transform(location=unreal.Vector(
                LOW[0] - origin.x, LOW[1] - origin.y, LOW[2] + height - origin.z))
            c = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [transform])
            if not c:
                raise RuntimeError('Corner placement failed: ' + name)
            actor = c.get_owner()
            actor.tags = ['HoltburgDoorCornerPillarAudition']
            state['actors'].append(actor)
            state['components'].append(c)
            state['meshes'].append(mesh)
            actor.set_actor_label('Tavern north door corner - ' + name)
            actor.attach_to_actor(owner.get_owner(), unreal.Name('None'),
                unreal.AttachmentRule.KEEP_WORLD, unreal.AttachmentRule.KEEP_WORLD,
                unreal.AttachmentRule.KEEP_WORLD, False)
            c.set_editor_property('cast_shadow', True)
            configure(c)
        rendition = next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                         if 'GameInstance_' in r.get_path_name())

        def tick(_):
            if (unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world
                    or not all(valid(c) for c, _ in owners.values())):
                restore()
                return
            enabled = any(f.family == unreal.MattekarRenditionFamily.WORLD_ART
                          and f.effective == unreal.MattekarRenditionChoiceV1.REMASTERED
                          for f in rendition.get_status_snapshot().families)
            visible = enabled and owner.is_visible() and not owner.get_owner().hidden
            for c in state['components']:
                actor = c.get_owner()
                actor.set_actor_hidden_in_game(not visible)
                actor.set_actor_enable_collision(visible)
                c.set_collision_enabled(unreal.CollisionEnabled.QUERY_ONLY if visible else unreal.CollisionEnabled.NO_COLLISION)
                # The wall it sits on carries the streamer's live room ambient.
                unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(owner, c)
        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        tick(0)
        print('DOOR_CORNER_PIER_APPLIED', LOW, SIZE, '3 components, camera-only collision')
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    restore() if sys.argv[1:] == ['restore'] else preview()
