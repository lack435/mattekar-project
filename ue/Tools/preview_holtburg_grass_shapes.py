"""Swap an explicit authored grass kit onto existing live Holtburg instances.

Run with the candidate directory, or restore. Keeps transforms, material bindings,
custom data and collision settings; does not save assets or add placements.
"""
import json
from pathlib import Path
import sys
import unreal


def restore():
    state = getattr(unreal, '_holtburg_grass_shapes', None)
    if not state:
        return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state.get('actors', []):
        if unreal.SystemLibrary.is_valid(actor):
            actor.destroy_actor()
    for component, original in state['originals']:
        if unreal.SystemLibrary.is_valid(component):
            component.set_visibility(original)
    unreal._holtburg_grass_shapes = None
    print('GRASS_SHAPES restored')


def preview(directory):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    directory = Path(directory).resolve()
    if 'reference' in {p.lower() for p in directory.parts}:
        raise ValueError('Only authored candidate inputs are supported')
    base = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    meshes = {}
    for kind in ('living','straw'):
        data = json.loads((directory/(kind+'.mesh.json')).read_text())
        if data.get('schema') != 'mattekar.authored-static-mesh.v1' or data.get('spdx_license') != 'MIT':
            raise ValueError('Expected an authored MIT mesh payload')
        limit, height = (.5,1) if kind=='straw' else (1.1,3.25)
        if any(x*x+y*y+(z*height)**2 > limit*limit for x,y,z in data['vertices']):
            raise ValueError('Candidate exceeds the existing clearance envelope')
        meshes[kind] = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(x*100,-y*100,z*100) for x,y,z in data['vertices']],
            [i for triangle in data['triangles'] for i in triangle],
            [unreal.LinearColor(*row) for row in data['colors']],
            [unreal.Vector2D(*row) for row in data['uvs']],base, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not meshes[kind]:
            raise RuntimeError('Failed to build '+kind)
    state = dict(originals=[], actors=[], meshes=meshes, tick=None)
    unreal._holtburg_grass_shapes = state
    try:
        counts = {}
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
            for component in actor.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
                tags = str(component.component_tags)
                kind = ('living' if 'species/holtburg-fine-grass' in tags else
                        'straw' if 'species/holtburg-dry-grass' in tags else None)
                if not kind:
                    continue
                if component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Expected collisionless dressing')
                transforms = [component.get_instance_transform(i,True)
                              for i in range(component.get_instance_count())]
                clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,meshes[kind],transforms)
                if not clone:
                    raise RuntimeError('Failed to instance '+kind)
                state['actors'].append(clone.get_owner())
                clone.get_owner().tags = ['HoltburgGrassShapeAudition']
                clone.set_material(0,component.get_material(0))
                clone.set_cast_shadow(component.get_editor_property('cast_shadow'))
                custom_count = component.get_editor_property('num_custom_data_floats')
                custom = component.get_editor_property('per_instance_sm_custom_data')
                clone.set_num_custom_data_floats(custom_count)
                if custom_count and custom:
                    clone.set_editor_property('per_instance_sm_custom_data',custom)
                    clone.set_custom_data_value(0,0,custom[0],True)
                state['originals'].append((component,component.is_visible()))
                component.set_visibility(False)
                counts[kind] = counts.get(kind,0)+component.get_instance_count()
        if not state['originals']:
            raise RuntimeError('No loaded Holtburg grass')
        def on_tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
                restore()
        state['tick'] = unreal.register_slate_post_tick_callback(on_tick)
        print('GRASS_SHAPES',counts)
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
