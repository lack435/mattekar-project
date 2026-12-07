"""Reversible finish study for the five native ascending Sanctuary sections."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,TAG,valid,world,xyz
from import_sanctuary_tapered_pillars import make_finish

STATE='_sanctuary_ascending_sessions'
PREPARED='_sanctuary_ascending_finishes'
IDENTITIES=('01002D37','01002D38','01002D39','02000EA7')
WALLS={0x08000232,0x08000B65}
PAVING={0x0800022F,0x08000426}


def prepare(directory):
    if world():
        raise RuntimeError('Prepare the ascending tower finishes outside PIE')
    directory=Path(directory)
    result={}
    for role,filename in (('walls','walls.hlsl'),('paving','paving.hlsl')):
        material=make_finish(directory/filename)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError('; '.join(errors))
        result[role]=material
    setattr(unreal,PREPARED,result)
    print('ASCENDING_FINISHES_PREPARED',list(result))


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def slots(source,finishes):
    result={}
    for surface in WALLS|PAVING:
        slot=source.get_material_index('surface_0x%08X'%surface)
        if slot>=0:
            result[slot]=finishes['walls' if surface in WALLS else 'paving']
    return result


def sources():
    current=world()
    found=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            identity=next((key for key in IDENTITIES if component.component_has_tag('AcSource_0x'+key)),None)
            if identity:
                found.append((identity,component))
    expected=['01002D37','01002D38','01002D38','01002D39','01002D39']+['02000EA7']*4
    if sorted(key for key,source in found)!=expected:
        raise RuntimeError('All five A953 sections and four hooked crowns must be streamed')
    return found


def room_source(core):
    # The single 0557 entrance room shares the central owner's frame and palette.
    result=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world(),unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if component==core or not component.static_mesh:
                continue
            if component.get_world_location().distance(core.get_world_location())>1:
                continue
            rotation,reference=component.get_world_rotation(),core.get_world_rotation()
            if any(abs(getattr(rotation,axis)-getattr(reference,axis))>.01 for axis in ('pitch','yaw','roll')):
                continue
            lower,upper=component.get_local_bounds()
            bounds=xyz(lower)+xyz(upper)
            expected=(-200,-150,150,400,600,600)
            if len(bounds)==6 and all(abs(a-b)<2 for a,b in zip(bounds,expected)):
                result.append(component)
    if len(result)>1:
        raise RuntimeError('Ambiguous central entrance room')
    return result


def apply():
    if not world():
        raise RuntimeError('Start PIE at A953 before applying the study')
    finishes=getattr(unreal,PREPARED,{})
    if set(finishes)!={'walls','paving'} or not all(valid(value) for value in finishes.values()):
        raise RuntimeError('Prepare the authored finishes before PIE')
    found=sources()
    core=next(source for identity,source in found if identity=='01002D37')
    room=room_source(core)
    if len(room)!=1:
        raise RuntimeError('Wait for the matching 0557 entrance room to finish streaming')
    found.extend(('05570000',source) for source in room)
    restore()
    origin=xyz(unreal.GameplayStatics.get_world_origin_location(world()))
    sessions=[]
    setattr(unreal,STATE,sessions)
    try:
        for identity,source in found:
            overrides=slots(source,finishes)
            if not overrides:
                raise RuntimeError('No expected Sanctuary finish slots on '+identity)
            session=Session(dict(component=source.get_path_name(),materials=overrides,
                                 at=[a+b for a,b in zip(xyz(source.get_world_location()),origin)]))
            session.semantic_identity=identity
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('ASCENDING_FINISHES_APPLIED',len(sessions),'native owners')


def status():
    sessions=getattr(unreal,STATE,[])
    return dict(owners=len(sessions),ready=sum(session.status()['ready_for_capture'] for session in sessions),
                states=[(session.semantic_identity,session.status()) for session in sessions])


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline=enabled
        session.settle_frames=0
        if session.tick_handle is not None:
            session.state='settling'


def audit():
    sessions=getattr(unreal,STATE,[])
    if len(sessions)!=10 or not all(session.status()['ready_for_capture'] for session in sessions):
        raise RuntimeError('Wait for every ascending owner to be ready before auditing')
    pairs=[pair for session in sessions for pair in session.pairs]
    for pair in pairs:
        source=pair['source']
        if source.static_mesh!=pair['mesh'] or source.get_collision_enabled()!=pair['collision']:
            raise RuntimeError('A native mesh or its collision changed')
        if any(source.get_material(slot)!=material for slot,material in enumerate(pair['materials'])):
            raise RuntimeError('A native finish was mutated')
        if not source.get_world_transform().equals(pair['placements'][0]):
            raise RuntimeError('A native placement moved')
        for clone,selected in pair['clones']:
            if clone.static_mesh!=source.static_mesh or clone.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('A finish audition changed geometry or collision')
            if not clone.get_instance_transform(0,True).equals(pair['placements'][0]):
                raise RuntimeError('A finish audition lost the native rotation')
    restore()
    for pair in pairs:
        source=pair['source']
        if source.is_visible()!=pair['visible'] or source.get_collision_enabled()!=pair['collision']:
            raise RuntimeError('Native visibility or collision did not restore')
        if any(source.get_material(slot)!=material for slot,material in enumerate(pair['materials'])):
            raise RuntimeError('Native materials did not restore')
    apply()
    print('ASCENDING_AUDIT_PASS',len(pairs),'native frames, meshes, finishes, collision and restoration')


def camera(kind=None):
    sessions=getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the preview first')
    if kind is None:
        sessions[0].release_camera()
        return
    core=next(session.pairs[0]['source'] for session in sessions if session.semantic_identity=='01002D37')
    views={'overview':((5000,15500,8000),(0,0,3600),65),
           'middle':((4900,4700,6000),(2400,0,4400),65),
           'body':((2300,3000,2000),(0,0,1300),65),
           'entrance':((85,1700,260),(85,650,270),75),
           'interior':((85,520,320),(85,-80,300),85)}
    eye,target,fov=views[kind]
    frame=core.get_world_transform()
    eye=unreal.MathLibrary.transform_location(frame,unreal.Vector(*eye))
    aim=unreal.MathLibrary.transform_location(frame,unreal.Vector(*target))
    rotation=unreal.MathLibrary.find_look_at_rotation(eye,aim)
    origin=unreal.GameplayStatics.get_world_origin_location(world())
    sessions[0].lock_camera(dict(position_cm=[a+b for a,b in zip(xyz(eye),xyz(origin))],
                                rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))


if __name__=='__main__':
    action=sys.argv[1] if len(sys.argv)>1 else 'status'
    if action=='prepare':
        prepare(sys.argv[2])
    elif action in ('baseline','replacement'):
        baseline(action=='baseline')
    elif action=='view':
        camera(sys.argv[2])
    elif action=='release':
        camera()
    else:
        {'apply':apply,'restore':restore,'audit':audit,'status':lambda:None}[action]()
    report=status()
    print('ASCENDING_STATUS',report['owners'],'owners;',report['ready'],'ready;',
          [(identity,row['state'],row['error']) for identity,row in report['states']])
