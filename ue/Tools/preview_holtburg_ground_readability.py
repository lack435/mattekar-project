"""Audition a replacement ground-patch expression; never saves assets.

Pass an explicit authored HLSL candidate, or restore. Keeps the approved
planting, palette inputs, terrain geometry, road and gameplay owners intact.
Ending PIE restores the shared material expressions.
"""
from pathlib import Path
import sys
import unreal


def restore():
    state = getattr(unreal, '_ground_readability', None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for expression, code in state['expressions']:
        expression.set_editor_property('code', code)
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    unreal._ground_readability = None
    print('GROUND_READABILITY restored')


def preview(path):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    candidate = Path(path).read_text(encoding='ascii')
    begin = '// Original Mattekar ground study, MIT, 2026-09-13.'
    end = '// Original Mattekar contact study, MIT.'
    expressions = []
    for expression in unreal.ObjectIterator(unreal.MaterialExpressionCustom):
        code = expression.get_editor_property('code')
        if begin in code and end in code:
            expressions.append((expression, code))
    if not expressions:
        raise RuntimeError('No loaded approved ground-patch expressions')
    state = dict(expressions=expressions, materials=[], tick=None)
    unreal._ground_readability = state
    try:
        for expression, code in expressions:
            start = code.index(begin)
            stop = code.index(end, start)
            expression.set_editor_property('code', code[:start]+candidate+'\n'+code[stop:])
            material = expression.get_outer()
            if material not in state['materials']:
                state['materials'].append(material)
        for material in state['materials']:
            unreal.MaterialEditingLibrary.recompile_material(material)

        def on_tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
                restore()

        state['tick'] = unreal.register_slate_post_tick_callback(on_tick)
        print('GROUND_READABILITY', len(expressions), 'expressions', path)
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
