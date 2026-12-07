"""Saved-only smith inspection cameras; never move the player or replace geometry."""
import sys
import unreal

VIEWS = {
    'overall': ([1900,1600,600], [0,0,270], 80),
    'wall': ([-537.5,-2100,420], [-537.5,-1075,350], 67),
    'roof': ([310,-1280,1070], [-520,-560,735], 62),
    'corner': ([1415,1415,205], [1110,1110,285], 62),
    'cut': ([150,1290,230], [35,1125,270], 60),
    'cut_under': ([170,1090,190], [45,1120,280], 60),
    'sill': ([-1230,1230,120], [-1075,1075,200], 55),
    'pole': ([-1250,-1035,300], [-1075,-1075,300], 52),
    'rear': ([-2000,0,310], [-1075,0,250], 65),
    'door': ([-1500,-300,140], [-1075,-300,130], 60),
    'far': ([4300,3600,1700], [0,0,320], 65),
}
STATE = '_sho_smith_saved_camera'


def valid(obj):
    try:
        return bool(obj) and unreal.SystemLibrary.is_valid(obj)
    except (TypeError, RuntimeError):
        return False


def world():
    result = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not result:
        raise RuntimeError('Start PIE before viewing saved Sho art')
    return result


def source():
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if 'ShoSmithBound' in [str(tag) for tag in component.component_tags]:
                return component
    raise RuntimeError('Stream a smith with its saved bundle before inspection')


def release():
    state = getattr(unreal, STATE, None)
    if state:
        controller, previous, camera = state
        if valid(controller) and valid(previous):
            controller.set_view_target_with_blend(previous, 0.)
        if valid(camera):
            camera.destroy_actor()
        delattr(unreal, STATE)
    lod(-1)


def lod(level):
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world(), unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if any(str(tag) in ('ShoSmithAuthored', 'ShoSmithDoorAuthored') for tag in component.component_tags):
                component.set_forced_lod_model(level + 1)


def view(name):
    if name == 'gameplay':
        release()
        return
    target_world, building = world(), source()
    pose = building.get_world_transform()
    row = VIEWS[name]
    eye = pose.transform_location(unreal.Vector(*row[0]))
    target = pose.transform_location(unreal.Vector(*row[1]))
    state = getattr(unreal, STATE, None)
    if state and not all(valid(obj) for obj in state):
        delattr(unreal, STATE)
        state = None
    if not state:
        controller = unreal.GameplayStatics.get_player_controller(target_world, 0)
        camera = unreal.AcHoltburgPreviewLibrary.create_closeup_camera(target_world, unreal.Transform())
        if not camera:
            raise RuntimeError('Saved comparison camera creation failed')
        state = (controller, controller.get_view_target(), camera)
        setattr(unreal, STATE, state)
    controller, _, camera = state
    camera.set_actor_location_and_rotation(eye, unreal.MathLibrary.find_look_at_rotation(eye, target), False, True)
    component = camera.get_component_by_class(unreal.CameraComponent)
    component.set_editor_property('constrain_aspect_ratio', False)
    component.set_field_of_view(row[2])
    controller.set_view_target_with_blend(camera, 0.)
    print('SHO_SAVED_VIEW', name)


if __name__ == '__main__':
    view(sys.argv[1] if len(sys.argv) > 1 else 'overall')
