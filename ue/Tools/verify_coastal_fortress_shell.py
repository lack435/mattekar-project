"""Inspect the saved coastal notch repair at 0F33, retaining normal play state."""
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import ROOT,payload


def owners():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE at the coastal fortress')
    found=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview is active')
        for source in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not source.component_has_tag('AcSource_0x01003369'):
                continue
            pieces=[c for c in actor.get_components_by_class(unreal.StaticMeshComponent)
                    if c.get_attach_parent()==source and c.static_mesh and
                    c.static_mesh.get_path_name().split('.')[0]==ROOT+'Coastal/SM_sanctuary']
            if len(pieces)!=1:
                raise RuntimeError('Expected one saved sanctuary shell per native owner')
            found.append((source,pieces[0]))
    if len(found)!=1:
        raise RuntimeError('Wait for the coastal fortress owner: '+str(len(found)))
    return world,found[0]


def camera(side):
    world,(source,piece)=owners()
    transform=source.get_world_transform()
    sign=-1 if side.endswith('left') else 1
    field_of_view=65
    if side.startswith('close-'):
        # Reproduce the user's grazing angle, then mirror it for the other notch.
        local_eye=unreal.Vector(sign*839.455991,-31.545232,1608.558662)
        pitch=math.radians(-14.509997);yaw=math.radians(40.871262)
        direction=unreal.Vector(sign*math.cos(yaw)*math.cos(pitch),
                               math.sin(yaw)*math.cos(pitch),math.sin(pitch))
        eye=transform.transform_location(local_eye)
        target=transform.transform_location(local_eye+direction*500)
        field_of_view=105
    else:
        eye=transform.transform_location(unreal.Vector(sign*1450,-650,1500))
        target=transform.transform_location(unreal.Vector(sign*850,-20,1450))
    rotation=unreal.MathLibrary.find_look_at_rotation(eye,target)
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    path=Path(unreal.Paths.project_saved_dir()).resolve()/('CoastalNotch-'+side+'.json')
    document=dict(version=1,move='keyframes',anchor=dict(kind='world'),keyframes=[dict(
        t=0,camera_absolute_cm=[eye.x+origin.x,eye.y+origin.y,eye.z+origin.z],
        rotation_pitch_yaw_roll=[rotation.pitch,rotation.yaw,rotation.roll],fov_degrees=field_of_view)])
    from manifest_io import write_json_atomic
    write_json_atomic(path,document,encoding='ascii',allow_nan=False)
    unreal.SystemLibrary.execute_console_command(world,'ac.Cine.Play "'+str(path)+'"')
    print('COASTAL_NOTCH_CAMERA',side)


def lod(level):
    world,(source,piece)=owners()
    piece.set_forced_lod_model(level)
    print('COASTAL_NOTCH_LOD',level)


def live(classic=False):
    world,(source,piece)=owners()
    part=payload('Coastal')['sanctuary']
    mesh=piece.static_mesh
    counts=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
    if counts!=expected or any(mesh.get_num_sections(i)!=1 for i in range(4)):
        raise RuntimeError('Saved coastal shell LODs differ from the payload')
    if mesh.get_material(0).get_path_name().split('.')[0]!=part['material']:
        raise RuntimeError('Accepted saved stone finish changed')
    if not source.is_visible() or piece.is_visible()==classic:
        raise RuntimeError('Incorrect rendition visibility')
    if source.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
        raise RuntimeError('Native collision changed')
    if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
        raise RuntimeError('Authored shell acquired gameplay collision')
    if not piece.get_world_transform().equals(source.get_world_transform()):
        raise RuntimeError('Saved shell moved out of the native frame')
    if piece.get_editor_property('forced_lod_model')!=0:
        raise RuntimeError('Restore automatic LODs before the live check')
    if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Incorrect camera collision LOD')
    print('COASTAL_NOTCH_LIVE_PASS','Classic' if classic else 'Remastered',counts,
          'saved stone; native frame/collision; automatic LODs; no preview')


if __name__=='__main__':
    action=sys.argv[1] if len(sys.argv)>1 else 'live'
    if action in ('left','right','close-left','close-right'):
        camera(action)
    elif action.startswith('lod'):
        lod(int(action[3:])+1)
    elif action in ('auto','restore'):
        lod(0)
        if action=='restore':
            world,_=owners()
            unreal.SystemLibrary.execute_console_command(world,'ac.Cine.Stop')
    else:
        live(action=='classic')
