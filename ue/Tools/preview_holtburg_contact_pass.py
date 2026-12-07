"""Transient soil, small stone and sheltered tuft audition; run after ground.

Pass an explicit authored contact HLSL path, or restore. Restore this before
reapplying the ground study. Existing contact recipe owns entrance clearances.
"""
from pathlib import Path
import sys
import unreal

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from tools.biome import holtburg_edge_planting as recipe, production_v1 as production


def restore():
    state=getattr(unreal,'_holtburg_contact_pass',None)
    if not state: return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        try:
            if unreal.SystemLibrary.is_valid(actor): actor.destroy_actor()
        except TypeError:
            # UE wrappers can outlive their destroyed PIE objects.
            pass
    for expression,code in state['expressions']:
        if unreal.SystemLibrary.is_valid(expression):
            current=expression.get_editor_property('code')
            # Another audition may already have restored the shared expression
            # on End PIE. Remove only our insertion, never resurrect its state.
            insertion=state['candidate']+'\n'
            if insertion in current:
                expression.set_editor_property('code',current.replace(insertion,'',1))
                unreal.MaterialEditingLibrary.recompile_material(expression.get_outer())
    unreal._holtburg_contact_pass=None


def preview(path):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    candidate=Path(path).read_text(encoding='ascii')
    anchor='// Centimetre-scale earth and litter bridge'
    expressions=[(e,e.get_editor_property('code'))
                 for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
                 if anchor in e.get_editor_property('code')]
    if not expressions: raise RuntimeError('Holtburg ground not loaded')
    state=dict(actors=[],expressions=expressions,tick=None,candidate=candidate)
    unreal._holtburg_contact_pass=state
    try:
        for e,code in expressions:
            e.set_editor_property('code',code.replace(anchor,candidate+'\n'+anchor))
            unreal.MaterialEditingLibrary.recompile_material(e.get_outer())
        content=ROOT/'ue/Content/AcAssets'
        source=production.read_source(content/'biome_production_source_v1.acbs')
        control=production.read_terrain_control(content/'terrain_control.bin')
        rows=recipe.layout(source,control)
        profile=unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered')
        bindings={str(b.get_editor_property('species_key')):b.get_editor_property('mesh')
                  for b in profile.get_editor_property('authored_species_bindings')}
        origin=unreal.GameplayStatics.get_world_origin_location(world)
        residents=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                   for c in a.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent)]
        counts={}
        for kind,key in (('tuft','species/holtburg-fine-grass'),
                         ('stone','species/forest-moss-rock')):
            mesh=bindings[key]
            box=mesh.get_bounding_box()
            width=max(box.max.x-box.min.x,box.max.y-box.min.y,1)
            height=max(box.max.z-box.min.z,1)
            transforms=[]
            for i,row in enumerate(rows):
                # Interleave stones and tufts, rather than stacking each at one root.
                if (i%3==0)!=(kind=='stone'): continue
                x,y,z=row['position']
                radius=(7+i%5) if kind=='stone' else (20+i%13)
                tall=(4+i%3) if kind=='stone' else (14+i%10)
                xy=radius*2/width
                zs=tall/height
                transforms.append(unreal.Transform(
                    location=unreal.Vector(x-origin.x,y-origin.y,z-origin.z-box.min.z*zs),
                    rotation=unreal.Rotator(yaw=row['yaw']),scale=unreal.Vector(xy,xy,zs)))
            if not transforms: continue
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,transforms)
            if not c: raise RuntimeError('Could not create contact batch')
            c.get_owner().tags=['HoltburgContactPassAudition']
            state['actors'].append(c.get_owner())
            template=next((c for c in residents if c.static_mesh==mesh),None)
            if template:
                for slot in range(template.get_num_materials()):
                    c.set_material(slot,template.get_material(slot))
                count=template.get_editor_property('num_custom_data_floats')
                values=template.get_editor_property('per_instance_sm_custom_data')
                c.set_num_custom_data_floats(count)
                data=[values[i%len(values)] for i in range(len(transforms)*count)] if values else []
                c.set_editor_property('per_instance_sm_custom_data',data)
                if data: c.set_custom_data_value(0,0,data[0],True)
            assert c.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
            counts[kind]=len(transforms)
        def tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
                restore()
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('CONTACT_PASS',counts)
    except Exception:
        restore()
        raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
