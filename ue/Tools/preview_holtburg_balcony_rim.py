"""Reversible oak rim and iron fasteners on the exposed tavern deck perimeter."""
from pathlib import Path
import math
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material, valid

# Product-owned measured deck boundary, relative to the tavern shell anchor.
EDGE = [(-950, -500), (-950, -750), (-580, -1125),
        (75, -1125), (450, -750), (450, -500)]


def restore():
    state = getattr(unreal, '_tavern_balcony_rim', None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor):
            actor.destroy_actor()
    unreal._tavern_balcony_rim = None


def preview(source):
    restore()
    patch = unreal._holtburg_tavern_patch
    exterior = unreal._tavern_exterior
    owners = {c.get_path_name(): c for c, _, _, _ in exterior['originals']}
    if len(owners) != 1:
        raise RuntimeError('Expected one loaded tavern exterior')
    owner = next(iter(owners.values()))
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    build = runpy.run_path(str(source))['build']
    source = Path(source)
    shader = Path(unreal.Paths.project_saved_dir()) / 'balcony-rim-audition.hlsl'
    shader.write_text(source.with_name('tavern_surface.hlsl').read_text(encoding='ascii') + '\n'
                      + source.with_name('balcony_rim_finish.hlsl').read_text(encoding='ascii'), encoding='ascii')
    # Add an instance-space axis so smooth dome shading follows each angled run.
    rim_material = material(patch['textures'], source.with_name('tavern_surface.hlsl'), 7)
    mel = unreal.MaterialEditingLibrary
    axis = mel.create_material_expression(rim_material, unreal.MaterialExpressionConstant3Vector)
    axis.set_editor_property('constant', unreal.LinearColor(0, -1, 0, 0))
    transform = mel.create_material_expression(rim_material, unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    if not mel.connect_material_expressions(axis, '', transform, ''):
        raise RuntimeError('Rivet instance-axis connection failed')
    for expression in unreal.ObjectIterator(unreal.MaterialExpressionCustom):
        if expression.get_outer() != rim_material:
            continue
        tail = expression.get_editor_property('code').rsplit('\n', 1)[1]
        inputs = list(expression.get_editor_property('inputs'))
        inp = unreal.CustomInput()
        inp.set_editor_property('input_name', 'RimOutward')
        expression.set_editor_property('inputs', inputs + [inp])
        if not mel.connect_material_expressions(transform, '', expression, 'RimOutward'):
            raise RuntimeError('Rivet smooth-normal connection failed')
        expression.set_editor_property('code', shader.read_text(encoding='ascii') + '\n' + tail)
    mel.recompile_material(rim_material)
    state = dict(patch=patch, exterior=exterior, actors=[], meshes=[], material=rim_material, tick=None, restore=restore)
    unreal._tavern_balcony_rim = state

    def direction(a, b):
        length = math.dist(a, b)
        return ((b[0] - a[0]) / length, (b[1] - a[1]) / length)

    def miter(u, v):
        return (u[0] * v[1] - u[1] * v[0]) / (1 + u[0] * v[0] + u[1] * v[1])

    try:
        total = 0
        for i, (a, b) in enumerate(zip(EDGE, EDGE[1:])):
            u = direction(a, b)
            start = miter(direction(EDGE[i-1], a), u) if i else 0
            end = miter(u, direction(b, EDGE[i+2])) if i+2 < len(EDGE) else 0
            data = build(math.dist(a, b), start_miter=start, end_miter=end, joint=(i == 2))
            mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
                [unreal.LinearColor(*c) for c in data['colors']],
                [unreal.Vector2D(*uv) for uv in data['uvs']], rim_material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError('Balcony rim mesh failed')
            state['meshes'].append(mesh)
            t = unreal.Transform(location=unreal.Vector(3255600+a[0]-origin.x, -3459600+a[1]-origin.y, 9750-origin.z),
                                 rotation=unreal.Rotator(yaw=math.degrees(math.atan2(u[1], u[0]))))
            c = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [t])
            if not c:
                raise RuntimeError('Balcony rim placement failed')
            actor = c.get_owner()
            actor.tags = ['TavernBalconyRimAudition']
            state['actors'].append(actor)
            total += len(data['triangles']) // 3

        def tick(_):
            if (unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world
                    or getattr(unreal, '_holtburg_tavern_patch', None) is not patch
                    or getattr(unreal, '_tavern_exterior', None) is not exterior
                    or not valid(owner)):
                restore()
                return
            for actor in state['actors']:
                if valid(actor):
                    actor.set_actor_hidden_in_game(not owner.is_visible() or owner.get_owner().hidden)

        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        tick(0)
        print('TAVERN_BALCONY_RIM', len(state['actors']), 'runs;', total, 'triangles; existing oak and iron; camera helper owns queries')
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1])
