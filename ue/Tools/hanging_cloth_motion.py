"""Hang a textile in the shared cloth wind: tied along its rod, and kept out of the wall behind it.

UV1.x of the mesh is how far each vertex swings, as a share of 100 cm, and UV1.y is
1 for a cloth against a wall, 0 for one that hangs clear on a post, and 2 for one of a pair that hang back to back
with a pole between them.
"""
from pathlib import Path

import unreal

from autumn_birch_material import custom
from canvas_pavilion_material import add_cloth_motion
from material_graph_edit import interpolated, mesh_position, quiet
from precision_field import add_world_origin_cm

# AcPrimitiveDataSlots::WallSide: which way along its own Y a cloth faces its room.
WALL_SIDE_DATA = 12
# ClothIdleCm, found by name on hanging cloth only. Trees use this slot for WinterPoseBaked.
IDLE_DATA = 16
FARTHEST_CM = 135.
WIND = 'SourceArt/Mattekar/Rendition/Holtburg/CanvasPavilion/pavilion-wind.hlsl'

# Neighbours a few metres apart would ride the same gust, which is 36 m long. Slide each along it by its place.
PLACE = """
float2 At = Object.xy + WorldOrigin.xy;
float Turn = sin(dot(At, float2(.0137, .0093))) + .6*sin(dot(At, float2(.031, -.023)));
return Position + float3(700*Turn, 430*Turn, 0);
"""

# The pavilion's canvas is pinned all round and moves 40 cm at most. A cloth on a rod swings farther: this much
# for a weight of one. It swings across its own face and hardly in its own plane, where it is stiff and where a
# post's pole stands. Whatever the wind's heading, a wall turns it out into the room, so the cloth only ever
# leaves the wall. Of a pair, the cloth on the lee side blows out and the other only stirs, clear of the pole
# between them. A breeze stirs hanging cloth more than its share of a storm would. The hem rises as it swings:
# the cloth does not stretch.
SWING = """
if (dot(Wind, Wind) < 1e-8) return float3(0, 0, 0);
float Roll = 1 + .32*sin(6*UV.y + 2.5*UV.x - 2.1*Time + .004*Shifted.x);
bool Pair = Hung.y > 1.5;
float2 Room = normalize(Axis.xy)*((Pair ? Model.y : Side) < 0 ? -1 : 1);
float2 Along = float2(-Room.y, Room.x);
float Face = dot(Wind.xy, Room);
float Edge = dot(Wind.xy, Along);
float Out = Pair ? max(Face, -.2*Face) + .45*abs(Edge) :
    Hung.y < .5 ? Face + 1.1*Edge*sin(2.3*Time - 5*UV.y + .004*Shifted.x) : abs(Face) + .5*abs(Edge);
float Stir = pow(clamp(length(Weather.xy), .3, 1), -.35);
float2 Swung = 2.5*Stir*(Room*Out*Roll + Along*(Hung.y < .5 || Pair ? .1 : .2)*Edge);
return float3(Swung, .5*Wind.z + dot(Swung, Swung)/600);
"""

# A vertex offset leaves the normals at rest. Lean them by what the wind did to the surface.
LEAN = """
float3 Still = cross(ddx(Model), ddy(Model));
float3 Blown = cross(ddx(Model + Swing), ddy(Model + Swing));
if (min(dot(Still, Still), dot(Blown, Blown)) < 1e-12) return float3(0, 0, 0);
return clamp(normalize(Blown) - normalize(Still), -.5, .5);
"""


ROOM_DRIFT = """
if (IdleCm <= 0) return Motion;
// Use the same pin mask as pavilion-wind, even when the outdoor field is completely still.
float Weight = Tint.r <= .04045 ? Tint.r/12.92 : pow((Tint.r+.055)/1.055,2.4);
if (floor(Tint.a*10+.5) != 1 || Reduced > .5) return float3(0,0,0);
// Each sheet keeps its own phase across world origin shifts. The pin weight grows
// down the sheet, so the hem follows the shoulder with a small travelling fold.
float2 At = Object.xy + WorldOrigin.xy;
float Phase = dot(At, float2(.0173, -.0121));
float Down = saturate(Weight);
float LocalTime = Time - .65*Down;
float Drift = .52 + .35*sin(1.05*LocalTime + Phase) + .13*sin(1.67*LocalTime - .73*Phase);
float Ripple = .035*sin(2.1*LocalTime + Phase - 8*Down);
float Out = IdleCm * Down * saturate(Drift + Ripple);
return float3(Axis.xy * (Side < 0 ? -Out : Out), Out*Out/600);
"""


def room_drift(material, motion, tint, axis=None, side=None):
    """Only a sheltered placement sets ClothIdleCm. Its wall clearance supplies the outward sign."""
    editing = unreal.MaterialEditingLibrary

    def node(kind, **settings):
        value = editing.create_material_expression(material, kind)
        for key, setting in settings.items():
            quiet(value, key, setting)
        return value

    if axis is None:
        axis = node(unreal.MaterialExpressionTransform,
                    transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
                    transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        across = node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0., 1., 0., 1.))
        if not editing.connect_material_expressions(across, '', axis, ''):
            raise RuntimeError('Cannot turn the banner away from its wall')
    side = side or node(unreal.MaterialExpressionScalarParameter, parameter_name='WallSide', default_value=0.,
                        use_custom_primitive_data=True, primitive_data_index=WALL_SIDE_DATA)
    idle = node(unreal.MaterialExpressionScalarParameter, parameter_name='ClothIdleCm', default_value=0.,
                use_custom_primitive_data=True, primitive_data_index=IDLE_DATA)
    reduced = node(unreal.MaterialExpressionCollectionParameter)
    reduced.set_editor_property('collection', unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather'))
    reduced.set_editor_property('parameter_name', 'BiomeReducedMotion')
    origin = add_world_origin_cm(lambda kind, x, y: node(kind), '/Game/Mattekar/RuntimeContent/MPC_AcWorld', 0, 0)
    return custom(material, 'Sheltered cloth drift', ROOM_DRIFT, [
        ('Motion', motion, ''), ('Tint', tint, ''), ('Axis', axis, ''), ('Side', side, ''),
        ('IdleCm', idle, ''), ('Reduced', reduced, ''), ('Object', node(unreal.MaterialExpressionObjectPositionWS), ''),
        ('WorldOrigin', origin, ''), ('Time', node(unreal.MaterialExpressionTime), '')])


def hang(material, bindings, side=None, *, building=False):
    """Drive the material's world position offset, and make the surface normal in `bindings` follow it.

    `side` is a node for a mesh whose cloths face opposite ways; without it the side is the placement's own.
    """
    editing = unreal.MaterialEditingLibrary

    def node(kind, **settings):
        value = editing.create_material_expression(material, kind)
        for key, setting in settings.items():
            quiet(value, key, setting)
        return value

    def turned(vector, source, target):
        space = node(unreal.MaterialExpressionTransform, transform_source_type=source, transform_type=target)
        if not editing.connect_material_expressions(vector, '', space, ''):
            raise RuntimeError('Cannot turn a hanging cloth vector')
        return space

    sources, targets = unreal.MaterialVectorCoordTransformSource, unreal.MaterialVectorCoordTransform
    position = node(unreal.MaterialExpressionWorldPosition)
    hung = node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=1)
    # Across and down the cloth by position, not by paint: a back sheet painted the other way round, and a
    # cord whose paint runs along it, keep step with the cloth they are sewn to.
    place = custom(material, 'Place on the hanging cloth', 'return Model.xz*float2(.005, .004);', [
        ('Model', mesh_position(material, position), '')], unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    origin = add_world_origin_cm(lambda kind, x, y: node(kind), '/Game/Mattekar/RuntimeContent/MPC_AcWorld', 0, 0)
    shifted = custom(material, 'Neighbouring cloths out of step', PLACE, [
        ('Position', position, ''), ('Object', node(unreal.MaterialExpressionObjectPositionWS), ''),
        ('WorldOrigin', origin, '')])
    # The shared wind reads an sRGB weight in red and the cloth role in alpha.
    tint = custom(material, 'Hanging cloth weight', """
float R = saturate(Hung.x);
R = R <= .0031308 ? 12.92*R : 1.055*pow(R, 1/2.4) - .055;
return float4(R, 0, 0, .1);""", [('Hung', hung, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    # The way the whole cloth faces stands in for its normals, which part its two sheets and its cords at the hem.
    axis = turned(node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0., 1., 0., 1.)),
                  sources.TRANSFORMSOURCE_INSTANCE, targets.TRANSFORM_WORLD)
    add_cloth_motion(material, tint, dict(UV=place, P=shifted, NormalWS=axis), Path(unreal.Paths.project_dir())/WIND)
    wind = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    side = side or node(unreal.MaterialExpressionScalarParameter, parameter_name='WallSide', default_value=0.,
                        use_custom_primitive_data=True, primitive_data_index=WALL_SIDE_DATA)
    weather = node(unreal.MaterialExpressionCollectionParameter)
    weather.set_editor_property('collection', unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather'))
    weather.set_editor_property('parameter_name', 'BiomeWind')
    swing = custom(material, 'Cloth swings out of its wall', SWING, [
        ('Wind', wind, ''), ('Hung', hung, ''), ('UV', place, ''), ('Axis', axis, ''), ('Side', side, ''),
        ('Model', mesh_position(material, position), ''),
        ('Shifted', shifted, ''), ('Weather', weather, ''), ('Time', node(unreal.MaterialExpressionTime), '')])
    if building:
        swing = room_drift(material, swing, tint, axis, side)
    if not editing.connect_material_property(swing, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot hang the cloth in the wind')
    quiet(material, 'max_world_position_offset_displacement', FARTHEST_CM)
    lean = custom(material, 'What the wind does to the normals', LEAN, [
        ('Model', bindings['Model'], ''),
        ('Swing', interpolated(material, turned(swing, sources.TRANSFORMSOURCE_WORLD, targets.TRANSFORM_LOCAL)), '')])
    bindings['NormalWS'] = custom(material, 'Normals follow the hanging cloth', 'return NormalWS + Lean;', [
        ('NormalWS', bindings['NormalWS'], ''),
        ('Lean', turned(lean, sources.TRANSFORMSOURCE_LOCAL, targets.TRANSFORM_WORLD), '')])
