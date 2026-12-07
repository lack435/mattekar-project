"""Reversible upper-timber shader audition over the existing imagegen tavern patch.

Pass an explicit authored HLSL file. Only the base timber material is changed;
stone, floor-relief materials and light settings keep their existing owners.
"""
from pathlib import Path
import sys
import unreal


def restore():
    state = getattr(unreal, '_tavern_ceiling', None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for expression, code in state['originals']:
        if unreal.SystemLibrary.is_valid(expression):
            expression.set_editor_property('code', code)
    if unreal.SystemLibrary.is_valid(state['material']):
        unreal.MaterialEditingLibrary.recompile_material(state['material'])
    unreal._tavern_ceiling = None


def preview(path):
    restore()
    patch = getattr(unreal, '_holtburg_tavern_patch', None)
    if not patch:
        raise RuntimeError('Apply the tavern material patch first')
    code = Path(path).read_text(encoding='ascii')
    material = patch['materials'][0]
    expressions = [e for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
                   if e.get_outer() == material]
    if len(expressions) != 1:
        raise RuntimeError('Expected the one tavern surface node')
    originals = [(e, e.get_editor_property('code')) for e in expressions]
    state = dict(material=material, originals=originals, patch=patch,
                 tick=None, restore=restore)
    unreal._tavern_ceiling = state
    try:
        for expression, old in originals:
            expression.set_editor_property('code', code + '\n' + old.rsplit('\n', 1)[1])
        unreal.MaterialEditingLibrary.recompile_material(material)

        def tick(_delta):
            if getattr(unreal, '_holtburg_tavern_patch', None) is not patch:
                restore()

        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_CEILING', path, 'existing imagegen maps; lighting unchanged')
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
