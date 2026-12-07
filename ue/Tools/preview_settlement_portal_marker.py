"""Reversible bronze marker study; retain native placement and physics.

The shared art preview session owns native visibility, weather, comparisons and
camera restoration. The figure follows retail's float/spin; its footing stays fixed.
"""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview
from material_graph_edit import batch, mesh_position, quiet
from preview_holtburg_pedestal import material as plinth_material
import authored_roof_weather as weather
from settlement_marker_mesh import split_footing

STATE = '_settlement_portal_column_study'
FINISH = '/Game/Mattekar/Rendition/Holtburg/Town/M_pedestal'
COLUMN_SLOTS = {2: 'surface_0x08000725', 3: 'surface_0x0800073B', 16: 'surface_0x08000B07'}
DEFAULT_AT = [2452005.6, -1909176.9, 4870.0]
BRONZE_SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Town/pedestal.hlsl'


def bronze_material():
    """Anchor the original finish to each mesh, then compose world-space weather.

    The roof composer reads input nodes, then uses their primary output. Give
    each additional custom output its own node before composing weather.
    """
    result = plinth_material(BRONZE_SOURCE.read_text(encoding='ascii'))
    editing = unreal.MaterialEditingLibrary
    with batch(result):
        surface = editing.get_material_property_input_node(result, unreal.MaterialProperty.MP_BASE_COLOR)
        world = editing.create_material_expression(result, unreal.MaterialExpressionWorldPosition)
        normal = editing.create_material_expression(result, unreal.MaterialExpressionPreSkinnedNormal)
        interpolated = editing.create_material_expression(result, unreal.MaterialExpressionVertexInterpolator)
        camera = editing.create_material_expression(result, unreal.MaterialExpressionCameraVectorWS)
        local_camera = editing.create_material_expression(result, unreal.MaterialExpressionTransform)
        quiet(local_camera, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        quiet(local_camera, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        # Position, facing and relief must share the same frame. Instance space
        # also follows the per-instance transform used by the reversible preview.
        for source, output, target, pin in (
                (mesh_position(result, world), '', surface, 'World'),
                (normal, '', interpolated, ''), (interpolated, '', surface, 'Normal'),
                (camera, '', local_camera, ''), (local_camera, '', surface, 'Camera')):
            if not editing.connect_material_expressions(source, output, target, pin):
                raise RuntimeError('Cannot anchor bronze input ' + pin)
        for prop, output in ((unreal.MaterialProperty.MP_ROUGHNESS, 'SurfaceRoughness'),
                             (unreal.MaterialProperty.MP_NORMAL, 'SurfaceNormal')):
            source = editing.get_material_property_input_node(result, prop)
            if prop == unreal.MaterialProperty.MP_NORMAL:
                # The shader perturbs the model normal; lighting and rain need
                # that result rotated back into the current instance's world frame.
                relay = editing.create_material_expression(result, unreal.MaterialExpressionTransform)
                quiet(relay, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
                quiet(relay, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            else:
                relay = editing.create_material_expression(result, unreal.MaterialExpressionReroute)
            if not (editing.connect_material_expressions(source, output, relay, '')
                    and editing.connect_material_property(relay, '', prop)):
                raise RuntimeError('Cannot preserve bronze dry output ' + output)
        weather.compose_exterior(result, {'response': weather.IRON})
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:
        raise RuntimeError('Bronze material failed: ' + str(errors))
    return result


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    if preview.valid(state['column']):
        state['column'].get_owner().destroy_actor()
    if preview.valid(state.get('statue')):
        state['statue'].get_owner().destroy_actor()
    state['session'].restore()
    setattr(unreal, STATE, None)


def invisible_material():
    material = unreal.new_object(unreal.Material)
    with batch(material):
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(material, 'used_with_instanced_static_meshes', True)
        zero = unreal.MaterialEditingLibrary.create_material_expression(material, unreal.MaterialExpressionConstant)
        zero.set_editor_property('r', 0.0)
        unreal.MaterialEditingLibrary.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Marker mask failed: ' + str(errors))
    return material


def find_source(world, at):
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    target = unreal.Vector(*at) - unreal.Vector(origin.x, origin.y, origin.z)
    found = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not component.static_mesh or isinstance(component, unreal.InstancedStaticMeshComponent):
                continue
            if (component.get_world_location() - target).length() > 1.0:
                continue
            names = [str(name) for name in component.get_material_slot_names()]
            if len(names) == 19 and all(names[i] == name for i, name in COLUMN_SLOTS.items()):
                found.append(component)
    if len(found) != 1:
        raise ValueError('Expected one matching native marker at ' + str(at) + '; found ' + str(len(found)))
    return found[0]


def apply(directory, lod=0, at=None):
    directory = Path(directory).resolve()
    if 'reference' in {part.lower() for part in directory.parts}:
        raise ValueError('Use authored exports only')
    if not 0 <= lod <= 3:
        raise ValueError('LOD must be 0 through 3')
    data = json.loads((directory / ('column-lod' + str(lod) + '.mesh.json')).read_text(encoding='ascii'))
    if (data['schema'] != 'mattekar.authored-static-mesh.v1' or data['spdx_license'] != 'MIT'
            or data['native_identity'] != '02000BA5' or data['replaced_part'] != 17
            or data['material'] != FINISH):
        raise ValueError('Wrong authored marker payload')
    if not all(-85.5 < x < 85.5 and -85.5 < y < 85.5 and -2.1 <= z <= 916.7
               for x, y, z in data['vertices']):
        raise ValueError('Marker column exceeds its fit envelope')
    figure = json.loads((directory / ('statue-lod' + str(lod) + '.mesh.json')).read_text(encoding='ascii'))
    if (figure['schema'] != 'mattekar.authored-static-mesh.v1' or figure['spdx_license'] != 'MIT'
            or figure['native_identity'] != '02000BA5' or figure['replaced_parts'] != list(range(17))
            or figure['material'] != FINISH):
        raise ValueError('Wrong authored statue payload')
    if not all(-105 < x < 105 and -33 < y < 33 and 915.5 < z < 1110
               for x, y, z in figure['vertices']):
        raise ValueError('Marker statue exceeds its fit envelope')
    data, figure = split_footing(data, figure)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise ValueError('Start PIE first')
    at = list(at or DEFAULT_AT)
    source = find_source(world, at)
    material = bronze_material()
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], [i for tri in data['triangles'] for i in tri],
        [unreal.LinearColor(*v) for v in data['colors']], [unreal.Vector2D(*v) for v in data['uvs']], material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Authored column mesh creation failed')
    statue_mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in figure['vertices']], [i for tri in figure['triangles'] for i in tri],
        [unreal.LinearColor(*v) for v in figure['colors']], [unreal.Vector2D(*v) for v in figure['uvs']], material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not statue_mesh:
        raise RuntimeError('Authored statue mesh creation failed')
    mask = invisible_material()
    restore()
    preview.apply(dict(component=source.get_path_name(), at=at, materials={slot: mask for slot in range(19)}))
    session = preview.current()
    column = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [source.get_world_transform()], False)
    if not column:
        session.restore()
        raise RuntimeError('Authored column preview failed')
    statue = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, statue_mesh, [source.get_world_transform()], False)
    if not statue:
        column.get_owner().destroy_actor()
        session.restore()
        raise RuntimeError('Authored statue preview failed')
    bound = session.weather_material(material, preview.native_weather(source))
    if isinstance(bound, unreal.MaterialInstanceDynamic):
        bound.set_scalar_parameter_value(weather.EXTERIOR_GATE, 1.0)
    for component in (column, statue):
        component.get_owner().tags = [preview.TAG, 'SettlementPortalMarkerStudy']
        component.set_material(0, bound)
        component.set_editor_property('lighting_channels', source.get_editor_property('lighting_channels'))
        assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    motion = unreal.AcHoltburgPreviewLibrary.attach_settlement_marker_motion(
        source, statue, min(v[2] for v in figure['vertices']))
    if not motion:
        column.get_owner().destroy_actor()
        statue.get_owner().destroy_actor()
        session.restore()
        raise RuntimeError('Native marker motion binding failed')
    state = dict(session=session, source=source, column=column, statue=statue, mesh=mesh,
                 statue_mesh=statue_mesh, motion=motion, mask=mask, tick=None, lod=lod,
                 transform=source.get_world_transform())
    setattr(unreal, STATE, state)

    def tick(_delta):
        if (preview.world() != world or not preview.valid(source) or not preview.valid(column) or not preview.valid(statue)
                or session.active_world != world or session.state in ('failed', 'restored')
                or session.state.startswith('suspended')):
            restore()
            return
        for component in (column, statue):
            component.set_visibility(not session.baseline and source.get_editor_property('visible'))
            preview.sync_primitive_data(source, component)
        target = source.get_world_transform()
        if not target.is_near_equal(state['transform']):
            column.update_instance_transform(0, target, True, True, True)
            state['transform'] = target

    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('SETTLEMENT_MARKER_PREVIEW ' + json.dumps(dict(lod=lod, triangles=len(data['triangles']),
          statue_triangles=len(figure['triangles']),
          component=source.get_path_name(), bronze_recipe=BRONZE_SOURCE.name,
          material='transient corrected exterior graph', native_figure=False,
          motion='native cursor / exact keys', collision='unchanged')))


if __name__ == '__main__':
    if sys.argv[1] == 'restore':
        restore()
    else:
        apply(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0)
