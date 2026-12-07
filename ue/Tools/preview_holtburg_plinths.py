"""Fit original plinths and bar baseboards to measured tavern envelopes."""
from pathlib import Path
import runpy
import sys
import unreal


def preview(source):
    state=getattr(unreal,'_holtburg_tavern_trim',None)
    if not state: raise RuntimeError('Apply tavern trim first')
    for actor in state.get('plinth_actors',[]):
        if unreal.SystemLibrary.is_valid(actor): actor.destroy_actor()
        if actor in state['actors']: state['actors'].remove(actor)
    state['plinth_actors']=[]
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    build=runpy.run_path(source)['build']
    regions=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_replacement_pier.py')))['REGIONS']
    def place(data,position,yaw=0):
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in data['vertices']],data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],state['material'], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh: raise RuntimeError('Plinth mesh failed')
        t=unreal.Transform(location=unreal.Vector(position[0]-origin.x,position[1]-origin.y,position[2]-origin.z),rotation=unreal.Rotator(yaw=yaw))
        component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
        if not component: raise RuntimeError('Plinth placement failed')
        actor=component.get_owner(); actor.tags=['HoltburgPlinthAudition']
        state['actors'].append(actor); state['plinth_actors'].append(actor); state['meshes'].append(mesh)
        assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    for low,high,seed in regions:
        place(build(high[0]-low[0],high[1]-low[1],73,seed),(low[0],low[1],9400))
    rail=runpy.run_path(str(Path(source).with_name('joinery.py')))['build']
    # Both sides of each bar partition; closed ends meet the wrapped plinths.
    for x in (3255300,3255750):
        place(rail(800,base_only=True),(x,-3460000,9400),90)
        place(rail(800,base_only=True),(x+50,-3459200,9400),-90)
    # Rear-room dividing wall: join the existing wrapped pier bases on both
    # faces, without carrying moulding through either adjacent opening.
    place(rail(400,base_only=True),(3255350,-3460050,9400))
    place(rail(400,base_only=True),(3255750,-3460100,9400),180)
    print('TAVERN_PLINTHS',len(state['plinth_actors']),'pieces: six wrapped bases and six wall/bar runs, NoCollision')


if __name__=='__main__': preview(sys.argv[1])
