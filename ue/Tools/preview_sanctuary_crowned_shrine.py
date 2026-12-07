"""Reversible, placement-scoped crowned Sanctuary shrine study at 356F."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG,world,xyz
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import batches
from preview_sanctuary_stepped_fortress import DetailSession

STATE='_sanctuary_crowned_shrine_sessions'
PREPARED='_sanctuary_crowned_shrine_meshes'
ROOT='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/'


def prepare(path,lod=0):
    if world():raise RuntimeError('Stop PIE before preparing the shrine study')
    document=json.loads(Path(path).read_text(encoding='ascii'))
    if document['schema']!='mattekar.sanctuary-crowned-shrine.study.v1':
        raise ValueError('Expected the authored crowned-shrine study')
    result={}
    for part in document['levels'][lod].values():
        material=unreal.load_asset(part['material'])
        if not material:raise RuntimeError('Missing accepted kit finish: '+part['material'])
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError('; '.join(errors))
        result.setdefault(part['owner'],[]).extend(create_mesh(chunk,material,'') for chunk in batches(part['geometry']))
    setattr(unreal,PREPARED,result)
    print('CROWNED_PREPARED',{owner:len(meshes) for owner,meshes in result.items()})


def restore():
    for session in getattr(unreal,STATE,[]):session.restore()
    setattr(unreal,STATE,[])


def material_for(surface,shape=None):
    if shape:
        if shape=='05B3000A' and surface=='080001F7':return unreal.load_asset(ROOT+'Coastal/M_Roof')
        kind=3 if surface in ('08000232','080006C8') else 2 if surface in ('080001F7','08000671','080006FE','080004DA') else 0
        return unreal.load_asset(ROOT+'SteppedFortress/M_Interior'+str(kind))
    names={'080000DF':'M_Stair','08000230':'M_Foundation','080006DE':'M_NativeIron',
           '080004A7':'M_Paving','08000427':'M_Plaque','080001F7':'M_Roof','080006FB':'M_Foundation'}
    return unreal.load_asset(ROOT+('Coastal/'+names[surface] if surface in names else 'Hilltop/M_2'))


def apply():
    current=world()
    if not current:raise RuntimeError('Start PIE at the crowned shrine')
    prepared=getattr(unreal,PREPARED)
    shapes=json.loads(Path(__file__).with_name('sanctuary_crowned_shrine_fit.json').read_text(encoding='ascii'))['shapes']
    restore()
    components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor)
                if TAG not in [str(t) for t in a.tags]
                for c in a.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh]
    anchors=[c for c in components if c.component_has_tag('AcSource_0x01003482')]
    if len(anchors)!=1:raise RuntimeError('Expected one nearby crowned shrine')
    anchor=anchors[0]
    position=anchor.get_world_location()
    sessions=[];setattr(unreal,STATE,sessions)
    try:
        for component in components:
            if component.get_world_location().distance(position)>1:continue
            slots=component.static_mesh.get_editor_property('static_materials')
            shape=None;fit=None
            if component==anchor:
                identity='01003482'
                materials={i:material_for(str(slot.material_slot_name).split('0x')[-1]) for i,slot in enumerate(slots)}
            elif any(str(t).startswith('AcSource_0x') for t in component.component_tags):continue
            else:
                bounds=[xyz(v) for v in component.get_local_bounds()]
                names={str(slot.material_slot_name) for slot in slots}
                matches=[(identity,fit) for identity,fit in shapes.items() if names==set(fit['slots']) and
                         all(abs(a-b)<.5 for row1,row2 in zip(bounds,fit['bounds']) for a,b in zip(row1,row2))]
                if not matches:continue
                if len(matches)!=1:raise RuntimeError('Ambiguous crowned room')
                identity,fit=matches[0];shape=identity
                materials={i:material_for(fit['surfaces'][fit['slots'][str(slot.material_slot_name)]],shape)
                           for i,slot in enumerate(slots)}
            if not all(materials.values()):raise RuntimeError('A shared finish did not load')
            session=DetailSession(dict(component=component.get_path_name(),materials=materials,lod=0),prepared.get(identity,[]))
            session.semantic_identity=identity
            sessions.append(session);session.resume()
        if len(sessions)!=27:raise RuntimeError('Expected exterior plus 26 rooms; got '+str(len(sessions)))
    except Exception:
        restore();raise
    print('CROWNED_APPLIED',len(sessions),'owners')


def status():
    sessions=getattr(unreal,STATE,[])
    return dict(owners=len(sessions),ready=sum(s.status()['ready_for_capture'] for s in sessions),
                batches=sum(len(s.details) for s in sessions),
                errors=[s.status() for s in sessions if s.error or s.state.startswith('suspended')])


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline=enabled;session.settle_frames=0
        if session.tick_handle is not None:session.state='settling'


def camera(bookmark=None):
    sessions=getattr(unreal,STATE,[])
    if not sessions:raise RuntimeError('Apply the shrine preview first')
    if bookmark is None:sessions[0].release_camera()
    else:sessions[0].lock_camera(bookmark)


def hold_camera():
    sessions=getattr(unreal,STATE,[])
    if not sessions:raise RuntimeError('Apply the shrine preview first')
    camera(sessions[0].save_camera())


def review_camera(kind):
    current=world()
    source=next(c for a in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor)
                for c in a.get_components_by_class(unreal.StaticMeshComponent)
                if c.component_has_tag('AcSource_0x01003482'))
    eye,target,fov={
        'exterior':((-2600,3200,1350),(0,0,650),70),
        'gallery':((0,650,420),(0,0,50),95),
    }[kind]
    frame=source.get_world_transform()
    location=unreal.MathLibrary.transform_location(frame,unreal.Vector(*eye))
    aim=unreal.MathLibrary.transform_location(frame,unreal.Vector(*target))
    rotation=unreal.MathLibrary.find_look_at_rotation(location,aim)
    origin=unreal.GameplayStatics.get_world_origin_location(current)
    camera(dict(position_cm=[a+b for a,b in zip(xyz(location),xyz(origin))],
                rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))


if __name__=='__main__':
    action=sys.argv[1] if len(sys.argv)>1 else 'status'
    if action=='prepare':prepare(sys.argv[2])
    elif action=='apply':apply()
    elif action=='restore':restore()
    elif action in ('baseline','replacement'):baseline(action=='baseline')
    elif action=='release':camera()
    elif action=='hold':hold_camera()
    elif action=='view':review_camera(sys.argv[2])
    print('CROWNED_STATUS',status())
