"""Inspect the saved spire collar seating at the 8179 pilot."""
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import TAG
from import_cragstone_structures import ROOT,payload
from manifest_io import write_json_atomic


def owners():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE at the saved Sanctuary spire')
    found=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('A transient art preview is active')
        for source in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not source.component_has_tag('AcSource_0x01000F49'):
                continue
            pieces={c.static_mesh.get_name():c for c in actor.get_components_by_class(unreal.StaticMeshComponent)
                    if c.get_attach_parent()==source and c.static_mesh and
                    c.static_mesh.get_path_name().startswith(ROOT+'Spire/')}
            if set(pieces)!={'SM_sanctuary','SM_backing'}:
                raise RuntimeError('Expected the saved shell and separate backing')
            found.append((source,pieces['SM_sanctuary'],pieces['SM_backing']))
    if len(found)!=1:
        raise RuntimeError('Wait for one saved spire owner: '+str(len(found)))
    return world,found[0]


def camera(side):
    world,(_,shell,_)=owners()
    frame=shell.get_world_transform()
    sign=-1 if side.endswith('left') else 1
    field_of_view=65
    if side.startswith('close-'):
        eye=unreal.Vector(sign*839.455991,-31.545232,1608.558662)
        pitch=math.radians(-14.509997);yaw=math.radians(40.871262)
        direction=unreal.Vector(sign*math.cos(yaw)*math.cos(pitch),
                               math.sin(yaw)*math.cos(pitch),math.sin(pitch))
        target=eye+direction*500;field_of_view=105
    else:
        eye=unreal.Vector(sign*1450,-650,1500);target=unreal.Vector(sign*850,-20,1450)
    eye=frame.transform_location(eye);target=frame.transform_location(target)
    rotation=unreal.MathLibrary.find_look_at_rotation(eye,target)
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    path=Path(unreal.Paths.project_saved_dir()).resolve()/('SpireCollar-'+side+'.json')
    document=dict(version=1,move='keyframes',anchor=dict(kind='world'),keyframes=[dict(
        t=0,camera_absolute_cm=[eye.x+origin.x,eye.y+origin.y,eye.z+origin.z],
        rotation_pitch_yaw_roll=[rotation.pitch,rotation.yaw,rotation.roll],fov_degrees=field_of_view)])
    write_json_atomic(path,document,encoding='ascii',newline='\n',allow_nan=False)
    unreal.SystemLibrary.execute_console_command(world,'ac.Cine.Play "'+str(path)+'"')
    print('SPIRE_COLLAR_CAMERA',side)


def lod(level):
    _,(_,shell,backing)=owners()
    for piece in (shell,backing):
        piece.set_forced_lod_model(level)
    print('SPIRE_COLLAR_LOD',level)


def live(classic=False):
    _,(source,shell,backing)=owners()
    if not source.is_visible() or source.get_collision_enabled()!=unreal.CollisionEnabled.QUERY_ONLY:
        raise RuntimeError('Native source visibility/collision changed')
    parts=payload('Spire')
    for name,piece in (('sanctuary',shell),('backing',backing)):
        part=parts[name];mesh=piece.static_mesh
        expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
        if ([mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]!=expected or
                any(mesh.get_num_sections(i)!=1 for i in range(4))):
            raise RuntimeError('Saved spire LODs differ from the payload: '+name)
        if mesh.get_material(0).get_path_name().split('.')[0]!=part['material']:
            raise RuntimeError('Saved spire finish changed: '+name)
        if piece.is_visible()==classic or piece.get_editor_property('forced_lod_model')!=0:
            raise RuntimeError('Incorrect rendition visibility or forced LOD: '+name)
        if not piece.get_editor_property('relative_location').equals(unreal.Vector(0,0,-1260)):
            raise RuntimeError('Spire detail left its fitted frame')
        rotation=piece.get_editor_property('relative_rotation')
        if (any(abs(angle)>1e-4 for angle in (rotation.pitch,rotation.yaw,rotation.roll)) or
                not piece.get_editor_property('relative_scale3d').equals(unreal.Vector(1,1,1))):
            raise RuntimeError('Spire detail rotation or scale changed')
        if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
            raise RuntimeError('Authored detail acquired gameplay collision')
        if mesh.get_editor_property('lod_for_collision')!=3 or unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)!=3:
            raise RuntimeError('Incorrect saved query LOD')
    print('SPIRE_COLLAR_LIVE_PASS','Classic' if classic else 'Remastered',
          'saved shell/backing; frame/finish/native collision; automatic LODs; no preview')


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
