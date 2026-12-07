"""Side-by-side columnar tree audition: apply, camera, release-camera, status, restore.

Uses the shared preview clone/weather helpers; the native instance remains visible
and authoritative. The extra candidate is collisionless and cleans up with PIE.
"""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview

STATE = '_mattekar_columnar_tree_comparison'
MESH = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/temperate-columnar-broadleaf-tree/StaticMeshes/temperate-columnar-broadleaf-tree'


def restore():
    state = getattr(unreal,STATE,None)
    if state:
        unreal.unregister_slate_post_tick_callback(state['tick'])
        state['session'].release_camera()
        if preview.valid(state['clone']):
            state['clone'].get_owner().destroy_actor()
    setattr(unreal,STATE,None)


def tick(_delta):
    state = getattr(unreal,STATE,None)
    if state and (preview.world()!=state['session'].active_world or not preview.valid(state['source'])):
        restore()
    elif state:
        session = state['session']
        for (_, native), wrapper in session.weather_wrappers.items():
            wrapper.set_scalar_parameter_value('CoverageHasHeight',native.get_scalar_parameter_value('CoverageHasHeight'))


def camera(closeup=False):
    state = getattr(unreal,STATE,None)
    if not state:
        raise RuntimeError('Apply the tree comparison first')
    session = state['session']
    manager = unreal.GameplayStatics.get_player_camera_manager(session.active_world,0)
    yaw = manager.get_camera_rotation().yaw
    angle = math.radians(yaw)
    native = state['report']['native_position_cm']
    candidate = state['report']['candidate_position_cm']
    middle = candidate if closeup else [(a+b)*.5 for a,b in zip(native,candidate)]
    if closeup:
        yaw,angle = 126,math.radians(126)
    distance,height,pitch = (1400,520,-8) if closeup else (1900,800,-16)
    position = [middle[0]-math.cos(angle)*distance,middle[1]-math.sin(angle)*distance,middle[2]+height]
    session.state = 'ready'
    session.lock_camera({'position_cm':position,'rotation':[pitch,yaw,0],'fov':65})
    return session.bookmark


def apply():
    world = preview.world()
    if not world:
        raise RuntimeError('Start PIE and stream the columnar tree first')
    session = preview.Session({'source_id':'0x020002F3','mesh':MESH})
    session.active_world = world
    camera = unreal.GameplayStatics.get_player_camera_manager(world,0)
    position = camera.get_camera_location()
    targets = [(source,placements,index) for source,placements,indices in session.find() for index in indices]
    if not targets:
        raise RuntimeError('No native columnar tree is loaded near the player')
    source,placements,index = min(targets,key=lambda item:(item[1][item[2]].translation-position).length())
    if (placements[index].translation-position).length()>4000:
        raise RuntimeError('Move within 40 m of the columnar tree before applying')
    session.prepare([(source,placements,[index])])
    yaw = math.radians(camera.get_camera_rotation().yaw)
    offset = unreal.Vector(-math.sin(yaw)*620,math.cos(yaw)*620,0)
    transform = unreal.Transform()
    transform.translation = placements[index].translation+offset
    transform.rotation = placements[index].rotation
    transform.scale3d = placements[index].scale3d
    shifted = list(placements)
    shifted[index] = transform
    restore()
    clone = session.clone(source,session.mesh,shifted,[index],True)
    clone.set_world_position_offset_disable_distance(15000)
    clone.set_visibility(True)
    clone.get_owner().tags = [preview.TAG,'ColumnarBroadleafComparison']
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    report = dict(native_setup='0x020002F3',native_component=source.get_path_name(),
        native_position_cm=preview.xyz(placements[index].translation+unreal.Vector(origin.x,origin.y,origin.z)),
        candidate_position_cm=preview.xyz(transform.translation+unreal.Vector(origin.x,origin.y,origin.z)),
        mesh=MESH,collision='NoCollision',native_unchanged=True)
    setattr(unreal,STATE,dict(session=session,clone=clone,source=source,report=report,
                              tick=unreal.register_slate_post_tick_callback(tick)))
    return report


if __name__=='__main__':
    action = sys.argv[-1]
    if action=='restore':
        restore()
        result = {'state':'restored'}
    elif action=='apply':
        result = apply()
    elif action=='camera':
        result = camera()
    elif action=='closeup':
        result = camera(True)
    elif action=='release-camera':
        state = getattr(unreal,STATE,None)
        if state:
            state['session'].release_camera()
        result = {'camera':'released'}
    elif action=='status':
        state = getattr(unreal,STATE,None)
        result = state['report'] if state else {'state':'inactive'}
    else:
        raise ValueError('Choose apply, camera, closeup, release-camera, status or restore')
    print('COLUMNAR_TREE_PREVIEW',json.dumps(result))
