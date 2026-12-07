"""Audition a candidate ground expression and vary existing common planting.

Pass an explicit candidate HLSL path, or 'restore'. No assets are saved. The
candidate path is an audition input only; public runtime content is unchanged.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import noise, smooth, _hash


def restore():
    state = getattr(unreal, '_common_ground_study', None)
    if not state:
        return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for component, transforms in state['components']:
        if unreal.SystemLibrary.is_valid(component):
            component.batch_update_instances_transforms(0, transforms, False, True, True)
    for actor in state.get('actors', []):
        if unreal.SystemLibrary.is_valid(actor):
            actor.destroy_actor()
    for expression, code in state['expressions']:
        expression.set_editor_property('code', code)
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    unreal._common_ground_study = None
    print('COMMON_GROUND restored')


def preview(path):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    candidate = Path(path).read_text(encoding='utf-8')
    anchor = 'Turf=lerp(Turf,CommonGround,CommonMask);'
    expressions = [(e, e.get_editor_property('code'))
        for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
        if anchor in e.get_editor_property('code')]
    if not expressions:
        raise RuntimeError('Loaded common ground expression not found')
    state = dict(components=[], expressions=expressions, materials=[], actors=[])
    unreal._common_ground_study = state
    for expression, code in expressions:
        expression.set_editor_property('code', code.replace(anchor, candidate+'\n'+anchor))
        material = expression.get_outer()
        if material not in state['materials']:
            state['materials'].append(material)
    for material in state['materials']:
        unreal.MaterialEditingLibrary.recompile_material(material)
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    counts = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for component in actor.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            tags = str(component.get_editor_property('component_tags'))
            kind = next((k for k in ('fine-grass','dry-grass','creeping-weed','white-flowers')
                         if 'species/holtburg-'+k in tags), None)
            if not kind:
                continue
            originals, updates, changed, kept = [], [], 0, 0
            tinted, tinted_indices = [], []
            for index in range(component.get_instance_count()):
                t = component.get_instance_transform(index, False)
                originals.append(t)
                world_transform = component.get_instance_transform(index, True)
                p = world_transform.translation
                x, y = p.x+origin.x-3244800, -(p.y+origin.y)-3456000
                scope = smooth(11800,13200,y)*smooth(3800,4800,x)*(1-smooth(14300,15500,x))
                if scope <= 0 or y >= 19200:
                    updates.append(t)
                    continue
                wx = x+noise(x/930+17,y/930+17)*360
                wy = y+noise(x/810-31,y/810-31)*360
                field = (.50*noise(wx/320,wy/320)+.30*noise(wx/115+23,wy/115+23)
                         +.20*noise(wx/43+7,wy/43+41))
                cover = smooth(.27,.59,field)
                # Retain a continuous low sward; lift unequal green islands and
                # concentrate dry stems between them. Keep every approved root
                # and horizontal envelope in place.
                dry = smooth(.40,.70,noise(wx/260+51,wy/260+13))
                retained = .94+.06*cover
                target_height = .82+1.05*cover
                if kind == 'dry-grass':
                    retained = .28+.72*dry
                    target_height = .85+1.10*dry
                elif kind in ('creeping-weed','white-flowers'):
                    retained = 1.0
                    target_height = 1.10+.45*cover
                probability = 1-scope+scope*retained
                visible = _hash(round(x)+811,round(y)+271) < probability
                scale = t.scale3d
                height = 1-scope+scope*target_height
                size = unreal.Vector(scale.x,scale.y,scale.z*height) if visible else unreal.Vector()
                if kind in ('fine-grass','dry-grass'):
                    if visible:
                        ws = world_transform.scale3d
                        rotation = world_transform.rotation
                        width, length = 1.0, 1.0
                        if kind == 'dry-grass':
                            # Rotate around the fitted local normal, not world Z.
                            # Shrink within the existing conservative footprint.
                            seed = _hash(round(x)+47,round(y)+139)
                            turn = (seed-.5)*300*scope
                            rotation = rotation*unreal.Rotator(yaw=turn).quaternion()
                            width = 1-scope+scope*(.55+.28*seed)
                            length = 1-scope+scope*(.32+.32*_hash(round(x)+313,round(y)+71))
                        else:
                            # The isolation view showed the broad streaks also
                            # come from long live blades on the foreground bank.
                            # Keep their roots/tilt but vary their local heading
                            # and shorten the sward between taller islands.
                            seed = _hash(round(x)+127,round(y)+59)
                            rotation = rotation*unreal.Rotator(yaw=(seed-.5)*240*scope).quaternion()
                            width = 1-scope+scope*(.78+.22*seed)
                            length = width
                        tinted.append(unreal.Transform(location=p,rotation=rotation.rotator(),
                            scale=unreal.Vector(ws.x*width,ws.y*length,ws.z*height)))
                        tinted_indices.append(index)
                    size = unreal.Vector()
                updates.append(unreal.Transform(location=t.translation,rotation=t.rotation.rotator(),scale=size))
                changed += 1
                kept += int(visible)
            if changed:
                state['components'].append((component, originals))
                component.batch_update_instances_transforms(0,updates,False,True,True)
                if tinted:
                    clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,component.static_mesh,tinted)
                    state['actors'].append(clone.get_owner())
                    clone.get_owner().tags = ['HoltburgCommonColorAudition']
                    source_material = component.get_material(0)
                    material = unreal.MaterialLibrary.create_dynamic_material_instance(
                        world,source_material.get_editor_property('parent'))
                    material.copy_parameter_overrides(source_material)
                    tint = source_material.get_vector_parameter_value('BiomeColorTint')
                    factors = (.76,.84,.62) if kind=='fine-grass' else (1.35,1.12,.60)
                    material.set_vector_parameter_value('BiomeColorTint',unreal.LinearColor(
                        tint.r*factors[0],tint.g*factors[1],tint.b*factors[2],tint.a))
                    clone.set_material(0,material)
                    clone.set_cast_shadow(component.get_editor_property('cast_shadow'))
                    count = component.get_editor_property('num_custom_data_floats')
                    values = component.get_editor_property('per_instance_sm_custom_data')
                    clone.set_num_custom_data_floats(count)
                    if count and values:
                        clone.set_editor_property('per_instance_sm_custom_data',
                            [values[i*count+j] for i in tinted_indices for j in range(count)])
                        clone.set_custom_data_value(0,0,values[tinted_indices[0]*count],True)
                old = counts.get(kind,(0,0))
                counts[kind] = (old[0]+changed,old[1]+kept)
    def on_tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
    state['tick'] = unreal.register_slate_post_tick_callback(on_tick)
    print('COMMON_GROUND',counts,'materials',len(state['materials']))


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
