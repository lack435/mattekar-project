"""Thin the older broad-bladed grass within the common and arrival audition.

Run in settled PIE, after the ground and shape previews. Pass restore to undo.
Only collisionless species/short-grass is touched; no new roots or saved assets.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import smooth, _hash


def restore():
    state = getattr(unreal, '_holtburg_coarse_grass', None)
    if not state:
        return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for component, transforms in state['originals']:
        if unreal.SystemLibrary.is_valid(component):
            component.batch_update_instances_transforms(0,transforms,False,True,True)
    unreal._holtburg_coarse_grass = None


def preview():
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    state = dict(originals=[],tick=None)
    unreal._holtburg_coarse_grass = state
    affected = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for component in actor.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            if not any(str(tag)=='species=species/short-grass' for tag in component.component_tags):
                continue
            if component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                continue
            originals, updates, changed = [], [], 0
            for index in range(component.get_instance_count()):
                t = component.get_instance_transform(index,False)
                originals.append(t)
                p = component.get_instance_transform(index,True).translation
                x,y = p.x+origin.x-3244800,-p.y-origin.y-3456000
                common = smooth(11800,13200,y)*(1-smooth(18300,19200,y))
                arrival = smooth(-2600,-1800,y)*(1-smooth(4200,5500,y))
                scope = max(common,arrival)*smooth(3800,4800,x)*(1-smooth(14300,15500,x))
                if scope <= 0:
                    updates.append(t)
                    continue
                seed = _hash(round(x)+173,round(y)+619)
                scale = t.scale3d
                if seed < scope*.78:
                    scale = unreal.Vector()
                else:
                    scale = scale*unreal.Vector(1-.45*scope,1-.45*scope,1-.68*scope)
                updates.append(unreal.Transform(location=t.translation,rotation=t.rotation.rotator(),scale=scale))
                changed += 1
            if changed:
                state['originals'].append((component,originals))
                component.batch_update_instances_transforms(0,updates,False,True,True)
                affected += changed
    def on_tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
    state['tick'] = unreal.register_slate_post_tick_callback(on_tick)
    print('COARSE_GRASS',affected,'placements treated')


if __name__ == '__main__':
    if len(sys.argv)>1 and sys.argv[1]=='restore':
        restore()
    else:
        preview()
