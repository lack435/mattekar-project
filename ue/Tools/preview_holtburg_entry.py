"""Reversible upstairs imagegen surfaces and authored inner doorway frames."""
from pathlib import Path
import runpy
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material,valid


def restore():
    state=getattr(unreal,'_tavern_entry',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    patch=state['patch']
    for entry in state['originals']:
        c,slot,old,new=entry
        if valid(c) and c.get_material(slot)==new:c.set_material(slot,old)
        if entry in patch['originals']:patch['originals'].remove(entry)
        if valid(c):patch['interiors'].get('patch_overrides',{}).pop((c.get_path_name(),slot),None)
    for actor in state['actors']:
        if valid(actor):actor.destroy_actor()
    unreal._tavern_entry=None


def preview(source):
    restore()
    source=Path(source)
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    gable=getattr(unreal,'_tavern_gable',None)
    if not patch or not gable:raise RuntimeError('Apply tavern and gable auditions first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    textures=dict(patch['textures'])
    textures['stone']={k:unreal.load_asset('/Game/_LocalArtAuditions/Gable/plaster_'+k) for k in ('base','normal','orm')}
    if not all(textures['stone'].values()):raise RuntimeError('Missing gable plaster maps')
    plaster=material(textures,source/'entry.hlsl',0)
    timber=material(textures,source/'entry_timber.hlsl',1)
    framed=material(textures,source/'entry_room.hlsl',0)
    state=dict(patch=patch,originals=[],actors=[],meshes=[],materials=[plaster,timber,gable['materials'][2],framed],tick=None,restore=restore,owner=None)
    unreal._tavern_entry=state
    try:
        def scan():
            o=unreal.GameplayStatics.get_world_origin_location(w)
            seen={(c.get_path_name(),slot) for c,slot,_,_ in state['originals'] if valid(c)}
            for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
                for c in actor.get_components_by_class(unreal.StaticMeshComponent):
                    if not c.static_mesh:continue
                    p,_,_=unreal.SystemLibrary.get_component_bounds(c)
                    x,y,z=p.x+o.x,p.y+o.y,p.z+o.z
                    central=abs(x-3255550)<3 and abs(y+3459600)<3 and abs(z-10025)<3
                    connector=abs(x-3255550)<3 and min(abs(y+3460075),abs(y+3459125))<3 and abs(z-9875)<3
                    back_room=abs(x-3255550)<3 and abs(y+3458825)<3 and abs(z-10025)<3
                    stair_hall=abs(x-3255550)<3 and min(abs(y+3458630),abs(y+3458925))<3 and abs(z-9555)<3
                    if not central and not connector and not back_room and not stair_hall:continue
                    if central:state['owner']=c
                    for slot,name in enumerate(c.get_material_slot_names()):
                        if (c.get_path_name(),slot) in seen:continue
                        name=str(name)
                        if stair_hall and name!='surface_0x080007E2':continue
                        if name in ('surface_0x0800032A','surface_0x080006E8'):new=patch['materials'][0]
                        elif central and name in ('surface_0x0800074E','surface_0x080007E3','surface_0x080007E5'):new=plaster
                        elif back_room and name=='surface_0x080007E3':new=framed
                        elif stair_hall and name=='surface_0x080007E2':new=framed
                        else:continue
                        entry=(c,slot,c.get_material(slot),new)
                        state['originals'].append(entry);patch['originals'].append(entry)
                        patch['interiors']['patch_overrides'][(c.get_path_name(),slot)]=new
                        c.set_material(slot,new)
        scan()
        if not state['owner']:raise RuntimeError('Upstairs landing is not loaded')
        build=runpy.run_path(str(source/'entry.py'))['build']
        parts=build()
        parts.update({'back_'+k:v for k,v in build(depth_scale=.35).items()})
        # Ceiling rises 250 cm over 200 cm; tuck the sloping rail top into it.
        parts['rails']=build(rail_length=900,rail_roof_slope=1.25,rail_seat_lift=5)['timber']
        for role,(name,data) in enumerate(parts.items()):
            mat=state['materials'][2 if name.endswith('iron') else 1]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in data['vertices']],data['triangles'],[unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Entry mesh failed')
            state['meshes'].append(mesh)
            o=unreal.GameplayStatics.get_world_origin_location(w)
            placements=((3255750,-3460046,180),)
            if name.startswith('back_'):placements=((3255350,-3459149,0),)
            if name=='rails':placements=((3255352,-3460050,90),(3255748,-3459150,-90))
            transforms=[unreal.Transform(location=unreal.Vector(x-o.x,y-o.y,9750-o.z),rotation=unreal.Rotator(yaw=yaw)) for x,y,yaw in placements]
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,transforms)
            if not c:raise RuntimeError('Entry preview failed')
            actor=c.get_owner();actor.tags=['HoltburgTavernEntryAudition']
            state['actors'].append(actor)
            if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Entry must have no collision')
        state['next_scan']=time.monotonic()+2
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            if time.monotonic()>=state['next_scan']:
                scan();state['next_scan']=time.monotonic()+2
            for a in state['actors']:
                if valid(a):a.set_actor_hidden_in_game(not valid(state['owner']) or not state['owner'].is_visible())
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_ENTRY',len(state['originals']),'slots;',len(parts),'mesh roles; NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1:] == ['restore']:restore()
    else:preview(*sys.argv[1:])
