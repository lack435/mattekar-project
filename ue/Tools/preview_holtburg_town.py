"""Apply or restore the local Holtburg building study in settled PIE.

Usage: preview_holtburg_town.py <authored-directory> <envcells.bin> <shapes.json>
       preview_holtburg_town.py restore
All inputs are explicit; this audition saves no runtime assets.
"""
from pathlib import Path
import importlib
import sys

sys.path.insert(0,str(Path(__file__).resolve().parent))
import preview_holtburg_building_surfaces as surfaces
import preview_holtburg_eave_shape as eaves
import preview_holtburg_surrounds as surrounds
import preview_holtburg_interiors as interiors

for module in (surfaces,eaves,surrounds,interiors):
    importlib.reload(module)


def restore():
    for module in (interiors,surrounds,eaves,surfaces):
        module.restore()


def preview(directory,binary_path,shape_path):
    directory=Path(directory)
    required=['building_material-02.hlsl','building_material-03.hlsl',
              'building_material-05.hlsl','surrounds.py','eaves.py',
              'surround_detail.hlsl','surround_normal.hlsl',
              'interior.hlsl','interior_normal.hlsl']
    for path in [directory/name for name in required]+[Path(binary_path),Path(shape_path)]:
        if not path.is_file(): raise FileNotFoundError(path)
    interiors.read_bindings(binary_path,shape_path)
    restore()
    try:
        surfaces.preview(str(directory))
        eaves.preview()
        surrounds.preview(str(directory/'surrounds.py'))
        interiors.preview(str(directory/'interior.hlsl'),binary_path,shape_path)
        print('HOLTBURG_TOWN ready: local building and interior audition')
    except Exception:
        restore()
        raise


if __name__=='__main__':
    if sys.argv[1:]==['restore']: restore()
    elif len(sys.argv)==4: preview(*sys.argv[1:])
    else: raise SystemExit(__doc__)
