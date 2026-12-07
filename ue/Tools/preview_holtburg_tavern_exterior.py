"""Bounded imagegen material reuse on the tavern's visible exterior shell."""
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material,valid


def restore():
    s=getattr(unreal,'_tavern_exterior',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    for c,slot,old,new in s['originals']:
        if valid(c) and c.get_material(slot)==new:c.set_material(slot,old)
    unreal._tavern_exterior=None


def preview(study,gable):
    restore()
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not patch:raise RuntimeError('Apply tavern audition first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w:raise RuntimeError('Start PIE first')
    textures=patch['textures']
    surfaces={k:material(textures,Path(study)/'tavern_exterior.hlsl',k) for k in (0,1,5,6)}
    plaster_textures=dict(textures)
    plaster_textures['stone']={k:unreal.load_asset('/Game/_LocalArtAuditions/Gable/plaster_'+k) for k in ('base','normal','orm')}
    if not all(plaster_textures['stone'].values()):raise RuntimeError('Apply gable textures first')
    plaster=material(plaster_textures,Path(gable)/'exterior_plaster.hlsl',0)
    slots={0:surfaces[1],2:surfaces[0],3:plaster,4:plaster,5:surfaces[5],6:plaster,7:surfaces[6]}
    s=dict(originals=[],materials=[*surfaces.values(),plaster],patch=patch,tick=None,restore=restore)
    unreal._tavern_exterior=s
    try:
        def scan():
            o=unreal.GameplayStatics.get_world_origin_location(w)
            s['originals']=[e for e in s['originals'] if valid(e[0])]
            seen={(c.get_path_name(),slot) for c,slot,_,_ in s['originals']}
            for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
                components=a.get_components_by_class(unreal.StaticMeshComponent)
                target=False
                for c in components:
                    names={str(n) for n in c.get_material_slot_names()}
                    if not {'surface_0x08000660','surface_0x080007E5','surface_0x080007E3'}<=names:continue
                    p,_,_=unreal.SystemLibrary.get_component_bounds(c)
                    if abs(p.x+o.x-3255600)<10 and abs(p.y+o.y+3459562.5)<10:target=True
                if not target:continue
                for c in components:
                    if 'detail_7' not in {str(n) for n in c.get_material_slot_names()}:continue
                    for slot,new in slots.items():
                        if (c.get_path_name(),slot) not in seen:
                            s['originals'].append((c,slot,c.get_material(slot),new))
                        if c.get_material(slot)!=new:c.set_material(slot,new)
        scan()
        if not s['originals']:raise RuntimeError('Visible tavern shell is not loaded')
        s['next_scan']=time.monotonic()+2
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            if time.monotonic()>=s['next_scan']:
                scan();s['next_scan']=time.monotonic()+2
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_EXTERIOR',len(s['originals']),'slots; existing roof and collision retained')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    else:preview(*sys.argv[1:])
