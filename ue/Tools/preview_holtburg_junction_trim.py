"""Reversible oak caps and upper wall plates in the tavern's two side bays."""
import math
import runpy
import sys
import unreal


def restore():
    state=getattr(unreal,'_tavern_junction_trim',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    for a in state['actors']:
        if unreal.SystemLibrary.is_valid(a):a.destroy_actor()
    unreal._tavern_junction_trim=None


def preview(source):
    restore()
    patch=unreal._holtburg_tavern_patch
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    build=runpy.run_path(source)['build']
    # Measured wall planes and opening clearance; these are placement only.
    # Counter-clockwise wall runs keep the profile on the room-facing side.
    runs=[((6600,-10050),(6600,-9150),[(0,355),(545,900)]),
          ((4600,-9150),(4600,-10050),[(0,355),(545,900)]),
          ((5800,-10050),(6600,-10050),[(190,330),(680,800)]),
          ((5300,-9150),(4600,-9150),[(190,290),(640,700)])]
    state=dict(patch=patch,actors=[],meshes=[],tick=None,restore=restore)
    unreal._tavern_junction_trim=state
    try:
        for run,(a,b,low) in enumerate(runs):
            dx,dy=b[0]-a[0],b[1]-a[1];length=math.hypot(dx,dy);tx,ty=dx/length,dy/length
            for upper,segments,z in [(False,low,9472),(True,[(0,length)],9695)]:
                for begin,end in segments:
                    data=build(end-begin,upper=upper,
                        start_miter=1 if run<2 and begin==0 else 0,
                        end_miter=1 if run>=2 and end==length else 0)
                    verts=[unreal.Vector((begin+x)*tx-y*ty,(begin+x)*ty+y*tx,h) for x,y,h in data['vertices']]
                    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(verts,data['triangles'],
                        [unreal.LinearColor(*c) for c in data['colors']],
                        [unreal.Vector2D(*uv) for uv in data['uvs']],patch['materials'][7], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
                    if not mesh:raise RuntimeError('Trim mesh creation failed')
                    transform=unreal.Transform(location=unreal.Vector(3250000+a[0]-o.x,-3450000+a[1]-o.y,z-o.z))
                    c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[transform])
                    if not c:raise RuntimeError('Trim placement failed')
                    if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Trim collision')
                    actor=c.get_owner();actor.tags=['TavernJunctionTrimAudition']
                    state['actors'].append(actor);state['meshes'].append(mesh)
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            enabled=any(unreal.SystemLibrary.is_valid(c) and c.is_visible() for c,slot,old,new in patch['originals'])
            for actor in state['actors']:actor.set_actor_hidden_in_game(not enabled)
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_JUNCTION_TRIM',len(state['actors']),'pieces; NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
