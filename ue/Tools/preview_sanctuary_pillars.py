"""Reversible four-pillar Sanctuary study, using supplied authored JSON.

prepare(path) before PIE; apply() in PIE; restore() returns native visuals.
No saved assets, gameplay collision or global replacement routes are changed.
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,valid,world
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import batches

STATE = '_sanctuary_courtyard_pillar_study'
PREPARED = '_sanctuary_courtyard_pillar_mesh'
FINISH = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/M_Moss'
PLACEMENTS = ((2348003.15,-1931195.4,3.965),(2348789.3,-1931196.4,6.405),
              (2348011.93,-1930403.3,4.401),(2348795.08,-1930409.5,7.88))


def prepare(path):
    if world():
        raise RuntimeError('Stop PIE before preparing pillar geometry')
    data = json.loads(Path(path).read_text(encoding='ascii'))
    if data.get('name')!='sanctuary_courtyard_pillar':
        raise ValueError('Expected the authored Sanctuary courtyard pillar')
    list(batches(data))  # Validate all finite vertex channels and indices.
    finish = unreal.load_asset(FINISH)
    if not finish:
        raise RuntimeError('Missing shared Sanctuary moss finish')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    mesh = create_mesh(data,finish,'')
    setattr(unreal,PREPARED,mesh)
    print('SANCTUARY_PILLAR_PREPARED',mesh.get_num_triangles(0))


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    restore()
    mesh = getattr(unreal,PREPARED,None)
    if not mesh or not valid(mesh):
        raise RuntimeError('Prepare authored geometry before starting PIE')
    sessions = []
    setattr(unreal,STATE,sessions)
    try:
        for placement in PLACEMENTS:
            # A transient HISM has a single distance level. Explicit selection
            # avoids its automatic screen-size culling of that sole level.
            session = Session(dict(source_id='0x02000413',at=placement,mesh=mesh,lod=0))
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('SANCTUARY_PILLAR_STUDY',status())


def status():
    return [session.status() for session in getattr(unreal,STATE,[])]


def camera(name):
    sessions = getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the pillar study first')
    session = sessions[0]
    if name=='release':
        session.release_camera()
        return
    pivot = PLACEMENTS[0]
    offset,target,fov = {
        'front':((-180,-890,270),(0,0,225),55),
        'side':((-870,260,285),(0,0,225),55),
        'base':((-220,-210,125),(0,0,79),60),
        'far':((-1150,-1900,670),(380,380,230),60),
    }[name]
    rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*offset),unreal.Vector(*target))
    session.lock_camera(dict(position_cm=[a+b for a,b in zip(pivot,offset)],
                             rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))
