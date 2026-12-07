"""Bind shared finishes and save the building-specific canvas and shutter masks."""
import json
import importlib
from pathlib import Path
import unreal

from import_cottage_props import promote
import gharundim_f38_canvas as canvas
import gharundim_f38_shutters as shutter

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38/'


def build():
    materials = {role:unreal.load_asset(path) for role,path in
                 json.loads((SOURCE/'reuse.json').read_text(encoding='ascii')).items()}
    if not all(materials.values()):
        raise RuntimeError('Missing shared F38 finishes: '+str([k for k,v in materials.items() if not v]))
    importlib.reload(canvas)
    importlib.reload(shutter)
    materials.update(shutter.prepare(materials))
    for role,roof,backing in (('canopy_wall',0,0),('canopy_roof',1,0),('canopy_backing_roof',1,1)):
        materials[role] = promote(canvas.build_canvas(roof,backing),ROOT+'M_'+role)
    # Complete fitted cloth replaces these surfaces; a shared fully masked finish
    # avoids evaluating the cloth/weave/weather graph for invisible backing.
    hidden = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/M_dome_hidden')
    if not hidden: raise RuntimeError('Missing shared hidden backing finish')
    materials.update(canopy_backing_wall=hidden,canopy_backing_exterior_roof=hidden)
    return materials
