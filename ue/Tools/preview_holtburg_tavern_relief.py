"""Reversible original board cladding and stone relief; dimensions in cm."""
import json
import math
from pathlib import Path
import runpy
import random
import sys
import unreal


def valid(obj):
    try:
        return unreal.SystemLibrary.is_valid(obj)
    except (TypeError, ReferenceError):
        return False


def restore():
    state=getattr(unreal,'_tavern_relief',None)
    if not state: return
    unreal._tavern_relief=None
    pier=getattr(unreal,'_tavern_pier_replacement',None)
    if pier and pier['relief'] is state: pier['restore'](False)
    edges=getattr(unreal,'_tavern_stone_edges',None)
    if edges and edges['relief'] is state: edges['restore']()
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
        state['tick']=None
    for a in state['actors']:
        if valid(a): a.destroy_actor()


def preview(mesh_path,shader_path):
    restore()
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not patch: raise RuntimeError('Apply the tavern material patch first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    helper=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_tavern_patch.py')))
    materials={family:helper['material'](patch['textures'],shader_path,kind) for kind,family in enumerate(('floor','wall','stone'))}
    state=dict(actors=[],meshes=[],materials=materials,tick=None,restore=restore,patch=patch)
    unreal._tavern_relief=state
    data=json.loads(Path(mesh_path).read_text())
    transforms={key:[] for key in data}
    def place(key,x,y,z,angle=0,sx=1,sy=1,wall=False):
        transforms[key].append(unreal.Transform(location=unreal.Vector(x-origin.x,y-origin.y,z-origin.z),
            rotation=unreal.Rotator(pitch=0,yaw=angle,roll=90 if wall else 0),
            scale=unreal.Vector(sx,sy,-1 if wall else 1)))
    # Flat main floor. Panels stop at the measured building envelope.
    rng=random.Random(419)
    # Grain runs along world X, matching the existing distant rear-room floor.
    row=0; y=-3459150
    while y>-3460050+.01:
        width=min(rng.uniform(21,28),y+3460050)
        x=3254600
        lengths=[rng.uniform(100,270)]
        while sum(lengths)<2000:
            remaining=2000-sum(lengths)
            length=min(rng.uniform(210,310),remaining)
            if remaining-length<55: length=remaining
            lengths.append(length)
        for j,length in enumerate(lengths):
            place(f'floor_{(row+j*3)%8}',x,y,9400.15,angle=-90,sx=width/24,sy=length/280)
            x+=length
        y-=width; row+=1
    # Rear-wall cladding follows the measured planar runs, below the crown.
    points=[(3254700,-3460100),(3254700,-3460300),(3255075,-3460675),
            (3255635,-3460675),(3255990,-3460300),(3255990,-3460100)]
    for run,(a,b) in enumerate(zip(points,points[1:])):
        dx,dy=b[0]-a[0],b[1]-a[1]; length=math.hypot(dx,dy)
        row=0; x=0
        while x<length-.01:
            width=min(rng.uniform(21,27),length-x)
            place(f'wall_{(row+run*3)%8}',a[0]+x*dx/length,a[1]+x*dy/length,9400,
                  math.degrees(math.atan2(dy,dx)),width/24,271/280,True)
            x+=width; row+=1
    # Solid outer pier portions only; keep the arch openings unobstructed.
    for x in (3255300,3255750):
        for y in (-3460000,-3459280):
            if 'stone_pier' in transforms:
                place('stone_pier',x,y,9473,90,1,196/216,True)
    try:
        for key,instances in transforms.items():
            if not instances: continue
            mesh_data=data[key]; family=key.split('_')[0]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in mesh_data['vertices']],mesh_data['triangles'],
                [unreal.LinearColor(*c) for c in mesh_data['colors']],
                [unreal.Vector2D(*uv) for uv in mesh_data['uvs']],materials[family], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Relief mesh failed: '+key)
            component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,instances)
            if not component: raise RuntimeError('Relief instance failed: '+key)
            actor=component.get_owner(); actor.tags=['HoltburgTavernReliefAudition']
            state['actors'].append(actor); state['meshes'].append(mesh)
            if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Relief must not add collision')
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore(); return
            enabled=any(helper['valid'](c) and c.is_visible() for c,slot,old,new in patch['originals'])
            for a in state['actors']: a.set_actor_hidden_in_game(not enabled or a in state.get('suppressed_actors',[]))
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_RELIEF',sum(map(len,transforms.values())),'instances',len(state['actors']),'groups, NoCollision')
    except Exception:
        restore(); raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(*sys.argv[1:])
