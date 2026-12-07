"""Bounded saved-only Yanshi review cameras; always finish with release."""
import json
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from manifest_io import write_json_atomic

VIEWS=dict(hall=((200,400,350),(-350,-300,270)),hall_stair=((-100,-150,340),(-425,-425,160)),
    gallery=((400,350,650),(-100,-350,690)),loft_stair=((350,-400,650),(0,-420,800)),
    loft=((300,250,920),(0,-450,850)),cellar=((0,0,-40),(500,250,-230)),
    exterior=((2100,2800,1850),(0,0,1450)),far=((4000,5200,2600),(0,0,1450)))


def review(view):
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start Play at Yanshi first')
    if view=='release':
        unreal.SystemLibrary.execute_console_command(world,'ac.Cine.Stop');return
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    offset=unreal.Vector(origin.x,origin.y,origin.z)
    source=next(c for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
        for c in actor.get_components_by_class(unreal.StaticMeshComponent)
        if c.component_has_tag('AcSource_0x01002E64') and
        (c.get_world_location()+offset-unreal.Vector(3464400,-2161200,4800)).length()<1)
    a,b=[source.get_world_transform().transform_location(unreal.Vector(*point))+offset for point in VIEWS[view]]
    rotation=unreal.MathLibrary.find_look_at_rotation(a,b)
    path=Path(unreal.Paths.project_saved_dir()).resolve()/'ArtPreview/pagoda_saved_review.json'
    path.parent.mkdir(parents=True,exist_ok=True)
    write_json_atomic(path,dict(version=1,move='keyframes',anchor=dict(kind='world'),keyframes=[dict(
        t=0,camera_absolute_cm=list(a.to_tuple()),rotation_pitch_yaw_roll=[rotation.pitch,rotation.yaw,rotation.roll],
        fov_degrees=60 if view in ('exterior','far') else 85)]))
    unreal.SystemLibrary.execute_console_command(world,'ac.Cine.Play "'+str(path)+'"')


if __name__=='__main__':review(sys.argv[1] if len(sys.argv)>1 else 'release')
