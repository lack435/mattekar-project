"""Reversible authored rear-room ceiling header."""
import runpy
import inspect
import sys
import unreal


def restore():
    state=getattr(unreal,'_tavern_beams',None)
    if not state: return
    if state['tick'] is not None: unreal.unregister_slate_post_tick_callback(state['tick'])
    for a in state['actors']:
        if unreal.SystemLibrary.is_valid(a): a.destroy_actor()
    unreal._tavern_beams=None


def preview(source):
    restore()
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not patch: raise RuntimeError('Apply the tavern materials first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    build=runpy.run_path(source)['build']
    # Align the new header joints to the two existing bar supports. Older
    # authored studies retain their own historical three-part layout.
    # Seat both ends at the side-wall plates. Offset the local joints by the
    # added west-end length so the collars remain on their existing supports.
    data=build(2000,joints=(700,1150)) if 'joints' in inspect.signature(build).parameters else build(2000)
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']],patch['materials'][7], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh: raise RuntimeError('Beam mesh creation failed')
    # The source header's front plane is at Y=-3460050. Place the authored
    # facing just in front, not inside the existing timber volume.
    t=unreal.Transform(location=unreal.Vector(3254600-o.x,-3460048-o.y,9710-o.z))
    component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
    if not component: raise RuntimeError('Beam instance failed')
    actor=component.get_owner(); actor.tags=['HoltburgTavernBeamAudition']
    state=dict(actors=[actor],mesh=mesh,patch=patch,tick=None,restore=restore)
    unreal._tavern_beams=state
    if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
        restore(); raise RuntimeError('Beam must have no collision')
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
            restore(); return
        enabled=any(unreal.SystemLibrary.is_valid(c) and c.is_visible() for c,slot,old,new in patch['originals'])
        actor.set_actor_hidden_in_game(not enabled)
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    print('TAVERN_BEAMS 3 timber sections, 2 collars, NoCollision')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
