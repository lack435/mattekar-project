"""Bounded reversible infill and bracing for the two main-room gables."""
import runpy
import sys
import unreal


def restore():
    s=getattr(unreal,'_tavern_inner_gables',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    for a in s['actors']:
        if unreal.SystemLibrary.is_valid(a):a.destroy_actor()
    unreal._tavern_inner_gables=None


def preview(source):
    restore()
    patch=unreal._holtburg_tavern_patch;entry=unreal._tavern_entry
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    owners=[]
    for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            if not c.static_mesh:continue
            p,_,_=unreal.SystemLibrary.get_component_bounds(c)
            if abs(p.y+o.y+3459600)<3 and abs(p.z+o.z-9850)<3 and min(abs(p.x+o.x-3254950),abs(p.x+o.x-3256200))<3:owners.append(c)
    if len(owners)!=2:raise RuntimeError('Both side-bay owners must be loaded')
    owners.sort(key=lambda c:unreal.SystemLibrary.get_component_bounds(c)[0].x,reverse=True)
    s=dict(patch=patch,actors=[],meshes=[],tick=None,restore=restore)
    unreal._tavern_inner_gables=s
    try:
        parts=runpy.run_path(source)['build'](900,585)
        for role,data in parts.items():
            mat=entry['materials'][0 if role=='plaster' else 1]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in data['vertices']],data['triangles'],[unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Gable mesh failed')
            s['meshes'].append(mesh)
            for x,y,yaw in ((3256598,-3459150,-90),(3254602,-3460050,90)):
                t=unreal.Transform(location=unreal.Vector(x-o.x,y-o.y,9715-o.z),rotation=unreal.Rotator(yaw=yaw))
                c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
                if not c:raise RuntimeError('Gable preview failed')
                actor=c.get_owner();actor.tags=['TavernInnerGableAudition'];s['actors'].append(actor)
                if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Gable collision')
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            for i,a in enumerate(s['actors']):
                owner=owners[i%2]
                a.set_actor_hidden_in_game(not unreal.SystemLibrary.is_valid(owner) or not owner.is_visible())
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_INNER_GABLES two plaster panels, seated oak framing; NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
