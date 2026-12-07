"""Global small-table audition, sharing the accepted furniture's saved material.

Console: py <file> <authored exports>, or restore/refresh/verify.
The exact setup and GfxObj placement identities select every matching source.
Original collision, transforms and table support height remain authoritative.
"""
import importlib.util
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('small_oak_preview_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_small_oak_table_audition';core.TAG='SmallOakTableAudition'
core.ROLES={0x02000185:'small-table',0x010007B3:'small-table'}
core.SLOTS={'small-table':{'surface_0x08000130','surface_0x08000131'}}
core.FINISH={'oak':(.38,0)}


def material(_role):
    mat=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_oak_oak')
    if not mat:raise RuntimeError('Missing accepted furniture material')
    return mat


core.material=material
core.on_table=lambda _source,_tables:0
if __name__=='__main__':
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:core.preview(sys.argv[1])
