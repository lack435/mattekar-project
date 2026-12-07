"""Reversible shared stair railing kit in the cottage beam's oak and iron finish.

Console: py <file> <authored export directory>, or restore/verify.
"""
import importlib.util
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_holtburg_tavern_patch import material as timber_material
from preview_iron_chandelier import material as chandelier_material

spec=importlib.util.spec_from_file_location('store_railing_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_store_stair_railings_audition';core.TAG='StoreStairRailingsAudition'
core.ROLES={0x0200022C:'post',0x010007C4:'open-rail',0x01000A44:'end-panel'}
core.SLOTS={'post':{'surface_0x08000205'},'open-rail':{'surface_0x08000203'},
            'end-panel':{'surface_0x08000205'}}
core.FINISH={'oak':None,'iron':None,'fitting':None}
core.on_table=lambda source,tables:0
base_restore=core.restore
SOURCE=None


def material(role):
    if role!='oak':return chandelier_material('iron' if role=='iron' else 'edge')
    prefix='/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_'
    maps={'wall':{c:unreal.load_asset(prefix+c) for c in ('base','normal','orm')}}
    if not all(maps['wall'].values()):raise RuntimeError('Missing shared oak maps')
    return timber_material(maps,SOURCE/'oak.hlsl',0)


def restore():
    state=getattr(unreal,core.STATE,None)
    if state and state.get('ambient_tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['ambient_tick'])
        state['ambient_tick']=None
    base_restore()


core.material=material
core.restore=restore


def preview(directory):
    global SOURCE
    SOURCE=Path(directory)
    core.preview(SOURCE)
    state=getattr(unreal,core.STATE)
    def ambient(_):
        # Each copy mirrors its native piece's live custom primitive data.
        for row in state['pairs'].values():
            for c in row['clones']:
                if core.valid(row['source']) and core.valid(c):
                    unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(row['source'],c)
    ambient(0)
    state['ambient_tick']=unreal.register_slate_post_tick_callback(ambient)
    print('STORE_RAILINGS_READY',len(state['pairs']),'loaded shared pieces;',state['expected'],'placements indexed')


if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    elif sys.argv[1:]==['verify']:core.verify()
    else:preview(sys.argv[1])
