"""Unsaved hillside composition study on loaded terrain and existing hill roots."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import noise, smooth, _hash


def restore():
    state=getattr(unreal,'_hill_palette_study',None)
    if not state:
        return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for component,transforms in state['components']:
        if unreal.SystemLibrary.is_valid(component):
            component.batch_update_instances_transforms(0,transforms,False,True,True)
    for expression,code in state['expressions']:
        expression.set_editor_property('code',code)
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    unreal._hill_palette_study=None
    print('HILL_PALETTE restored')


def preview(path):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    anchor='Color=lerp(Color,Hillside,HillMask);'
    candidate=Path(path).read_text()
    expressions=[(e,e.get_editor_property('code')) for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
        if anchor in e.get_editor_property('code') and 'float ShelfBlend=' in e.get_editor_property('code')]
    if not expressions:
        raise RuntimeError('Current hillside expression unavailable')
    state=dict(expressions=expressions,materials=[],components=[])
    unreal._hill_palette_study=state
    for e,code in expressions:
        e.set_editor_property('code',code.replace(anchor,candidate+'\n'+anchor))
        if e.get_outer() not in state['materials']:
            state['materials'].append(e.get_outer())
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    counts={}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for c in actor.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            tags=str(c.get_editor_property('component_tags'))
            kind=next((k for k in ('hill-grass','hill-fern','hillside-scrub') if 'species/holtburg-'+k in tags),None)
            if not kind:
                continue
            originals,updates,changed,kept=[],[],0,0
            for i in range(c.get_instance_count()):
                t=c.get_instance_transform(i,False)
                originals.append(t)
                p=c.get_instance_transform(i,True).translation
                x,y=p.x+origin.x-3244800,-p.y-origin.y-3456000
                if not (4500<x<14900 and 3600<y<12300):
                    updates.append(t)
                    continue
                # Preserve the walk-up shelf and low material join.
                if 10000<x<13900 and 6900<y<10300:
                    updates.append(t)
                    continue
                wx=x+noise(x/1400+19,y/1400+19)*650
                wy=y+noise(x/1100-37,y/1100-37)*650
                field=.58*noise(wx/850,wy/850)+.29*noise(wx/290+23,wy/290+23)+.13*noise(wx/83+17,wy/83+41)
                cover=smooth(.30,.67,field)
                visible=_hash(round(x)+113,round(y)+317)<(.65+.35*cover)
                s=t.scale3d
                height=.75+.45*cover if kind=='hill-grass' else .85+.15*cover
                scale=unreal.Vector(s.x,s.y,s.z*height) if visible else unreal.Vector()
                updates.append(unreal.Transform(location=t.translation,rotation=t.rotation.rotator(),scale=scale))
                changed+=1
                kept+=int(visible)
            if changed:
                state['components'].append((c,originals))
                c.batch_update_instances_transforms(0,updates,False,True,True)
                old=counts.get(kind,(0,0))
                counts[kind]=(old[0]+changed,old[1]+kept)
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore()
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    print('HILL_PALETTE',counts,'materials',len(state['materials']))


if __name__=='__main__':
    if sys.argv[1]=='restore':
        restore()
    else:
        preview(sys.argv[1])
