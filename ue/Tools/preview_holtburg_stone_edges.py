"""Reversible original stone corners and arch-rim dressing for tavern preview."""
import math
import random
import runpy
import sys
import unreal


def restore():
    state=getattr(unreal,'_tavern_stone_edges',None)
    if not state: return
    if state['tick'] is not None: unreal.unregister_slate_post_tick_callback(state['tick'])
    for a in state['actors']:
        if unreal.SystemLibrary.is_valid(a): a.destroy_actor()
    unreal._tavern_stone_edges=None


def preview(source):
    restore()
    relief=getattr(unreal,'_tavern_relief',None)
    if not relief: raise RuntimeError('Apply tavern relief first (owns stone material)')
    patch=relief['patch']; w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    build=runpy.run_path(source)['build']; material=relief['materials']['stone']
    # Author geometry locally; only measured placements belong to this adapter.
    batch=dict(vertices=[],triangles=[],colors=[],uvs=[])
    def stone(length,depth,height,seed,location,rotation=0,arch=False):
        data=build(length,depth,height,seed); start=len(batch['vertices'])
        co,si=math.cos(rotation),math.sin(rotation)
        for x,y,z in data['vertices']:
            if arch:
                # X of the block follows the rim in the world Y/Z plane.
                p=(location[0]+y,location[1]+x*co-z*si,location[2]+x*si+z*co)
            else: p=(location[0]+x,location[1]+y,location[2]+z)
            batch['vertices'].append(unreal.Vector(p[0]-3255300,p[1]+3460000,p[2]-9400))
        batch['triangles'].extend(start+i for i in data['triangles'])
        batch['colors'].extend(unreal.LinearColor(*v) for v in data['colors'])
        batch['uvs'].extend(unreal.Vector2D(*v) for v in data['uvs'])
    rng=random.Random(602); count=0
    # Corner stones wrap the wall thickness and the outside end face. The
    # supporting retail plane remains behind the recessed joints.
    for x in (3255300,3255750):
        for y in (-3460050,-3459150):
            z=9474
            while z<9709:
                h=min(rng.uniform(28,37),9709-z)
                if 9709-z-h<12: h=9709-z
                # Alternating long/short returns tie the two faces together.
                # Retain the RNG draw order so the accepted arch stays identical.
                depth=rng.uniform(17,23)+(14 if count%2 else 28)
                # Front partitions also have a 50 cm rear return at Y=-3460100.
                # Wrap that full return, visible when standing in the rear room.
                if y==-3460050: depth+=50
                inset=rng.uniform(4,7)
                if not getattr(unreal,'_tavern_pier_replacement',None):
                    stone(61,depth,h-.8,count,(x-inset,y-55 if y==-3460050 else y-depth+5,z))
                z+=h; count+=1
        # Measured top-edge spans; blocks dress the surface without changing
        # the authoritative arch or exporting its triangles into art sources.
        path=[(0,150),(50,230),(150,280),(650,280),(750,230),(800,150)]
        for a,b in zip(path,path[1:]):
            dy,dz=b[0]-a[0],b[1]-a[1]; distance=math.hypot(dy,dz)
            pieces=math.ceil(distance/34)
            for i in range(pieces):
                length=distance/pieces
                height=rng.uniform(8,12)
                inset=height-1.5
                stone(length-.9,rng.uniform(58,62),height,count,
                      (x-rng.uniform(4,6),-3460000+a[0]+dy*i/pieces+dz/distance*inset,
                       9400+a[1]+dz*i/pieces-dy/distance*inset),
                      math.atan2(dz,dy),True)
                count+=1
    # Rear-room entrance jambs: dress the opening-side corners, including the
    # left pier visible close to the comparison camera.
    for edge in (3254700,3255990):
        z=9474
        while z<9709:
            h=min(rng.uniform(29,38),9709-z)
            if 9709-z-h<12: h=9709-z
            length=rng.uniform(23,27)+(14 if count%2 else 28)
            # Widen onto the solid wall, not into the entrance aperture.
            x=edge+4-length if edge==3254700 else edge-3
            if not getattr(unreal,'_tavern_pier_replacement',None):
                stone(length,60,h-.8,count,(x,-3460103,z))
            count+=1; z+=h
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(batch['vertices'],batch['triangles'],batch['colors'],batch['uvs'],material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh: raise RuntimeError('Stone edge mesh failed')
    t=unreal.Transform(location=unreal.Vector(3255300-origin.x,-3460000-origin.y,9400-origin.z))
    c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
    if not c: raise RuntimeError('Stone edge placement failed')
    actor=c.get_owner(); actor.tags=['HoltburgStoneEdgeAudition']
    state=dict(actors=[actor],mesh=mesh,relief=relief,patch=patch,tick=None,restore=restore)
    unreal._tavern_stone_edges=state
    if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
        restore(); raise RuntimeError('Stone edges must have no collision')
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_tavern_relief',None) is not relief:
            restore(); return
        enabled=any(unreal.SystemLibrary.is_valid(c) and c.is_visible() for c,slot,old,new in patch['originals'])
        actor.set_actor_hidden_in_game(not enabled)
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    print('TAVERN_STONE_EDGES',count,'stones, NoCollision')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
