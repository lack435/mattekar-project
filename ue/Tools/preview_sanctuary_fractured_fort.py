"""Bounded fractured-fort audition reusing the accepted saved fort finishes."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_sanctuary_watchtower import TowerSession,batches
from import_tower_house import create_mesh
from art_preview_session import world

PREPARED='_sanctuary_fractured_fort_prepared'
STATE='_sanctuary_fractured_fort_sessions'
PLACEMENTS={'010017B9':[128400,-289200,15400],
            '010017BA':[128400,-291600,15400]}


def prepare(path,lod=0):
    if world():
        raise RuntimeError('Stop PIE before preparing fractured fort geometry')
    document=json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema']!='mattekar.sanctuary-fractured-fort.study.v1':
        raise ValueError('Expected the authored fractured-fort study')
    data=document['levels'][lod]
    if set(data)!=set(PLACEMENTS):
        raise ValueError('Expected both damaged wall variants')
    root='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/'
    materials={'stone':unreal.load_asset(root+'Tower/M_Stone'),
               'red':unreal.load_asset(root+'Coastal/M_Iron')}
    if not all(materials.values()):
        raise RuntimeError('Missing accepted fort finishes')
    prepared={}
    for identity,parts in data.items():
        if set(parts)!=set(materials):
            raise ValueError('Expected stone and red fields')
        prepared[identity]=[create_mesh(chunk,materials[role],'',projected_repeat_centimeters=83 if role=='stone' else 80)
                            for role,geometry in parts.items() for chunk in batches(geometry)]
    setattr(unreal,PREPARED,prepared)
    print('FRACTURED_FORT_PREPARED',{k:sum(m.get_num_triangles(0) for m in v) for k,v in prepared.items()})


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    restore()
    prepared=getattr(unreal,PREPARED)
    sessions=[]
    setattr(unreal,STATE,sessions)
    try:
        for identity,position in PLACEMENTS.items():
            meshes=prepared[identity]
            session=TowerSession(dict(source_id='0x'+identity,at=position,mesh=meshes[0]),meshes)
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('FRACTURED_FORT_PREVIEW',status())


def status():
    return [dict(identity=s.config['source_id'],state=s.status()['state'],
                 ready=s.status()['ready_for_capture'],error=s.status().get('error'))
            for s in getattr(unreal,STATE,[])]


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline=enabled
        session.settle_frames=0
        if session.tick_handle is not None:
            session.state='settling'


def camera(bookmark=None):
    sessions=getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the study first')
    if bookmark is None:
        sessions[0].release_camera()
    else:
        if isinstance(bookmark,str):
            eye,target={
                'left':((129300,-285600,16500),(129300,-288725,16225)),
                'right':((129300,-295200,16500),(129300,-292075,16225)),
            }[bookmark]
            rotation=unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*eye),unreal.Vector(*target))
            bookmark=dict(position_cm=eye,rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=75)
        sessions[0].lock_camera(bookmark)
