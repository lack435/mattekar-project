"""Bounded Life Stone audition: prepare <export-dir> outside PIE, then apply/restore.

Candidate meshes/materials are transient. The original source remains authoritative;
Part03 drives the independent crystal and original interaction/collision are retained.
No asset is saved or added to the product's runtime catalogs by this helper.
"""
from pathlib import Path
import json
import math
import sys
import unreal

ROOT=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None


def make_material(role,textures):
    from lifestone_materials import make_material as build_material
    return build_material(ROOT,role,textures)


def prepare():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before compiling candidate materials')
    if ROOT is None:
        raise RuntimeError('Pass the explicit authored export directory after prepare')
    textures={}
    for name,filename,linear in [('SupportMap','support-color.png',False),
                                ('SupportNormal','support-normal.png',True),
                                ('SupportMetallic','support-metallic.png',True)]:
        path=ROOT/filename
        if not path.exists():
            continue
        image=unreal.RenderingLibrary.import_file_as_texture2d(None,str(path))
        if not image:
            raise RuntimeError('Cannot load candidate map: '+filename)
        if linear:
            image.set_editor_property('srgb',False)
        textures[name]=image
    roles=sorted(p.stem for p in ROOT.glob('*.json')
                 if p.stem in ('crystal','support','recess','vitae','energy') or p.stem.startswith('support_'))
    if 'crystal' not in roles or not any(role.startswith('support') for role in roles):
        raise RuntimeError('Candidate needs separate crystal and supports')
    material_roles={role:'support' if role.startswith('support') else role for role in roles}
    materials={role:make_material(role,textures) for role in set(material_roles.values())}
    meshes={}
    for role in roles:
        material=materials[material_roles[role]]
        data=json.loads((ROOT/(role+'.json')).read_text())
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']],material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot build candidate '+role)
        meshes[role]=mesh
    unreal._grown_lifestone_prepared={'materials':materials,'meshes':meshes,
                                    'textures':textures,'levitation':(ROOT/'energy-motion.hlsl').exists()}
    print('GROWN_LIFESTONE_PREPARED',list(meshes))


def valid(obj):
    try:
        return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):
        return False


def restore():
    state=getattr(unreal,'_grown_lifestone_state',None)
    if not state:
        return
    if state.get('motion_callback'):
        unreal.unregister_slate_post_tick_callback(state['motion_callback'])
        state['motion_callback']=None
    for c in state['added']:
        if valid(c):
            c.destroy_component(c.get_owner())
    for c,v in state['visibility']:
        if valid(c):
            c.set_visibility(v)
    if valid(state['source']):
        for i,m in enumerate(state['materials']):
            state['source'].set_material(i,m)
    if valid(state['owner']):
        state['owner'].set_component_tick_enabled(state['tick'])
    unreal._grown_lifestone_state=None
    print('GROWN_LIFESTONE_RESTORED')


def violet_surge(seconds):
    """A soft attack and settling tail, two seconds out of each 29-second cycle."""
    phase=(seconds+12)%29
    attack=max(0,min(1,phase/.3))
    decay=max(0,min(1,(phase-.35)/1.65))
    return attack*attack*(3-2*attack)*(1-decay*decay*(3-2*decay))


def levitation_pose(seconds):
    """Centimetres/degrees; bounded by 15 cm lift, 5.5 cm drift, 7 deg tilt."""
    surge=violet_surge(seconds)
    # Coupled sine/cosine axes make a slow cone wobble, independent of the spin.
    pitch=4.7*math.sin(seconds*.52)+.8*math.sin(seconds*.16)
    roll=4.7*math.cos(seconds*.52)+.8*math.cos(seconds*.16)
    return (4*math.sin(seconds*.41)+surge*.35*math.sin(seconds*28),
            3*math.sin(seconds*.53+.9)+surge*.3*math.sin(seconds*35+.8),
            11*math.sin(seconds*.62)+3*math.sin(seconds*.97+.6)+surge*.65*math.sin(seconds*25),
            pitch+surge*math.sin(seconds*21),roll+surge*.7*math.sin(seconds*27+.4))


def heart_light_lumens(phase,surge):
    """Daylight-visible blue spill using the material's gather/reveal/release timing."""
    def smooth(start,end,value):
        t=max(0,min(1,(value-start)/(end-start)))
        return t*t*(3-2*t)
    gather=smooth(0,.38,phase)*(1-smooth(.38,.53,phase))
    reveal=smooth(.36,.46,phase)*(1-smooth(.56,.70,phase))
    release=smooth(.56,.59,phase)*(1-smooth(.62,.90,phase))
    return 24000+10000*gather-8000*reveal+64000*release+16000*surge


def start_levitation(state,world,crystal,energy,light,ground_light):
    material=energy.create_dynamic_material_instance(0)
    crystal_material=crystal.create_dynamic_material_instance(0)
    state['energy_material']=material
    state['crystal_material']=crystal_material
    state['light']=light
    state['ground_light']=ground_light
    def tick(_delta):
        if not valid(world) or not valid(crystal) or not valid(state['source']):
            if state.get('motion_callback'):
                unreal.unregister_slate_post_tick_callback(state['motion_callback'])
            state['motion_callback']=None
            return
        seconds=unreal.GameplayStatics.get_time_seconds(world)
        surge=violet_surge(seconds)
        x,y,z,pitch,roll=levitation_pose(seconds)
        bone=state['source'].get_bone_transform('Part03')
        spin=bone.rotation.rotator()
        rotation=unreal.MathLibrary.compose_rotators(spin,unreal.Rotator(pitch=pitch,yaw=0,roll=roll))
        crystal.set_world_location_and_rotation(bone.translation+unreal.Vector(x,y,z),rotation,False,False)
        state['motion_time']=seconds
        state['motion_bone']=bone
        state['violet_surge']=surge
        crystal_material.set_scalar_parameter_value('VioletSurge',surge)
        phase=(seconds/9.6)%1
        state['heart_phase']=phase
        crystal_material.set_scalar_parameter_value('HeartPhase',phase)
        material.set_scalar_parameter_value('HeartPhase',phase)
        heart=crystal.get_world_transform().transform_location(unreal.Vector(0,0,45))
        local=energy.get_world_transform().inverse_transform_location(heart)-unreal.Vector(0,0,245)
        material.set_vector_parameter_value('HeartOffset',unreal.LinearColor(local.x,local.y,local.z,0))
        power=heart_light_lumens(phase,surge)
        light.set_world_location(heart-unreal.Vector(0,0,60),False,False)
        light.set_intensity(power*.045)
        # Put the downward emitter below the lowest moving crystal surface.
        # The strong ground wash cannot illuminate and flatten its upper facets.
        ground_light.set_world_location(heart-unreal.Vector(0,0,170),False,False)
        ground_light.set_intensity(power*.25)
    tick(0)
    state['motion_callback']=unreal.register_slate_post_tick_callback(tick)


def apply():
    from editor_toolset.toolsets.actor import ActorTools
    prepared=getattr(unreal,'_grown_lifestone_prepared',None)
    if not prepared:
        raise RuntimeError('Prepare the candidate outside PIE first')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    target=unreal.Vector(3252933.04-origin.x,-3457179.74-origin.y,9400-origin.z)
    actors=[a for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.SkeletalMeshActor)
            if (a.get_actor_location()-target).length()<30]
    if len(actors)!=1:
        raise RuntimeError('Expected exactly one Holtburg Life Stone')
    restore()
    actor=actors[0]
    source=actor.get_component_by_class(unreal.SkeletalMeshComponent)
    components=actor.get_components_by_class(unreal.ActorComponent)
    owner=next(c for c in components if c.get_class().get_name()=='AcHoltburgLifeStoneComponent')
    hidden=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/LifeStone/M_HiddenSupports')
    state={'source':source,'owner':owner,'tick':owner.is_component_tick_enabled(),
           'materials':[source.get_material(i) for i in range(2)],'visibility':[],'added':[]}
    unreal._grown_lifestone_state=state
    owner.set_component_tick_enabled(False)
    for c in components:
        if c.get_name() in ('LifeStoneSupports','LifeStoneGlow','LifeStoneGroundGlow') or \
                'MattekarLifeStone' in [str(tag) for tag in c.get_editor_property('component_tags')]:
            state['visibility'].append((c,c.is_visible()))
            c.set_visibility(False)
    for i in range(2):
        source.set_material(i,hidden)
    parts={}
    for role,mesh in prepared['meshes'].items():
        c=ActorTools.add_component(actor,unreal.StaticMeshComponent.static_class(),'GrownLifeStone_'+role)
        state['added'].append(c)
        parts[role]=c
        c.set_mobility(unreal.ComponentMobility.MOVABLE)
        c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        c.set_editor_property('generate_overlap_events',False)
        c.set_static_mesh(mesh)
        if role=='energy':
            c.set_cast_shadow(False)
            c.set_editor_property('bounds_scale',1.5)
        if role=='crystal' and not prepared['levitation']:
            c.attach_to_component(source,'Part03',unreal.AttachmentRule.SNAP_TO_TARGET,
                unreal.AttachmentRule.SNAP_TO_TARGET,unreal.AttachmentRule.KEEP_WORLD,False)
        else:
            c.attach_to_component(source,'',unreal.AttachmentRule.SNAP_TO_TARGET,
                unreal.AttachmentRule.SNAP_TO_TARGET,unreal.AttachmentRule.KEEP_WORLD,False)
    light=ActorTools.add_component(actor,unreal.PointLightComponent.static_class(),'GrownLifeStone_Glow')
    state['added'].append(light)
    light.set_mobility(unreal.ComponentMobility.MOVABLE)
    energetic='energy' in prepared['meshes']
    light.set_relative_location(unreal.Vector(0,0,185 if energetic else 145),False,False)
    light.set_light_color(unreal.LinearColor(.018,.22,1,1))
    light.set_intensity_units(unreal.LightUnits.LUMENS)
    light.set_intensity(1080 if energetic else 80)
    light.set_editor_property('specular_scale',0.0)
    light.set_attenuation_radius(480 if energetic else 420)
    light.set_source_radius(40)
    light.set_editor_property('affect_translucent_lighting',False)
    light.set_cast_shadows(False)
    if prepared['levitation']:
        ground_light=ActorTools.add_component(actor,unreal.SpotLightComponent.static_class(),'GrownLifeStone_GroundGlow')
        state['added'].append(ground_light)
        ground_light.set_mobility(unreal.ComponentMobility.MOVABLE)
        ground_light.set_world_rotation(unreal.Rotator(pitch=-90,yaw=0,roll=0),False,False)
        ground_light.set_light_color(unreal.LinearColor(.012,.20,1,1))
        ground_light.set_intensity_units(unreal.LightUnits.LUMENS)
        ground_light.set_intensity(6000)
        ground_light.set_attenuation_radius(700)
        ground_light.set_inner_cone_angle(70)
        ground_light.set_outer_cone_angle(86)
        ground_light.set_source_radius(60)
        ground_light.set_editor_property('specular_scale',0.0)
        ground_light.set_editor_property('affect_translucent_lighting',False)
        ground_light.set_cast_shadows(False)
        start_levitation(state,world,parts['crystal'],parts['energy'],light,ground_light)
    print('GROWN_LIFESTONE_APPLIED',actor.get_name(),'crystal driven by Part03;',
          len(prepared['meshes']),'no-collision parts')


if __name__=='__main__':
    globals()[sys.argv[1] if len(sys.argv)>1 else 'apply']()
