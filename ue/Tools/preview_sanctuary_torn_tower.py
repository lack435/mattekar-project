"""Reversible six-owner torn Sanctuary tower audition; no permanent route."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG,valid,world,xyz
from import_sanctuary_tapered_pillars import make_finish
from import_trader_shack import create_mesh
from preview_sanctuary_watchtower import TowerSession,batches

OWNERS = {'01003931','01003932','01003933','0100361B','0100361C','0100361D'}
STATE = '_sanctuary_torn_tower_sessions'
PREPARED = '_sanctuary_torn_tower_meshes'


def rock_texture(path):
    if not path.is_file():
        return None
    task = unreal.AssetImportTask()
    for key,value in dict(filename=str(path),destination_path='/Game/_LocalArtAuditions/TornSanctuary',
                          destination_name='T_RockBase',automated=True,replace_existing=True,save=False).items():
        task.set_editor_property(key,value)
    task.set_editor_property('factory',unreal.TextureFactory())
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset('/Game/_LocalArtAuditions/TornSanctuary/T_RockBase')
    if not texture:
        raise RuntimeError('Cannot import the authored torn-rock texture')
    for key,value in dict(srgb=True,compression_settings=unreal.TextureCompressionSettings.TC_DEFAULT,
                          address_x=unreal.TextureAddress.TA_WRAP,address_y=unreal.TextureAddress.TA_WRAP,
                          never_stream=True,mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SHARPEN4).items():
        texture.set_editor_property(key,value)
    return texture


def prepare(path,level=0):
    if world():
        raise RuntimeError('Stop PIE before preparing the torn tower')
    path = Path(path)
    document = json.loads(path.read_bytes())
    if document['schema']!='mattekar.sanctuary-torn-tower.study.v1':
        raise ValueError('Expected the original authored torn tower study')
    rough = make_finish(path.with_name('stone.hlsl'),rock_texture(path.with_name('rock_base.png')))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(rough)
    if errors:
        raise RuntimeError('; '.join(errors))
    result = {}
    for part in document['levels'][level].values():
        material = rough if part['material']=='torn-rock' else unreal.load_asset(part['material'])
        if not material:
            raise RuntimeError('Missing accepted Sanctuary finish: '+part['material'])
        result.setdefault(part['owner'],[]).extend(create_mesh(chunk,material,'') for chunk in batches(part['geometry']))
    if set(result)!=OWNERS:
        raise RuntimeError('The six native owners must be prepared together')
    setattr(unreal,PREPARED,result)
    print('TORN_TOWER_PREPARED',{owner:len(meshes) for owner,meshes in result.items()})


def restore():
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    current,prepared = world(),getattr(unreal,PREPARED,{})
    if not current or set(prepared)!=OWNERS:
        raise RuntimeError('Prepare all six owners outside PIE, then return to 45F2')
    restore()
    sources = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            for identity in OWNERS:
                if component.component_has_tag('AcSource_0x'+identity):
                    if identity in sources:
                        raise RuntimeError('Ambiguous native tower placement '+identity)
                    sources[identity] = component
    if set(sources)!=OWNERS:
        raise RuntimeError('All six native tower pieces must be streamed: '+str(set(sources)))
    origin = xyz(unreal.GameplayStatics.get_world_origin_location(current))
    sessions = []
    setattr(unreal,STATE,sessions)
    try:
        for identity,source in sources.items():
            meshes = prepared[identity]
            if not meshes or not all(valid(mesh) for mesh in meshes):
                raise RuntimeError('A prepared tower mesh expired')
            at = [a+b for a,b in zip(xyz(source.get_world_location()),origin)]
            session = TowerSession(dict(source_id='0x'+identity,at=at,mesh=meshes[0]),meshes)
            session.semantic_identity = identity
            sessions.append(session)
            session.resume()
    except Exception:
        restore()
        raise
    print('TORN_TOWER_APPLIED',len(sessions),'native owners')


def status():
    sessions = getattr(unreal,STATE,[])
    return dict(owners=len(sessions),ready=sum(session.status()['ready_for_capture'] for session in sessions),
                states={session.semantic_identity:session.status() for session in sessions})


def baseline(enabled=True):
    for session in getattr(unreal,STATE,[]):
        session.baseline = enabled
        session.settle_frames = 0
        if session.tick_handle is not None:
            session.state = 'settling'


def camera(kind=None):
    sessions = getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the tower preview before selecting a view')
    if kind is None:
        sessions[0].release_camera()
        return
    center = next(session.pairs[0]['source'] for session in sessions if session.semantic_identity=='01003933')
    eye,target,fov = {'overview':((13000,-20500,7500),(0,0,5700),70),
                      'portal':((15,1750,180),(15,870,200),75),
                      'portal-side':((-1500,1600,650),(15,930,550),70),
                      'contact':((-1550,1900,230),(-520,890,160),75),
                      'seal':((15,1950,430),(15,990,490),65),
                      'right-join':((3000,3300,2800),(1050,0,2900),65),
                      'left-join':((-3000,3300,2800),(-1050,0,2900),65),
                      'rock-close':((4400,2200,4200),(3650,500,4400),65),
                      'break':((-5400,4500,3500),(-3600,0,4600),75),
                      'body':((2900,4200,2200),(0,0,2000),75),
                      'upper':((3300,4000,9500),(0,0,8500),75)}[kind]
    frame = center.get_world_transform()
    location = unreal.MathLibrary.transform_location(frame,unreal.Vector(*eye))
    aim = unreal.MathLibrary.transform_location(frame,unreal.Vector(*target))
    rotation = unreal.MathLibrary.find_look_at_rotation(location,aim)
    origin = unreal.GameplayStatics.get_world_origin_location(world())
    sessions[0].lock_camera(dict(position_cm=[a+b for a,b in zip(xyz(location),xyz(origin))],
                                rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))


if __name__=='__main__':
    action = sys.argv[1] if len(sys.argv)>1 else 'status'
    if action=='prepare':
        prepare(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    elif action in ('baseline','replacement'):
        baseline(action=='baseline')
    elif action=='view':
        camera(sys.argv[2])
    elif action=='release':
        camera()
    else:
        {'apply':apply,'restore':restore,'status':lambda:None}[action]()
    report = status()
    print('TORN_TOWER_STATUS',report['owners'],'owners;',report['ready'],'ready;',
          {identity:(row['state'],row['error']) for identity,row in report['states'].items()})
