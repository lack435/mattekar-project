"""Audition authored building expression variants in PIE without saving assets."""
import json
from pathlib import Path
import sys
import unreal


def restore():
    state=getattr(unreal,'_building_surfaces',None)
    if not state: return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for expression,code in state['expressions']:
        expression.set_editor_property('code',code)
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    unreal._building_surfaces=None


def preview(directory):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    root=Path(__file__).resolve().parents[1]
    shaders=json.loads((root/'SourceArt/Mattekar/Rendition/Holtburg/holtburg-surfaces.json').read_text())['shaders']
    replacements=[(p.stem,shaders[p.stem],p.read_text(encoding='ascii'))
                  for p in Path(directory).glob('building_material-*.hlsl')]
    if not replacements: raise RuntimeError('No building shader candidates')
    state=dict(expressions=[],materials=[],tick=None)
    unreal._building_surfaces=state
    try:
        for expression in unreal.ObjectIterator(unreal.MaterialExpressionCustom):
            if expression.get_outer().get_name()!='M_AcHoltburgBuilding': continue
            code=expression.get_editor_property('code')
            updated=code
            for name,original,candidate in replacements:
                if name=='building_material-03' and 'float3 stone=' in updated:
                    # Weather composition retains copies of the color expression;
                    # older copies can predate a promoted palette-only revision.
                    # Replace the complete terminal color body in each copy.
                    marker='if (Cladding>.5) {'
                    start=updated.index(marker)
                    updated=updated[:start]+candidate.lstrip()
                else:
                    updated=updated.replace(original,candidate)
            if updated!=code:
                state['expressions'].append((expression,code))
                expression.set_editor_property('code',updated)
                if expression.get_outer() not in state['materials']:
                    state['materials'].append(expression.get_outer())
        if not state['expressions']: raise RuntimeError('No matching building expressions')
        for material in state['materials']:
            unreal.MaterialEditingLibrary.recompile_material(material)
        def tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
                restore()
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('BUILDING_SURFACES',len(state['expressions']))
    except Exception:
        restore()
        raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
