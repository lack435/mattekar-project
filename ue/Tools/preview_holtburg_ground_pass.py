"""Audition shorter turf and an explicit authored ground candidate in settled PIE.

Run with a candidate HLSL path, or restore. Changes stay in memory; ending PIE
restores shared material expressions. Existing roots and clearances are retained.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import noise, smooth, _hash


def restore():
    state = getattr(unreal, '_holtburg_ground_pass', None)
    if not state:
        return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for component, transforms in state['components']:
        if unreal.SystemLibrary.is_valid(component):
            component.batch_update_instances_transforms(0, transforms, False, True, True)
    for expression, code in state['expressions']:
        if unreal.SystemLibrary.is_valid(expression):
            expression.set_editor_property('code', code)
    for material in state['materials']:
        if unreal.SystemLibrary.is_valid(material):
            unreal.MaterialEditingLibrary.recompile_material(material)
    unreal._holtburg_ground_pass = None
    print('GROUND_PASS restored')


def preview(path):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    candidate = Path(path).read_text(encoding='ascii')
    anchor = '// Centimetre-scale earth and litter bridge'
    expressions = [(e, e.get_editor_property('code'))
        for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
        if anchor in e.get_editor_property('code')]
    if not expressions:
        raise RuntimeError('Loaded Holtburg ground expression not found')
    state = dict(components=[], expressions=expressions, materials=[], tick=None)
    unreal._holtburg_ground_pass = state
    try:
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
                tags = str(component.component_tags)
                kind = next((k for k in ('fine-grass', 'dry-grass')
                             if 'species/holtburg-'+k in tags), None)
                if not kind:
                    continue
                originals, updates, changed = [], [], 0
                for index in range(component.get_instance_count()):
                    t = component.get_instance_transform(index, False)
                    originals.append(t)
                    p = component.get_instance_transform(index, True).translation
                    x, y = p.x+origin.x-3244800, -(p.y+origin.y)-3456000
                    common = smooth(11800, 13200, y)*(1-smooth(18300, 19200, y))
                    arrival = smooth(-2400, -1200, y)*(1-smooth(4200, 5200, y))
                    scope = max(common, arrival)*smooth(3800, 4800, x)*(1-smooth(14300, 15500, x))
                    if scope <= 0 or t.scale3d.z == 0:
                        updates.append(t)
                        continue
                    seed = _hash(round(x)+617, round(y)+293)
                    field = .65*noise(x/170+19, y/170+37)+.35*noise(x/61+71, y/61+13)
                    # A continuous short sward, with sparse taller tufts. No new roots,
                    # horizontal enlargement or change to the fitted surface normal.
                    height = .48+.28*smooth(.28, .72, field)+.20*smooth(.85, .98, seed)
                    if kind == 'dry-grass':
                        height = .55+.25*seed
                    scale = t.scale3d
                    rotation = t.rotation*unreal.Rotator(yaw=(seed-.5)*360*scope).quaternion()
                    updates.append(unreal.Transform(location=t.translation, rotation=rotation.rotator(),
                        scale=unreal.Vector(scale.x, scale.y, scale.z*(1-scope+scope*height))))
                    changed += 1
                if changed:
                    state['components'].append((component, originals))
                    component.batch_update_instances_transforms(0, updates, False, True, True)
                    counts[kind] = counts.get(kind, 0)+changed
        def on_tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
                restore()
        state['tick'] = unreal.register_slate_post_tick_callback(on_tick)
        print('GROUND_PASS', counts, 'materials', len(state['materials']))
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
