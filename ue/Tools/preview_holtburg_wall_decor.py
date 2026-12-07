"""Reversible local PIE wall-art audition. Explicit authored directory or restore.

This editor preview imports unsaved textures/materials, adds NoCollision meshes,
and retires on room unload or PIE exit. It is not a production startup path.
"""
from pathlib import Path
import math
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_wall_decor_placement import PLACEMENTS, PLACEMENT_ASSETS, ROOM_CENTER, ROOM_CENTERS


def valid(obj):
    try:return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):return False


def restore():
    state=getattr(unreal,'_holtburg_wall_decor',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor):actor.destroy_actor()
    unreal._holtburg_wall_decor=None
    print('WALL_DECOR_RESTORED',len(state['actors']))


from wall_decor_material import material


def preview(source):
    source=Path(source).resolve()
    kit=runpy.run_path(str(source/'kit.py'))
    kit['validate']()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE and load the tavern first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    # Scene exposure is the native day/night blend. Weather adds no offset indoors.
    exposure_volume=next(v for v in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.PostProcessVolume)
                         if v.get_editor_property('priority')==20000)
    room_owners={}
    centers=set(ROOM_CENTERS.values())|{ROOM_CENTER}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for c in actor.get_components_by_class(unreal.StaticMeshComponent):
            center,_,_=unreal.SystemLibrary.get_component_bounds(c)
            for target in centers:
                if all(abs(a-b)<3 for a,b in zip((center.x+origin.x,center.y+origin.y,center.z+origin.z),target)):
                    room_owners[target]=c
        if len(room_owners)==len(centers):break
    if len(room_owners)!=len(centers):raise RuntimeError('A decorated tavern room is not loaded')
    textures={}
    for name,spec in kit['SPECS'].items():
        if 'image' not in spec:continue
        path=source/'artwork'/spec['image']
        if not path.is_file():raise RuntimeError('Missing authored artwork: '+str(path))
        tex=unreal.RenderingLibrary.import_file_as_texture2d(world,str(path))
        if not tex:raise RuntimeError('Could not import '+str(path))
        textures[name]=tex
    restore()
    state=dict(actors=[],components=[],meshes=[],textures=textures,materials={},tick=None,owners=room_owners,bindings=[],world=world,
               source=str(source),restore=restore,mirrors=[],lights=[],flicker_frame=0,flicker_settings=None,light_visible={},exposure_volume=exposure_volume)
    unreal._holtburg_wall_decor=state
    try:
        mats={name:material(tex) for name,tex in textures.items()}
        mats.update({role:material(role=role) for role in ('wood','iron')})
        mats.update({role:material(role=role,tint=tint) for role,tint in kit['COLORS'].items()})
        state['materials']=mats
        total=0
        state['mounts']={}
        for name,(position,yaw) in PLACEMENTS.items():
            asset=PLACEMENT_ASSETS.get(name,name)
            owner=room_owners[ROOM_CENTERS.get(name,ROOM_CENTER)]
            pieces=kit['build'](asset)
            normal=(-math.sin(math.radians(yaw)),math.cos(math.radians(yaw)),0)
            # Resolve the actual wall, then put the rear mounting surface into it
            # by a millimetre. Layers of paper differ by millimetres, not centimetres.
            sample_z=position[2]+kit['SPECS'][asset]['height']*.5
            def raypoint(distance):
                return unreal.Vector(position[0]-origin.x+normal[0]*distance,position[1]-origin.y+normal[1]*distance,sample_z-origin.z)
            hit=unreal.SystemLibrary.line_trace_single(world,raypoint(75),raypoint(-75),unreal.TraceTypeQuery.ECC_CAMERA,True,[],unreal.DrawDebugTrace.NONE,True)
            if not hit:raise RuntimeError('No wall behind '+name)
            surface=hit.to_tuple()[4]
            back=min(v[1] for d in pieces.values() for v in d['vertices'])
            gap={'loose_drudge':.14,'loose_heirlooms':.24,'loose_brogord':.34}.get(name,-.1)
            position=(surface.x+origin.x+normal[0]*(gap-back),surface.y+origin.y+normal[1]*(gap-back),position[2])
            state['mounts'][name]=position
            for role,data in pieces.items():
                mat=mats[asset if role=='artwork' else role]
                mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                    [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
                    [unreal.LinearColor(*v) for v in data['colors']],
                    [unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
                if not mesh:raise RuntimeError('Mesh build failed: '+name+' '+role)
                t=unreal.Transform(location=unreal.Vector(position[0]-origin.x,position[1]-origin.y,position[2]-origin.z),
                                   rotation=unreal.Rotator(yaw=yaw))
                c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[t])
                if not c:raise RuntimeError('Placement failed: '+name)
                # Like native small fixture housings, the torch must not swallow its own light.
                if role.startswith('flame') or asset=='torch':c.set_cast_shadow(False)
                actor=c.get_owner();actor.tags=['HoltburgWallDecorAudition',name,role]
                actor.set_actor_label('Tavern wall decor - '+name+' - '+role)
                # Anchor the preview actor to the streamed room while preserving its pose.
                actor.attach_to_actor(owner.get_owner(),unreal.Name('None'),
                    unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,False)
                state['actors'].append(actor);state['components'].append(c);state['meshes'].append(mesh)
                state['bindings'].append((actor,owner));state['mirrors'].append((owner,c))
                if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Wall dressing must not add collision')
                total+=len(data['triangles'])//3
            if asset=='torch':
                # Summon uses UE's local presentation world; no AC gameplay object is created.
                before=set(unreal.GameplayStatics.get_all_actors_of_class(world,unreal.PointLight))
                unreal.SystemLibrary.execute_console_command(world,'summon /Script/Engine.PointLight',unreal.GameplayStatics.get_player_controller(world,0))
                spawned=set(unreal.GameplayStatics.get_all_actors_of_class(world,unreal.PointLight))-before
                if len(spawned)!=1:raise RuntimeError('Could not create torch preview light')
                light_actor=spawned.pop()
                state['actors'].append(light_actor);state['bindings'].append((light_actor,owner))
                light_actor.tags=['HoltburgWallDecorAudition',name+'_light']
                light=light_actor.get_component_by_class(unreal.PointLightComponent)
                light.set_mobility(unreal.ComponentMobility.MOVABLE)
                light_actor.set_actor_location(unreal.Vector(position[0]-origin.x+normal[0]*28,position[1]-origin.y+normal[1]*28,position[2]-origin.z+58),False,True)
                light.set_light_color(unreal.LinearColor(1,.36,.075,1))
                light.set_editor_property('intensity_units',unreal.LightUnits.UNITLESS)
                light.set_editor_property('use_inverse_squared_falloff',False)
                light.set_light_falloff_exponent(1)
                light.set_source_radius(50)
                light.set_attenuation_radius(750)
                light.set_intensity(0) # The first tick applies exposure-compensated intensity.
                light.set_cast_shadows(True)
                light_actor.attach_to_actor(owner.get_owner(),unreal.Name('None'),unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,False)
                state['lights'].append(light)
        rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                       if 'GameInstance_' in r.get_path_name())
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or not all(valid(o) for o in room_owners.values()):
                restore();return
            # Each piece takes its room shell's live interior ambient from the streamer.
            for owner,c in state['mirrors']:
                if valid(c):unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(owner,c)
            enabled=any(
                f.family==unreal.MattekarRenditionFamily.WORLD_ART and
                f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED for f in rendition.get_status_snapshot().families)
            for actor,owner in state['bindings']:
                if valid(actor):actor.set_actor_hidden_in_game(not (enabled and owner.is_visible() and not owner.get_owner().hidden))
            # Match AcSetupLightService::AcFlameFlickerWave and its live controls.
            # This unsaved preview cannot enroll a light in the native setup registry.
            amplitude=max(0,min(1,unreal.SystemLibrary.get_console_variable_float_value('ac.LightFlicker')))
            stride=max(1,unreal.SystemLibrary.get_console_variable_int_value('ac.LightFlickerStride'))
            cvar=unreal.SystemLibrary.get_console_variable_float_value
            ev=exposure_volume.settings.auto_exposure_bias
            base_intensity=100*max(0,cvar('ac.LightIntensityScale'))*math.pow(2,-6.2-ev)
            cap=cvar('ac.LightRadiusMaxM')
            radius=(min(7.5,cap) if cap>0 else 7.5)*100*max(.01,cvar('ac.LightRadiusScale'))
            source_radius=cvar('ac.LightSourceRadiusInterior')
            if source_radius<0:source_radius=cvar('ac.LightSourceRadius')
            source_radius=max(0,source_radius)
            falloff=max(.1,cvar('ac.LightFalloffExponent'))
            settings=(amplitude,stride,base_intensity,radius,source_radius,falloff)
            for index,light in enumerate(state['lights']):
                if settings!=state['flicker_settings']:
                    light.set_source_radius(source_radius)
                    light.set_attenuation_radius(radius)
                    light.set_light_falloff_exponent(falloff)
                visible=not light.get_owner().hidden
                changed=settings!=state['flicker_settings'] or (visible and not state['light_visible'].get(index,False))
                if changed or (visible and amplitude>0 and state['flicker_frame']%stride==index%stride):
                    t=unreal.GameplayStatics.get_time_seconds(world)
                    phase=(3.71+index*2.399)%6.28
                    noise=unreal.MathLibrary.perlin_noise1d
                    wave=max(-1,min(1,2.2*(.65*noise(t*1.7+phase)+.35*noise(t*7.3+phase*3.1))))
                    light.set_intensity(base_intensity*(1+amplitude*wave))
                state['light_visible'][index]=visible
            state['flicker_settings']=settings
            state['flicker_frame']+=1
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        tick(0)
        print('WALL_DECOR_APPLIED',len(PLACEMENTS),'pieces',len(state['components']),'mesh components',len(state['lights']),'lights',total,'triangles; NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if len(sys.argv)!=2:raise RuntimeError('Pass authored source directory or restore')
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
