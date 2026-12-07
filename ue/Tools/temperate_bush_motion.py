"""Compose the approved rooted wind and body contact for the two flowering bushes."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()) / 'Tools'))
from material_graph_edit import batch, quiet, require_no_play_session
from preview_cloud_vegetation import custom
from biome_motion_material import REST_SLOTS


def pressure(material, pivot, scale):
    """Read the existing footprints once at the plant root, not at each leaf."""
    editing = unreal.MaterialEditingLibrary
    collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather')

    def parameter(name):
        node = editing.create_material_expression(material, unreal.MaterialExpressionCollectionParameter)
        node.set_editor_property('collection', collection)
        node.set_editor_property('parameter_name', name)
        return node

    bindings = [('Pivot', pivot, ''), ('Scale', scale, ''),
                ('Bounds', parameter('BiomeRestBounds'), '')]
    for index in range(REST_SLOTS):
        bindings.extend([(f'Rest{index}', parameter(f'BiomeRest{index}'), ''),
                         (f'Extent{index}', parameter(f'BiomeRestExtent{index}'), '')])
    # The whole crown shares one smooth compression factor. A leaf crossing a
    # footprint boundary cannot rotate away from its neighbours and stretch.
    code = '''
float Margin=35.0*Scale;
float2 FromBounds=Pivot.xy-Bounds.xy;
if (Bounds.w<=0.0 || dot(FromBounds,FromBounds)>pow(Bounds.z+Margin,2.0)) return 0.0;
float Pressure=0.0;
#define BUSH_PRESS(C,E) [branch] if ((E).z>0.0) { \
    float Cs=cos((C).w), Sn=sin((C).w); float2 Rel=Pivot.xy-(C).xy; \
    float2 Box=float2(dot(Rel,float2(Cs,Sn)),dot(Rel,float2(-Sn,Cs))); \
    float2 Half=max((E).xy,1.0); float Gap=length(Box-clamp(Box,-Half,Half)); \
    float Along=(clamp(Box.x,-Half.x,Half.x)+Half.x)/(2.0*Half.x); \
    float Taper=(E).w>0.0 ? lerp(saturate((E).w-1.0),1.0,Along) : 1.0; \
    float HeightGate=1.0-smoothstep(100.0,160.0,Pivot.z-(C).z); \
    Pressure=max(Pressure,(1.0-smoothstep(0.0,Margin,Gap))*saturate((E).z)*Taper*HeightGate); }
'''
    code += '\n'.join(f'BUSH_PRESS(Rest{i},Extent{i})' for i in range(REST_SLOTS))
    code += '\n#undef BUSH_PRESS\nreturn saturate(Pressure*2.0);'
    return custom(material, 'Coherent bush pressure from existing footprints', code, bindings,
                  unreal.CustomMaterialOutputType.CMOT_FLOAT1)


def compose(material):
    require_no_play_session('Building flowering-bush motion')
    editing = unreal.MaterialEditingLibrary
    with batch(material) as graph:
        offset = editing.get_material_property_input_node(
            material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        inputs = dict(zip(editing.get_material_expression_input_names(offset),
                          editing.get_inputs_for_material_expression(material, offset)))
        if not all(name in inputs for name in ('Position', 'Pivot', 'Force')):
            raise RuntimeError('Rebuild the base bush material before composing its motion')
        # Use the shared shrub spring as raw wind force. Contact stays separate
        # from wind and compresses the crown coherently.
        for expression in list(editing.get_material_expressions(material)):
            if isinstance(expression, unreal.MaterialExpressionMaterialFunctionCall):
                function = expression.get_editor_property('material_function')
                if function and function.get_name() == 'MF_AcBiomeMotion':
                    for name, value in {'ContactResponse': -1, 'RawPush': 1,
                                        'SpringHz': 1, 'MotionStrength': 1}.items():
                        constant = editing.create_material_expression(
                            material, unreal.MaterialExpressionConstant)
                        quiet(constant, 'r', value)
                        assert editing.connect_material_expressions(
                            constant, '', expression, name)

        def instance_world(value):
            transform = editing.create_material_expression(
                material, unreal.MaterialExpressionTransformPosition)
            quiet(transform, 'transform_source_type',
                  unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(transform, 'transform_type',
                  unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            assert editing.connect_material_expressions(value, '', transform, '')
            return transform

        endpoints = []
        for point in ((0, 0, 0), (0, 0, 100)):
            constant = editing.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
            quiet(constant, 'constant', unreal.LinearColor(*point, 0))
            endpoints.append(instance_world(constant))
        scale = custom(material, 'Placed bush scale', 'return length(Up-Origin)/100.0;',
            [('Origin', endpoints[0], ''), ('Up', endpoints[1], '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        press = pressure(material, inputs['Pivot'], scale)
        # Use 70 percent of the previous 88-percent drop: 38.4 percent height remains.
        frame = custom(material, 'Bush up axis and compressed height',
            'return float4(normalize(Up-Origin),lerp(1.0,0.384,Pressure));',
            [('Origin', endpoints[0], ''), ('Up', endpoints[1], ''), ('Pressure', press, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        # At full pressure the upper crown spreads by 12 percent. Fade that
        # expansion over its first 10 authored centimetres, leaving the base
        # fixed. xyz carries the inverse-transpose shear for surface normals.
        spread = custom(material, 'Bounded bush canopy spread', '''
float3 Up=normalize(Frame.xyz), R=Position-Pivot;
float Height=dot(R,Up), FadeHeight=max(10.0*Scale,0.001);
float T=saturate(Height/FadeHeight);
float Gain=0.12*saturate(Pressure);
float S=1.0+Gain*T*T*(3.0-2.0*T);
float Ds=(Height>0.0 && Height<FadeHeight)?Gain*6.0*T*(1.0-T)/FadeHeight:0.0;
return float4((R-Up*Height)*(Ds/S),S);
''', [('Frame', frame, ''), ('Position', inputs['Position'], ''),
      ('Pivot', inputs['Pivot'], ''), ('Scale', scale, ''), ('Pressure', press, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        # These shrubs have a common root, not horizontal tree boughs. Bend
        # downwind about their up axis; preserve whole leaves above the rooted
        # transition instead of using each leaf's varying alpha as its angle.
        wind = custom(material, 'Rooted bush wind axis and angle', '''
float3 Up=normalize(Frame.xyz);
float3 Push=Force-Up*dot(Force,Up);
float Amount=length(Push);
float3 Axis=cross(Up,Push)/max(Amount,0.0001);
float Rise=max(dot(Position-Pivot,Up),0.0);
float Anchored=smoothstep(0.0,10.0*Scale,Rise);
return float4(Axis,0.4*tanh(Amount/25.0)*Anchored*Frame.w);
''', [('Frame', frame, ''), ('Force', inputs['Force'], 'WorldPositionOffset'),
      ('Position', inputs['Position'], ''), ('Pivot', inputs['Pivot'], ''),
      ('Scale', scale, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        offset = custom(material, 'Rooted bush contact and wind', '''
float3 Original=Position-Pivot, Up=normalize(BodyFrame.xyz);
float Height=dot(Original,Up);
float3 R=Original+Up*max(Height,0.0)*(BodyFrame.w-1.0)
    +(Original-Up*Height)*(BodySpread.w-1.0);
float S=sin(WindTurn.w), C=cos(WindTurn.w);
return R*C+cross(WindTurn.xyz,R)*S+WindTurn.xyz*dot(WindTurn.xyz,R)*(1-C)-Original;
''', [('Position', inputs['Position'], ''), ('Pivot', inputs['Pivot'], ''),
      ('BodyFrame', frame, ''), ('BodySpread', spread, ''), ('WindTurn', wind, '')])
        assert editing.connect_material_property(offset, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

        interpolated = editing.create_material_expression(
            material, unreal.MaterialExpressionVertexInterpolator)
        assert editing.connect_material_expressions(frame, '', interpolated, '')
        spread_interpolated = editing.create_material_expression(
            material, unreal.MaterialExpressionVertexInterpolator)
        assert editing.connect_material_expressions(spread, '', spread_interpolated, '')
        wind_interpolated = editing.create_material_expression(
            material, unreal.MaterialExpressionVertexInterpolator)
        assert editing.connect_material_expressions(wind, '', wind_interpolated, '')
        normal = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_NORMAL)

        def transform_normal(value, source, target):
            node = editing.create_material_expression(material, unreal.MaterialExpressionTransform)
            quiet(node, 'transform_source_type', source)
            quiet(node, 'transform_type', target)
            assert editing.connect_material_expressions(value, '', node, '')
            return node

        tangent = material.get_editor_property('tangent_space_normal')
        if tangent:
            normal = transform_normal(normal,
                unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
                unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        normal = custom(material, 'Low-bush press follows surface normals',
            'float3 Up=normalize(Frame.xyz); '
            'float Vertical=dot(N,Up); float3 Horizontal=N-Up*Vertical; '
            'float3 BodyNormal=normalize(Horizontal/Spread.w+'
            'Up*(Vertical-dot(Spread.xyz,Horizontal))/max(Frame.w,0.384)); '
            'float S=sin(WindTurn.w), C=cos(WindTurn.w); '
            'return normalize(BodyNormal*C+cross(WindTurn.xyz,BodyNormal)*S+'
            'WindTurn.xyz*dot(WindTurn.xyz,BodyNormal)*(1-C));',
            [('N', normal, ''), ('Frame', interpolated, ''),
             ('Spread', spread_interpolated, ''), ('WindTurn', wind_interpolated, '')])
        if tangent:
            normal = transform_normal(normal,
                unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
        assert editing.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    if graph.errors:
        raise RuntimeError('Low-bush contact shader: ' + str(graph.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Low-bush contact shader maps: ' + str(errors))
    print('BUSH_MOTION_READY', material.get_path_name())
    return material
