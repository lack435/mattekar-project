"""Unsaved building albedo palette audition, before existing weather composition."""
import json
from pathlib import Path
import sys
import unreal


def restore():
    state = getattr(unreal, '_holtburg_warm_palette', None)
    if not state:
        return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for expression,code in state['expressions']:
        expression.set_editor_property('code',code)
    unreal.MaterialEditingLibrary.recompile_material(state['material'])
    unreal._holtburg_warm_palette = None
    print('WARM_PALETTE restored')


def preview(path):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    material = unreal.load_asset('/Game/Mattekar/RuntimeContent/M_AcHoltburgBuilding')
    matches = [e for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
               if e.get_outer()==material and 'float3 stone=lerp' in e.get_editor_property('code')]
    if not matches:
        raise RuntimeError('Expected one building albedo expression')
    expression = matches[0]
    original = code = expression.get_editor_property('code')
    replacements = json.loads(Path(path).read_text())['replacements']
    for old,new in replacements.items():
        if old not in code:
            raise RuntimeError('Palette anchor missing: '+old)
        code = code.replace(old,new)
    state = dict(expressions=[(e,e.get_editor_property('code')) for e in matches],material=material)
    for e in matches:
        e.set_editor_property('code',code)
    unreal.MaterialEditingLibrary.recompile_material(material)
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore()
    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    unreal._holtburg_warm_palette = state
    print('WARM_PALETTE applied',len(replacements),'albedo changes; weather graph unchanged')


if __name__=='__main__':
    if sys.argv[1]=='restore':
        restore()
    else:
        preview(sys.argv[1])
