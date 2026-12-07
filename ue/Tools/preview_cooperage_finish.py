"""Reversible darker oak on the promoted tapped keg (the barrels are baked Meshy props since batch 02).

Console: py <file> [apply|restore|verify]. Component overrides leave the saved
meshes, material assets and native streaming/World Art ownership intact.
"""
from pathlib import Path
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_cooperage import material as cooperage_material
from preview_holtburg_pedestal import valid

STATE = '_cooperage_finish_audition'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
MESHES = {ROOT + name + '.' + name for name in ('SM_tapped_keg_oak',)}


def dark_oak():
    mat = cooperage_material('oak')
    mel = unreal.MaterialEditingLibrary
    base = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_BASE_COLOR)
    stain = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
    stain.set_editor_property('constant', unreal.LinearColor(.46, .4, .32, 1))
    multiply = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    mel.connect_material_expressions(base, '', multiply, 'A')
    mel.connect_material_expressions(stain, '', multiply, 'B')
    mel.connect_material_property(multiply, '', unreal.MaterialProperty.MP_BASE_COLOR)
    roughness = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_ROUGHNESS)
    roughness.set_editor_property('r', .78)
    mel.recompile_material(mat)
    return mat


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for pair in state['pairs'].values():
        c = pair['component']
        if valid(c) and c.static_mesh == pair['mesh']:
            # SetMaterial updates the render state; then restore the exact override list.
            c.set_material(0, pair['material'])
            c.set_editor_property('override_materials', pair['overrides'])
    setattr(unreal, STATE, None)
    print('COOPERAGE_FINISH_RESTORED', len(state['pairs']))


def verify():
    state = getattr(unreal, STATE, None)
    if not state:
        raise RuntimeError('Apply the cooperage finish first')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(state['material'])
    if errors:
        raise RuntimeError(str(list(errors)))
    counts = {}
    for pair in state['pairs'].values():
        c = pair['component']
        if not valid(c):
            continue
        assert c.static_mesh == pair['mesh'], c.get_path_name()
        assert c.get_material(0) == state['material'], c.get_path_name()
        assert c.get_collision_enabled() == pair['collision'], c.get_path_name()
        name = c.static_mesh.get_name()
        counts[name] = counts.get(name, 0) + 1
    print('COOPERAGE_FINISH_VERIFIED', counts)


def apply():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    restore()
    state = dict(material=dark_oak(), pairs={}, tick=None, last_scan=0)
    setattr(unreal, STATE, state)

    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        if time.monotonic() - state['last_scan'] < 1:
            return
        state['last_scan'] = time.monotonic()
        for key, pair in list(state['pairs'].items()):
            c = pair['component']
            if not valid(c) or c.static_mesh != pair['mesh']:
                del state['pairs'][key]
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for c in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not c.static_mesh or c.static_mesh.get_path_name() not in MESHES:
                    continue
                key = c.get_path_name()
                if key not in state['pairs']:
                    state['pairs'][key] = dict(component=c, mesh=c.static_mesh,
                        material=c.get_material(0), overrides=list(c.get_editor_property('override_materials')),
                        collision=c.get_collision_enabled())
                if c.get_material(0) != state['material']:
                    c.set_material(0, state['material'])

    tick(0)
    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    print('COOPERAGE_FINISH_APPLIED', len(state['pairs']))


if __name__ == '__main__':
    action = sys.argv[1] if sys.argv[1:] else 'apply'
    if action == 'restore':
        restore()
    elif action == 'verify':
        verify()
    elif action == 'apply':
        apply()
    else:
        raise ValueError('Expected apply, restore or verify')
