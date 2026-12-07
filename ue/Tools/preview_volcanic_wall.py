"""Editor-only wall audition. Prepare outside PIE; align after PIE starts. Never save the level."""

import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from manifest_io import write_json_atomic

TAG = 'MattekarVolcanicWallPreview'
SAVED = Path(unreal.Paths.project_saved_dir())


def apply_transform(actor, row, origin):
    location = unreal.Vector(*(row['position'][i]-origin[i] for i in range(3)))
    tilt = unreal.Rotator(pitch=row['pitch'], yaw=0, roll=row['roll']).quaternion()
    yaw = unreal.Rotator(pitch=0, yaw=row['yaw'], roll=0).quaternion()
    rotation = (tilt*yaw).rotator()
    actor.set_actor_location_and_rotation(location,rotation,False,True)
    actor.set_actor_scale3d(unreal.Vector(*row['scale']))


def terrain_materials(world, origin, words):
    """Find the live block material without modifying its parameters."""
    materials = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            continue
        location = actor.get_actor_location()
        x,y = location.x+origin[0],-(location.y+origin[1])
        bx,by = round(x/19200),round(y/19200)
        word = bx*256+by
        if word not in words or abs(x-bx*19200)>1 or abs(y-by*19200)>1:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            material = component.get_material(0)
            if isinstance(material,unreal.MaterialInstanceDynamic) and material.get_texture_parameter_value('ControlIdx'):
                materials[word] = material
    return materials


def clear():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if world:
        raise RuntimeError('Stop PIE before changing the editor wall audition')
    subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    for actor in subsystem.get_all_level_actors():
        if TAG in [str(tag) for tag in actor.tags]:
            subsystem.destroy_actor(actor)
    unreal.log('[wall-preview] cleared editor audition actors')


def prepare():
    clear()
    subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    meshes = {name:unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFracture'+name.title())
              for name in ('shelf','split','ribbon','crown')}
    if not all(meshes.values()):
        raise RuntimeError('A promoted volcanic relief mesh is unavailable')
    rows = json.loads((SAVED/'VolcanicWallPreview.json').read_text())['placements']
    origin_path = SAVED/'VolcanicWallOrigin.json'
    origin = json.loads(origin_path.read_text()) if origin_path.exists() else [0,0,0]
    for i,row in enumerate(rows):
        actor = subsystem.spawn_actor_from_class(unreal.StaticMeshActor,unreal.Vector(),transient=False)
        actor.set_actor_label(TAG+'_'+str(i))
        actor.tags = [TAG,str(i)]
        component = actor.static_mesh_component
        component.set_mobility(unreal.ComponentMobility.MOVABLE)
        component.set_static_mesh(meshes[row['asset']])
        # Keep the default mesh material out of PIE until its terrain binding exists.
        actor.set_actor_hidden_in_game(True)
        component.set_collision_profile_name('NoCollision')
        component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        component.set_editor_property('generate_overlap_events',False)
        actor.set_actor_enable_collision(False)
        apply_transform(actor,row,origin)
    camera = subsystem.spawn_actor_from_class(unreal.CameraActor,unreal.Vector(),transient=False)
    camera.tags = [TAG,'camera']
    camera.set_actor_label(TAG+'_InspectionCamera')
    camera.camera_component.set_field_of_view(75)
    unreal.log(f'[wall-preview] prepared {len(rows)} collisionless shelves')


def align():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before aligning the wall audition')
    mpc = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWorld')
    value = unreal.MaterialLibrary.get_vector_parameter_value(world,mpc,'WorldOriginCm')
    origin = [value.r,value.g,value.b]
    write_json_atomic(SAVED/'VolcanicWallOrigin.json', origin, encoding='ascii')
    rows = json.loads((SAVED/'VolcanicWallPreview.json').read_text())['placements']
    actors = unreal.GameplayStatics.get_all_actors_with_tag(world,TAG)
    materials = terrain_materials(world,origin,{row['landblock'] for row in rows})
    missing = {row['landblock'] for row in rows}-materials.keys()
    if missing:
        raise RuntimeError('Wall terrain materials have not streamed: '+str(sorted(missing)))
    for actor in actors:
        if str(actor.tags[1]) == 'camera':
            actor.set_actor_location_and_rotation(
                unreal.Vector(3557800-origin[0],-4625500-origin[1],19000-origin[2]),
                unreal.Rotator(pitch=10,yaw=-90,roll=0),False,True)
            continue
        index = int(str(actor.tags[1]))
        apply_transform(actor,rows[index],origin)
        terrain = materials[rows[index]['landblock']]
        instance = actor.static_mesh_component.create_dynamic_material_instance(
            0,terrain.get_editor_property('parent'))
        instance.copy_material_instance_parameters(terrain)
        normal_z = math.cos(math.radians(rows[index]['pitch']))*math.cos(math.radians(rows[index]['roll']))
        instance.set_scalar_parameter_value('VolcanicWallCoverageNormalZ',normal_z)
        actor.static_mesh_component.set_collision_profile_name('NoCollision')
        actor.static_mesh_component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        actor.static_mesh_component.set_editor_property('generate_overlap_events',False)
        actor.set_actor_enable_collision(False)
        actor.set_actor_hidden_in_game(False)
    count = sum(str(actor.tags[1]) != 'camera' for actor in actors)
    unreal.log(f'[wall-preview] aligned {count} shelves using {len(materials)} terrain material sources at {origin}')


def view(detail):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before selecting the inspection camera')
    cameras = unreal.GameplayStatics.get_all_actors_of_class(world,unreal.CameraActor)
    preview = next(actor for actor in cameras if TAG in [str(tag) for tag in actor.tags])
    follow = next(actor for actor in cameras if actor != preview)
    if detail:
        align()
        component = preview.camera_component
        component.set_editor_property('post_process_settings',
            follow.camera_component.get_editor_property('post_process_settings'))
        component.set_editor_property('post_process_blend_weight',1.0)
        component.set_editor_property('constrain_aspect_ratio',False)
    controller = unreal.GameplayStatics.get_player_controller(world,0)
    controller.set_view_target_with_blend(preview if detail else follow,0)
    unreal.log('[wall-preview] camera: '+('detail' if detail else 'follow'))


if len(sys.argv)>1 and sys.argv[1] == 'clear':
    clear()
elif len(sys.argv)>1 and sys.argv[1] in ('detail','follow'):
    view(sys.argv[1] == 'detail')
elif unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
    align()
else:
    prepare()
