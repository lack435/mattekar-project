"""Local reversible fort audition; no saved asset or global route is changed."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_sanctuary_watchtower import TowerSession,batches
from import_tower_house import create_mesh
from art_preview_session import world

PREPARED='_sanctuary_fort_prepared'
STATE='_sanctuary_fort_sessions'
ORIGIN=(2487600,-2328000,1200)
PLACEMENTS=[('0100177E',(-2400,3600,0)),('0100177F',(2400,3600,0)),
            ('01001780',(0,3600,0)),('0100177B',(-2400,1200,0)),
            ('0100177C',(2400,1200,0)),('0100177C',(-2400,-1200,0)),
            ('0100177B',(2400,-1200,0)),('0100177F',(-2400,-3600,0)),
            ('0100177E',(2400,-3600,0)),('01001780',(0,-3600,0)),
            ('01000F67',(0,6000,0))]


def prepare(path,lod=0):
    if world():raise RuntimeError('Stop PIE before preparing the fort audition')
    data=json.loads(Path(path).read_text(encoding='ascii'))['levels'][lod]
    stone=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tower/SM_tower_exterior').get_material(0)
    red=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/SM_crown').get_material(0)
    materials={'stone':stone,'red':red}
    prepared={}
    for identity,parts in data.items():
        prepared[identity]=[]
        for role,geometry in parts.items():
            for chunk in batches(geometry):
                mesh=create_mesh(chunk,materials[role],'',projected_repeat_centimeters=83 if role=='stone' else 80)
                prepared[identity].append(mesh)
    setattr(unreal,PREPARED,prepared)
    print('FORT_PREPARED',{k:sum(m.get_num_triangles(0) for m in v) for k,v in prepared.items()})


def restore():
    for session in getattr(unreal,STATE,[]):session.restore()
    setattr(unreal,STATE,[])


def apply():
    restore()
    prepared=getattr(unreal,PREPARED)
    sessions=[]
    setattr(unreal,STATE,sessions)
    try:
        for identity,offset in PLACEMENTS:
            meshes=prepared[identity]
            position=[a+b for a,b in zip(ORIGIN,offset)]
            session=TowerSession(dict(source_id='0x'+identity,at=position,mesh=meshes[0]),meshes)
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('FORT_PREVIEW',status())


def status():
    return [dict(identity=s.config.get('source_id'),state=s.status()['state'],
                 ready=s.status().get('ready_for_capture'),error=s.status().get('error'))
            for s in getattr(unreal,STATE,[])]


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline=enabled
        session.settle_frames=0
        if session.tick_handle is not None:
            session.state='settling'


def camera(name):
    sessions=getattr(unreal,STATE,[])
    if not sessions:raise RuntimeError('Apply the study first')
    if name=='release':
        sessions[0].release_camera()
        return
    location,target,fov={
        'front':((0,10200,2700),(0,1800,1350),65),
        'side':((6500,7400,3000),(0,0,1300),70),
        'rear':((0,-10000,2700),(0,-1800,1350),65),
        'platform':((1200,7900,1200),(0,6000,180),65),
    }[name]
    rotation=unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*location),unreal.Vector(*target))
    sessions[0].lock_camera(dict(position_cm=[a+b for a,b in zip(ORIGIN,location)],
                                 rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))
