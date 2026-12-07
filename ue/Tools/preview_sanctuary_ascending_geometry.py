"""Reversible authored lighthouse-kit preview for the ascending Sanctuary."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import valid,world,xyz
from import_tower_house import create_mesh
from preview_sanctuary_watchtower import batches,TowerSession
import preview_sanctuary_ascending_towers as previous

STATE='_sanctuary_ascending_geometry_sessions'
PREPARED='_sanctuary_ascending_geometry_meshes'
STONE='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Lighthouse/M_Stone'


def prepare(path,lod=0):
    if world():
        raise RuntimeError('Prepare authored geometry outside PIE')
    data=json.loads(Path(path).read_text(encoding='ascii'))
    if data['schema']!='mattekar.sanctuary-ascending-towers.geometry.v2' or len(data['levels'])!=4:
        raise ValueError('Expected the four authored ascending tower levels')
    material=unreal.load_asset(STONE)
    if not material:
        raise RuntimeError('Missing accepted lighthouse stone finish')
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('; '.join(errors))
    result={}
    for name,part in data['levels'][lod].items():
        if part['material']!=STONE:
            raise ValueError('Unexpected finish for '+name)
        meshes=result.setdefault(part['owner'],[])
        meshes.extend(create_mesh(chunk,material,'',projected_repeat_centimeters=83)
                      for chunk in batches(part['geometry']))
    if set(result)!=set(previous.IDENTITIES)|{'05570000'}:
        raise ValueError('Incomplete authored ascending assembly')
    setattr(unreal,PREPARED,result)
    print('ASCENDING_GEOMETRY_PREPARED',lod,{key:len(value) for key,value in result.items()})


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    if not world():
        raise RuntimeError('Start PIE at A953 before applying the preview')
    meshes=getattr(unreal,PREPARED,{})
    if set(meshes)!=set(previous.IDENTITIES)|{'05570000'} or not all(valid(m) for group in meshes.values() for m in group):
        raise RuntimeError('Prepare every authored owner first')
    found=previous.sources()
    core=next(source for identity,source in found if identity=='01002D37')
    room=previous.room_source(core)
    if len(room)!=1:
        raise RuntimeError('Wait for the central entrance room to stream')
    found.extend(('05570000',source) for source in room)
    restore()
    previous.restore()
    origin=xyz(unreal.GameplayStatics.get_world_origin_location(world()))
    sessions=[]
    setattr(unreal,STATE,sessions)
    try:
        for identity,source in found:
            parts=meshes[identity]
            session=TowerSession(dict(component=source.get_path_name(),mesh=parts[0],
                                      at=[a+b for a,b in zip(xyz(source.get_world_location()),origin)]),parts)
            session.semantic_identity=identity
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('ASCENDING_AUTHORED_APPLIED',len(sessions),'native owners')


def status():
    sessions=getattr(unreal,STATE,[])
    return dict(owners=len(sessions),ready=sum(s.status()['ready_for_capture'] for s in sessions),
                states=[(s.semantic_identity,s.status()) for s in sessions])


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline=enabled
        session.settle_frames=0
        if session.tick_handle is not None:
            session.state='settling'


def camera(kind=None):
    if kind in ('paving','span'):
        sessions=getattr(unreal,STATE,[])
        if not sessions:
            raise RuntimeError('Apply the geometry study first')
        core=next(s.pairs[0]['source'] for s in sessions if s.semantic_identity=='01002D37')
        views={'paving':((500,1100,1400),(150,590,820),60),
               'span':((1200,600,3900),(1050,100,3430),65)}
        eye,target,fov=views[kind]
        frame=core.get_world_transform()
        eye=unreal.MathLibrary.transform_location(frame,unreal.Vector(*eye))
        aim=unreal.MathLibrary.transform_location(frame,unreal.Vector(*target))
        rotation=unreal.MathLibrary.find_look_at_rotation(eye,aim)
        origin=xyz(unreal.GameplayStatics.get_world_origin_location(world()))
        sessions[0].lock_camera(dict(position_cm=[a+b for a,b in zip(xyz(eye),origin)],
                                    rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))
        return
    # Keep the overview/room comparison framing from the first finish study.
    old=getattr(unreal,previous.STATE,[])
    setattr(unreal,previous.STATE,getattr(unreal,STATE,[]))
    try:
        previous.camera(kind)
    finally:
        setattr(unreal,previous.STATE,old)


def audit():
    sessions=getattr(unreal,STATE,[])
    if len(sessions)!=10 or not all(s.status()['ready_for_capture'] for s in sessions):
        raise RuntimeError('Wait for every authored owner to settle')
    meshes=getattr(unreal,PREPARED)
    pairs=[]
    for session in sessions:
        for pair in session.pairs:
            pairs.append(pair)
            source=pair['source']
            if source.static_mesh!=pair['mesh'] or source.get_collision_enabled()!=pair['collision']:
                raise RuntimeError('Native geometry or collision changed')
            if any(source.get_material(i)!=m for i,m in enumerate(pair['materials'])):
                raise RuntimeError('Native materials changed')
            if not source.get_world_transform().equals(pair['placements'][0]):
                raise RuntimeError('Native placement moved')
            expected=meshes[session.semantic_identity]
            if len(pair['clones'])!=len(expected):
                raise RuntimeError('Missing authored part')
            for clone,selected in pair['clones']:
                if clone.static_mesh not in expected or clone.static_mesh==source.static_mesh:
                    raise RuntimeError('Authored replacement lost its mesh')
                if clone.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Presentation acquired collision')
                if not clone.get_instance_transform(0,True).equals(pair['placements'][0]):
                    raise RuntimeError('Authored rotation does not match the native frame')
    restore()
    for pair in pairs:
        source=pair['source']
        if source.is_visible()!=pair['visible'] or source.get_collision_enabled()!=pair['collision']:
            raise RuntimeError('Native visibility/collision failed to restore')
    apply()
    print('ASCENDING_AUTHORED_AUDIT_PASS',len(pairs),'native owners; restoration and reapplication')


if __name__=='__main__':
    action=sys.argv[1] if len(sys.argv)>1 else 'status'
    if action=='prepare':
        prepare(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    elif action in ('baseline','replacement'):
        baseline(action=='baseline')
    elif action=='view':
        camera(sys.argv[2])
    elif action=='release':
        camera()
    else:
        {'apply':apply,'restore':restore,'audit':audit,'status':lambda:None}[action]()
    report=status()
    print('ASCENDING_GEOMETRY_STATUS',report['owners'],'owners;',report['ready'],'ready;',
          [(identity,row['state'],row['error']) for identity,row in report['states']])
