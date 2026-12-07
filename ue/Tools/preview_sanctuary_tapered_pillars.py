"""Reversible preview of two tapered Sanctuary sentinel pedestals.

prepare(authored_json, shader_path=None) before PIE; apply() in PIE.
V2 takes its authored corner/moss shader; restore() retires either version.
The independently owned sentinel, native transforms and collision stay intact.
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,valid,world
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import batches

STATE = '_sanctuary_tapered_pillar_study'
PREPARED = '_sanctuary_tapered_pillar_mesh'
FINISH = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/M_Moss'
PLACEMENTS = ((2333956.7,-1916406.6,-89.5),(2333994.6,-1911625.1,-89.5))


def study_finish(shader_path):
    from import_sanctuary_tapered_pillars import make_finish
    return make_finish(shader_path)


def prepare(path,shader_path=None):
    if world():
        raise RuntimeError('Stop PIE before preparing tapered pillars')
    data = json.loads(Path(path).read_text(encoding='ascii'))
    if data.get('name') not in ('sanctuary_tapered_pedestal','sanctuary_tapered_pedestal_v2'):
        raise ValueError('Expected the authored tapered Sanctuary pedestal')
    if data['name'].endswith('_v2') and not shader_path:
        raise ValueError('The V2 corner roles require their authored study finish')
    list(batches(data))
    finish = study_finish(shader_path) if shader_path else unreal.load_asset(FINISH)
    if not finish:
        raise RuntimeError('Missing shared Sanctuary moss finish')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    mesh = create_mesh(data,finish,'')
    setattr(unreal,PREPARED,mesh)
    print('TAPERED_PILLAR_PREPARED',mesh.get_num_triangles(0))


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    restore()
    mesh = getattr(unreal,PREPARED,None)
    if not mesh or not valid(mesh):
        raise RuntimeError('Prepare the authored mesh before PIE')
    sessions = []
    setattr(unreal,STATE,sessions)
    try:
        for placement in PLACEMENTS:
            session = Session(dict(source_id='0x02000248',at=placement,mesh=mesh,lod=0))
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('TAPERED_PILLAR_PREVIEW',status())


def status():
    return [session.status() for session in getattr(unreal,STATE,[])]


def camera(name):
    sessions = getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the tapered pillar study first')
    session = sessions[0]
    if name=='release':
        session.release_camera()
        return
    offset,target,fov = {
        'front':((1400,-1900,700),(0,0,640),55),
        'side':((1800,1500,720),(0,0,640),55),
        'detail':((430,-600,410),(0,0,470),60),
        'cap':((550,-600,1200),(0,0,1030),60),
        'far':((2500,-3600,950),(0,0,640),55),
    }[name]
    rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*offset),unreal.Vector(*target))
    session.lock_camera(dict(position_cm=[a+b for a,b in zip(PLACEMENTS[0],offset)],
                             rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))
