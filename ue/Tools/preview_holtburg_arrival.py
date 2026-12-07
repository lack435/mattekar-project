"""Unsaved arrival palette and existing-root height audition. Restore this layer
before rerunning the common/hill material previews; never save preview materials.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import noise,smooth


def restore():
    state=getattr(unreal,'_arrival_study',None)
    if not state:
        return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for c,transforms in state['components']:
        if unreal.SystemLibrary.is_valid(c):
            c.batch_update_instances_transforms(0,transforms,False,True,True)
    for e,code in state['expressions']:
        e.set_editor_property('code',code)
    for m in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(m)
    unreal._arrival_study=None
    print('ARRIVAL_STUDY restored')


def preview(path):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    anchor='float3 Color=lerp(Original,Turf,Region*Grass*(1-Road));'
    candidate=Path(path).read_text(encoding='ascii')
    expressions=[(e,e.get_editor_property('code')) for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
        if anchor in e.get_editor_property('code')]
    if not expressions:
        raise RuntimeError('Loaded Holtburg ground unavailable')
    state=dict(expressions=expressions,materials=[],components=[])
    unreal._arrival_study=state
    for e,code in expressions:
        e.set_editor_property('code',code.replace(anchor,candidate+'\n'+anchor))
        if e.get_outer() not in state['materials']:
            state['materials'].append(e.get_outer())
    for m in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(m)
    o=unreal.GameplayStatics.get_world_origin_location(world)
    counts={}
    for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for c in a.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            tags=str(c.get_editor_property('component_tags'))
            kind=next((k for k in ('fine-grass','dry-grass','creeping-weed','white-flowers')
                if 'species/holtburg-'+k in tags),None)
            if not kind:
                continue
            originals,updates,changed=[],[],0
            for i in range(c.get_instance_count()):
                t=c.get_instance_transform(i,False)
                originals.append(t)
                p=c.get_instance_transform(i,True).translation
                x,y=p.x+o.x-3244800,-p.y-o.y-3456000
                scope=smooth(5400,6500,x)*(1-smooth(13200,14700,x))*smooth(-1700,-700,y)*(1-smooth(3800,4800,y))
                if scope<=0:
                    updates.append(t)
                    continue
                wx=x+noise(x/870+13,y/870+13)*280
                wy=y+noise(x/790-21,y/790-21)*280
                field=.60*noise(wx/280,wy/280)+.28*noise(wx/95+29,wy/95+29)+.12*noise(wx/35+7,wy/35+7)
                cover=smooth(.28,.60,field)
                # Keep all admitted roots and their horizontal clearance envelope.
                # The original wear mask already keeps the landmark clearing open.
                height=.70+1.30*cover if kind=='fine-grass' else .8+.85*cover
                s=t.scale3d
                updates.append(unreal.Transform(location=t.translation,rotation=t.rotation.rotator(),
                    scale=unreal.Vector(s.x,s.y,s.z*(1-scope+scope*height))))
                changed+=1
            if changed:
                state['components'].append((c,originals))
                c.batch_update_instances_transforms(0,updates,False,True,True)
                counts[kind]=counts.get(kind,0)+changed
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore()
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    print('ARRIVAL_STUDY',counts)


if __name__=='__main__':
    if sys.argv[1]=='restore':
        restore()
    else:
        preview(sys.argv[1])
