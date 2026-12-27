"""Per-blade contact and wind on the three walk-through DarkMoss cushions."""
import unreal

from biome_motion_material import REST_SLOTS
from seasonal_vegetation_material import WINTER_WIND_INDEX, custom_node, instance_position


def compose(material, bindings, stable, source):
    editing = unreal.MaterialEditingLibrary
    collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather')

    def node(cls):
        return editing.create_material_expression(material, cls)

    def uv(index):
        value = node(unreal.MaterialExpressionTextureCoordinate)
        value.set_editor_property('coordinate_index', index)
        return value

    def parameter(name):
        value = node(unreal.MaterialExpressionCollectionParameter)
        value.set_editor_property('collection', collection)
        value.set_editor_property('parameter_name', name)
        return value

    def custom(name, code, inputs, size=3):
        kind = getattr(unreal.CustomMaterialOutputType, f'CMOT_FLOAT{size}')
        return custom_node(material, name, code, [(k, v, '') for k, v in inputs.items()], kind, -1200, 400)

    # Both sides of a blade share its pivot, rest direction and contact.
    xy, za, shape = uv(1), uv(2), uv(3)
    root = custom('Leaf base (cm)', 'return 100.0*float3(XY,ZA.x);', dict(XY=xy, ZA=za))
    ahead = custom('Rest direction', 'float a=ZA.y*6.2831853; return Base+100*float3(cos(a),sin(a),0);',
                   dict(Base=root, ZA=za))
    pivot = instance_position(material, root, True, -1600, 0)
    tip = instance_position(material, ahead, True, -1600, 180)
    # Reuse the vegetation sway radius slot. These mounds have no winter pose.
    radius = node(unreal.MaterialExpressionScalarParameter)
    radius.set_editor_property('parameter_name', 'MoundWindRadiusCm')
    radius.set_editor_property('use_custom_primitive_data', True)
    radius.set_editor_property('primitive_data_index', WINTER_WIND_INDEX)
    inputs = dict(Viewer=parameter('WindView'), Radius=radius,
                  Pivot=pivot, Ahead=tip, Shape=shape, Anchor=root,
                  Clock=node(unreal.MaterialExpressionTime), Wind=parameter('BiomeWind'),
                  Reduced=parameter('BiomeReducedMotion'), Bounds=parameter('BiomeRestBounds'))
    for i in range(REST_SLOTS):
        for prefix, slot in (('Center', ''), ('Size', 'Extent'), ('Age', 'Spring')):
            inputs[prefix+str(i)] = parameter(f'BiomeRest{slot}{i}')
    code = (source/'darkmoss_motion.hlsl').read_text(encoding='ascii')
    calls = '\n'.join(f'MOUND_BODY(Center{i},Size{i},Age{i})' for i in range(REST_SLOTS))
    motion = custom('Rooted mound response', code.replace('// BODY_SLOTS', calls), inputs, 4)
    rotate = """
float a = length(Turn.xyz);
float3 axis = Turn.xyz / max(a, .00001);
float s, c;
sincos(a,s,c);
float3 rotated = c*r + s*cross(axis,r) + (1-c)*axis*dot(axis,r);
"""
    offset = custom('Turn leaves about the pressed bed', 'float3 r=Position-Pivot;'+rotate+
                    'return rotated-r-float3(0,0,Turn.w);',
                    dict(Position=stable, Pivot=pivot, Turn=motion))
    if not editing.connect_material_property(offset, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect mound displacement')

    # Blade normals turn rigidly. On the bed transport the smooth normal
    # through the varying vertical displacement using its surface gradient.
    varying = node(unreal.MaterialExpressionVertexInterpolator)
    if not editing.connect_material_expressions(motion, '', varying, ''):
        raise RuntimeError('Cannot interpolate the mound turn')
    bindings['NormalWS'] = custom('Pressed moss and blade normals', 'float3 r=N;'+rotate+"""
float3 dx=ddx(Position), dy=ddy(Position);
float3 x=cross(dy,N), y=cross(N,dx);
float d=dot(dx,x);
float3 grad=(x*ddx(Turn.w)+y*ddy(Turn.w))*(abs(d)>1e-6?rcp(d):0);
return UV.y < -.5 ? normalize(N+N.z*grad) : rotated;
""", dict(N=bindings['NormalWS'], Turn=varying, Position=stable, UV=bindings['UV']))
