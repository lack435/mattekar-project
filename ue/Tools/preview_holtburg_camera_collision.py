"""Camera-only triangle collision for the local tavern architecture auditions.

Follows the existing preview owners, including replacements and visibility changes.
Each visible audition mesh answers its own camera queries; no hidden copies are made.
Does not change the authoritative client collision or enable UE pawn/physics hits.
"""
import sys
import time
import unreal


def valid(obj):
    try:return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):return False


def audition_actors():
    actors={}
    for name in dir(unreal):
        if not name.startswith(('_tavern_','_holtburg_tavern')):continue
        state=getattr(unreal,name)
        if not isinstance(state,dict):continue
        for actor in state.get('actors',[]):
            if isinstance(actor,unreal.Actor) and valid(actor):actors[actor.get_path_name()]=actor
    return actors.values()


def has_query_triangles(mesh):
    # Transient fast-built meshes keep CPU triangles only when CPU access was set
    # before their build (create_grass_mesh does this); editor assets always do.
    return mesh.get_editor_property('allow_cpu_access') or not mesh.get_path_name().startswith('/Engine/Transient.')


def configure(component):
    mesh=component.static_mesh
    if not has_query_triangles(mesh):
        # Enabling CPU access now would rebuild the live render data and stop it drawing.
        raise RuntimeError('Audition mesh lacks CPU triangles; run repair_holtburg_audition_render_meshes.py: '+mesh.get_path_name())
    body=mesh.get_editor_property('body_setup')
    if not body:raise RuntimeError('Missing collision body: '+mesh.get_path_name())
    body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property('double_sided_geometry',True)
    component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    component.set_collision_object_type(unreal.CollisionChannel.ECC_WORLD_STATIC)
    component.set_collision_response_to_all_channels(unreal.CollisionResponseType.ECR_IGNORE)
    component.set_collision_response_to_channel(unreal.CollisionChannel.ECC_CAMERA,unreal.CollisionResponseType.ECR_BLOCK)
    component.set_editor_property('generate_overlap_events',False)


def disable(component):
    if valid(component):
        component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        component.get_owner().set_actor_enable_collision(False)


def restore():
    state=getattr(unreal,'_tavern_camera_collision',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    for c,mesh in state.get('components',{}).values():disable(c)
    unreal._tavern_camera_collision=None


def install():
    restore()
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not patch:raise RuntimeError('Apply tavern material audition first')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    state=dict(patch=patch,components={},tick=None,next_scan=0,restore=restore)
    unreal._tavern_camera_collision=state
    def scan():
        live={}
        for actor in audition_actors():
            for c in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not c.static_mesh:continue
                key=c.get_path_name()
                if state['components'].get(key)!=(c,c.static_mesh):configure(c)
                live[key]=(c,c.static_mesh)
        for key,(c,mesh) in state['components'].items():
            if key not in live or live[key][0]!=c:disable(c)
        state['components']=live;state['next_scan']=time.monotonic()+.5
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
            restore();return
        if time.monotonic()>=state['next_scan']:
            # A refused mesh would otherwise raise on every tick; report it once.
            try:scan()
            except Exception:restore();raise
        live=[(c,not c.get_owner().hidden and c.is_visible()) for c,mesh in state['components'].values() if valid(c)]
        # Actor collision gates every component on it: enable it while any is shown,
        # and before the components, so they create their query bodies.
        actors={}
        for c,enabled in live:actors[c.get_owner()]=actors.get(c.get_owner(),False) or enabled
        for actor,enabled in actors.items():actor.set_actor_enable_collision(enabled)
        for c,enabled in live:
            wanted=unreal.CollisionEnabled.QUERY_ONLY if enabled else unreal.CollisionEnabled.NO_COLLISION
            if c.get_collision_enabled()!=wanted:c.set_collision_enabled(wanted)
    try:
        scan();tick(0)
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_CAMERA_COLLISION',len(state['components']),'components; camera only, follows visibility')
    except Exception:restore();raise


if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    else:install()
