"""Break up the two marked broad-grass masses on the common-facing hillside.

Run in settled PIE, after the ground and shape previews. Pass restore to undo.
Only the two collisionless broad-grass pockets change; no new roots.
"""
from pathlib import Path
import sys
import math
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.biome.holtburg_common import smooth, _hash, noise


def restore():
    state = getattr(unreal, '_holtburg_hillside_pockets', None)
    if not state:
        return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for component, transforms in state['originals']:
        if unreal.SystemLibrary.is_valid(component):
            component.batch_update_instances_transforms(0,transforms,False,True,True)
    unreal._holtburg_hillside_pockets = None


def preview():
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    state = dict(originals=[],tick=None)
    unreal._holtburg_hillside_pockets = state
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
                scope = max(1-smooth(.45,1,math.hypot((x-cx)/rx,(y-cy)/ry))
                            for cx,cy,rx,ry in ((3500,6000,4000,6000),
                                               (16800,10400,3200,2800)))
                if scope <= 0:
                    updates.append(t)
                    continue
                seed = _hash(round(x)+173,round(y)+619)
                scale = t.scale3d
                if seed < scope*.88:
                    scale = unreal.Vector()
                else:
                    scale = scale*unreal.Vector(1-.50*scope,1-.50*scope,1-.72*scope)
                # Keep taller groups along the toe of each bank. Existing roots
                # retain their terrain fit; noise interrupts the long edge.
                bank = max(1-smooth(.2,1,math.hypot((x-cx)/rx,(y-cy)/ry))
                           for cx,cy,rx,ry in ((4450,8950,1000,420),
                                              (5400,9250,650,350),
                                              (16450,9150,1100,450)))
                shelter = bank*smooth(.32,.67,noise(x/280+37,y/280+19))
                if seed < shelter*.50:
                    scale = t.scale3d*unreal.Vector(.60,.60,.58+.20*seed)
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
    print('HILLSIDE_POCKETS',affected,'placements treated')


if __name__ == '__main__':
    if len(sys.argv)>1 and sys.argv[1]=='restore':
        restore()
    else:
        preview()
