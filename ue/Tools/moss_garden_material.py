"""Saved moss finishes and rooted motion; shared weather remains the wind owner."""
from pathlib import Path
import unreal
from material_graph_edit import batch, quiet, surface_node
from material_weather_intent import exempt
import precision_field

# The least common multiple of surface.hlsl's texture tiles: P/150, P/85 and P/80.
TEXTURE_TILE_PERIOD_CM = 20400.


def create(textures, source, kind):
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    with batch(material):
        quiet(material, 'two_sided', kind==3)
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        quiet(material, 'dithered_lod_transition', True)
        def node(cls):
            return editing.create_material_expression(material, cls)
        def link(value, target, pin):
            if not editing.connect_material_expressions(value, '', target, pin):
                raise RuntimeError('Cannot connect moss material '+pin)
        create = lambda cls, x, y: editing.create_material_expression(material, cls, x, y)
        world = '/Game/Mattekar/RuntimeContent/MPC_AcWorld'
        # Far from the world's origin a 32-bit absolute position steps by .25 cm or more, which
        # corrupts surface.hlsl's derivative normals and texture coordinates up close (#3867). P is
        # the small rebased position plus the origin wrapped by a whole number of texture tiles,
        # so it maps textures exactly as the absolute position does. The noise reads the exact
        # LWCLocal form of the absolute position (#3975).
        absolute = precision_field.add_world_position_cm(create, world, 0, 0)
        shading = precision_field.add_tile_anchored_position_cm(create, world, TEXTURE_TILE_PERIOD_CM, 0, 200)
        role = node(unreal.MaterialExpressionConstant); quiet(role, 'r', kind)
        color = node(unreal.MaterialExpressionVertexColor)
        bindings = dict(P=shading, Local=absolute, Model=absolute, Kind=role,
                        Camera=node(unreal.MaterialExpressionCameraVectorWS), Vertex=(color, 'A'),
                        ShellNormal=node(unreal.MaterialExpressionVertexNormalWS), GrowthTint=color)
        for family, maps in textures.items():
            for channel, texture in maps.items():
                value = node(unreal.MaterialExpressionTextureObject)
                value.set_editor_property('texture', texture)
                bindings[family.title()+channel.title()] = value
        outputs = (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('AO', 1), ('Metallic', 1))
        surface = surface_node(material, (source/'surface.hlsl').read_text(encoding='ascii'), bindings, outputs)
        quiet(surface['Colour'], 'include_file_paths', [precision_field.INCLUDE])
        for name, prop in (('Colour', unreal.MaterialProperty.MP_BASE_COLOR), ('Normal', unreal.MaterialProperty.MP_NORMAL),
                           ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS), ('AO', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION),
                           ('Metallic', unreal.MaterialProperty.MP_METALLIC)):
            editing.connect_material_property(surface[name], '', prop)
        if kind==3:
            quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
            transmission = node(unreal.MaterialExpressionMultiply); quiet(transmission, 'const_b', .22)
            link(surface['Colour'], transmission, 'A')
            editing.connect_material_property(transmission, '', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
            add_motion(material, source/'wind.hlsl')
    return exempt(material, 'interior')


def add_motion(material, shader):
    editing = unreal.MaterialEditingLibrary
    def node(cls):
        return editing.create_material_expression(material, cls)
    def link(value, target, pin):
        if not editing.connect_material_expressions(value, '', target, pin):
            raise RuntimeError('Cannot connect rooted wind '+pin)
    bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate),
                    Position=node(unreal.MaterialExpressionWorldPosition), Time=node(unreal.MaterialExpressionTime))
    plane = node(unreal.MaterialExpressionTextureCoordinate); quiet(plane, 'coordinate_index', 1)
    zero = node(unreal.MaterialExpressionConstant); quiet(zero, 'r', 0)
    endpoint = node(unreal.MaterialExpressionAppendVector); link(plane, endpoint, 'A'); link(zero, endpoint, 'B')
    root = node(unreal.MaterialExpressionConstant3Vector); quiet(root, 'constant', unreal.LinearColor(0, 0, 0, 0))
    for name, value in (('PlaneRoot', root), ('PlaneEnd', endpoint)):
        transform = node(unreal.MaterialExpressionTransformPosition)
        quiet(transform, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(transform, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(value, transform, '')
        bindings[name] = transform
    for family, parameters in (('Weather', {'Wind':'BiomeWind', 'Reduced':'BiomeReducedMotion', 'PhaseOffset':'WindPhaseOffset'}),
                               ('World', {'WorldOrigin':'WorldOriginCm'})):
        collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_Ac'+family)
        if not collection:
            raise RuntimeError('Missing shared wind collection '+family)
        for name, parameter in parameters.items():
            value = node(unreal.MaterialExpressionCollectionParameter)
            value.set_editor_property('collection', collection); value.set_editor_property('parameter_name', parameter)
            bindings[name] = value
    custom = node(unreal.MaterialExpressionCustom)
    custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('include_file_paths', ['/Plugin/AcBridge/Private/AcWindField.ush'])
    pins = []
    for name in bindings:
        pin = unreal.CustomInput(); pin.set_editor_property('input_name', name); pins.append(pin)
    custom.set_editor_property('inputs', pins)
    custom.set_editor_property('code', Path(shader).read_text(encoding='ascii'))
    for name, value in bindings.items():
        link(value, custom, name)
    if not editing.connect_material_property(custom, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect vine motion')
