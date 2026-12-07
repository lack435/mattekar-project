"""Live roof rain audition: 0 = original baseline, 1 = exaggerated, restore = undo."""
import sys
from pathlib import Path

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from authored_roof_weather import BASE_RESPONSE

STATE = '_authored_roof_rain_tuning'
ROOFS = (
    '/Game/Mattekar/Rendition/Holtburg/Tavern/M_Roof.M_Roof',
    '/Game/Mattekar/Rendition/Holtburg/Grocer/M_Thatch.M_Thatch',
)
# Deliberately excessive endpoints for finding the desired strength in-game.
# Keep SurfaceRunoffStrength at 1: it also interpolates material-family policy.
TARGETS = dict(SurfaceResponseStrength=8.0, SurfaceWetDarkeningTarget=.40,
               SurfaceWetRoughnessTarget=.08, SurfaceWetSpecularTarget=1.0)


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    for component, slot, original, mid in state['bindings']:
        # A stopped PIE session can leave Python wrappers with no native object.
        try:
            valid = unreal.SystemLibrary.is_valid(component)
        except (TypeError, RuntimeError):
            valid = False
        if valid and component.get_material(slot) == mid:
            component.set_material(slot, original)
    delattr(unreal, STATE)
    print('ROOF_RAIN_TUNING_RESTORED')


def tune(amount):
    if not 0 <= amount <= 1:
        raise ValueError('Use 0 (original baseline) through 1 (exaggerated response)')
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before tuning roof rain')
    state = getattr(unreal, STATE, None)
    if state and state['world'] != world:
        restore()
        state = None
    if not state:
        state = dict(world=world, bindings=[], materials={})
        setattr(unreal, STATE, state)
        forge = getattr(unreal, '_cooking_forge_audition', None)
        forge_parts = forge['clones'] if forge else []
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                for slot in range(component.get_num_materials()):
                    original = component.get_material(slot)
                    if not original:
                        continue
                    is_roof = original.get_path_name() in ROOFS
                    is_dome = component in forge_parts and (
                        unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(
                            original, 'SurfaceResponseStrength') > 0)
                    if not (is_roof or is_dome):
                        continue
                    key = original.get_path_name()
                    if key not in state['materials']:
                        mid = unreal.MaterialLibrary.create_dynamic_material_instance(world, original)
                        defaults = BASE_RESPONSE.copy()
                        state['materials'][key] = (mid, defaults)
                    mid = state['materials'][key][0]
                    state['bindings'].append((component, slot, original, mid))
                    component.set_material(slot, mid)
        if not state['bindings']:
            restore()
            raise RuntimeError('No authored roof materials are loaded')
    for mid, defaults in state['materials'].values():
        for name, target in TARGETS.items():
            mid.set_scalar_parameter_value(name, defaults[name] + (target-defaults[name])*amount)
    state['amount'] = amount
    print('ROOF_RAIN_TUNING', amount, 'components', len(state['bindings']))
    for path, (mid, _) in state['materials'].items():
        print('ROOF_RAIN_PARAMETERS', path,
              {name: mid.get_scalar_parameter_value(name) for name in TARGETS})


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else '1'
    if action == 'restore':
        restore()
    else:
        tune(float(action))
