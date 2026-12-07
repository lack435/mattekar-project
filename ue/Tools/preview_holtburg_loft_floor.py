"""Align existing imagegen planks across the loft deck and its edge pieces."""
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material,valid


def restore():
    s=getattr(unreal,'_tavern_loft_floor',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    patch=s['patch']
    for c,slot,old,new in s['originals']:
        if not valid(c):continue
        if c.get_material(slot)==new:c.set_material(slot,old)
        patch['originals'][:]=[(a,i,prior,old if a==c and i==slot and current==new else current) for a,i,prior,current in patch['originals']]
        patch['interiors']['patch_overrides'][(c.get_path_name(),slot)]=old
    unreal._tavern_loft_floor=None


def preview(shader):
    restore()
    patch=unreal._holtburg_tavern_patch
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    code=Path(shader).read_text(encoding='ascii')
    # Restrict the common axes to walking faces; fascia and ceiling keep their
    # established mapping. Object-relative coordinates plus measured offsets
    # stay precise and continuous across world-origin rebases.
    marker='if(trim) q=UV.yx;'
    if marker not in code:raise RuntimeError('Expected tavern atlas shader')
    targets=((3255550,-3459600,10025),(3255775,-3459600,9900),
             (3255325,-3459600,9900),(3255550,-3460075,9875),
             (3255550,-3459125,9875))
    s=dict(patch=patch,originals=[],materials={},tick=None,restore=restore)
    unreal._tavern_loft_floor=s
    try:
        for x,y,z in targets:
            snippet=('if(!wall && !trim && !ceiling && G.z>.9) '
                     f'q=float2((Local.y+({y+3459600}))/24,(Local.x+({x-3255550}))/280);\n')
            p=Path(unreal.Paths.project_saved_dir())/f'loft-floor-{x}-{y}.hlsl'
            aligned=code.replace(marker,snippet+marker)
            aligned=aligned.replace('(Local.x+35)/125',f'(Local.x+({x-3255550})+35)/125')
            aligned=aligned.replace('smoothstep(-270,-120,Local.y)',f'smoothstep(-270,-120,Local.y+({y+3459600}))')
            p.write_text(aligned,encoding='ascii')
            s['materials'][(x,y,z)]=material(patch['textures'],p,0)
        def scan():
            o=unreal.GameplayStatics.get_world_origin_location(w)
            seen={(c.get_path_name(),i) for c,i,_,_ in s['originals'] if valid(c)}
            for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
                for c in a.get_components_by_class(unreal.StaticMeshComponent):
                    if not c.static_mesh:continue
                    p,_,_=unreal.SystemLibrary.get_component_bounds(c)
                    key=next((t for t in targets if abs(p.x+o.x-t[0])<3 and abs(p.y+o.y-t[1])<3 and abs(p.z+o.z-t[2])<3),None)
                    if key is None:continue
                    for i,n in enumerate(c.get_material_slot_names()):
                        if str(n) not in ('surface_0x0800032A','surface_0x080006E8') or (c.get_path_name(),i) in seen:continue
                        old=c.get_material(i);new=s['materials'][key]
                        s['originals'].append((c,i,old,new));c.set_material(i,new)
                        patch['originals'][:]=[(a,j,prior,new if a==c and j==i else current) for a,j,prior,current in patch['originals']]
                        patch['interiors']['patch_overrides'][(c.get_path_name(),i)]=new
        scan()
        s['next_scan']=time.monotonic()+2
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            if time.monotonic()>=s['next_scan']:scan();s['next_scan']=time.monotonic()+2
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_LOFT_FLOOR',len(s['originals']),'slots; common plank axes and phase')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
