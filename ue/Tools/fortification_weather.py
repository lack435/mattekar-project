"""Layer shared, coverage-aware rain over the accepted dry fort finish."""
from pathlib import Path

import unreal
import surface_weather_graph as weather
from material_graph_edit import quiet

RUNTIME = '/Game/Mattekar/RuntimeContent'
RESPONSE = dict(SurfaceResponseStrength=1.5, SurfaceVerticalResponse=.60,
                SurfaceExteriorWallResponse=.70, SurfacePorosity=.65,
                SurfaceWetDarkeningTarget=.64, SurfaceWetRoughnessTarget=.40,
                SurfaceWetSpecularTarget=.55)


def compose(surface, source):
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    # Keep each dry channel's output pin, not only its node (#3377).
    dry = {name: weather.property_source(surface, value)
           for name, value in (('color', prop.MP_BASE_COLOR),
                               ('roughness', prop.MP_ROUGHNESS),
                               ('specular', prop.MP_SPECULAR),
                               ('normal', prop.MP_NORMAL))}
    if not all(dry.values()) or surface.get_editor_property('tangent_space_normal'):
        raise RuntimeError('Fort weather requires complete world-space dry shading')

    def custom(description, code, sources, output_type):
        node = editing.create_material_expression(surface, unreal.MaterialExpressionCustom)
        quiet(node, 'description', description)
        quiet(node, 'code', code)
        quiet(node, 'output_type', output_type)
        pins = []
        for name in sources:
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', name)
            pins.append(pin)
        quiet(node, 'inputs', pins)
        for name, source in sources.items():
            if not editing.connect_material_expressions(source, '', node, name):
                raise RuntimeError('Cannot connect fort weather input: '+name)
        return node

    normal = editing.create_material_expression(surface, unreal.MaterialExpressionVertexNormalWS)
    uv = editing.create_material_expression(surface, unreal.MaterialExpressionTextureCoordinate)
    weather.compose_wet_only(surface, dry['color'], '', RUNTIME+'/MF_AcSurfaceWeather',
        RUNTIME+'/MPC_AcWorld', RUNTIME+'/T_AcCoverageDefault', allow_snow=False,
        dry_roughness_source=dry['roughness'], dry_specular_source=dry['specular'],
        world_normal_source=normal)
    runoff_found = False
    for node in editing.get_material_expressions(surface):
        if isinstance(node, unreal.MaterialExpressionScalarParameter):
            name = str(node.get_editor_property('parameter_name'))
            if name in RESPONSE:
                quiet(node, 'default_value', RESPONSE[name])
        elif (isinstance(node, unreal.MaterialExpressionCustom) and
              node.get_editor_property('description') == 'Object-anchored gravity-steered roof runoff'):
            # Fort walls need vertical trickles as well as sloped runoff. Keep
            # the shared graph's blue output reserved for upward rain impacts.
            quiet(node, 'description', 'Fort gravity-steered wall and timber runoff')
            # As on the shared runoff: dry or rain-free draws skip the stream
            # work on the draw-uniform gate, never on the per-pixel one, whose
            # quads would split around fwidth (#2542). The payload stays verbatim.
            code = (source/'wall-runoff.hlsl').read_text(encoding='ascii')
            quiet(node, 'code', '[branch] if (UniformGate <= .001) return float4(0,0,0,0);\n' + code)
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', 'UV')
            quiet(node, 'inputs', [*node.get_editor_property('inputs'), pin])
            editing.connect_material_expressions(uv, '', node, 'UV')
            runoff_found = True
    if not runoff_found:
        raise RuntimeError('Shared weather graph no longer exposes its runoff stage')

    # Add only the water perturbation in world space. A dry (0,0,1) rain
    # normal yields an exact zero delta, preserving authored stone shoulders
    # and grain without a round trip through the mesh's UV tangent frame.
    rain = editing.get_material_property_input_node(surface, prop.MP_NORMAL)
    delta = custom('Fort rain normal delta', 'return Rain-float3(0,0,1);',
                   {'Rain': rain}, unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    world_delta = editing.create_material_expression(surface, unreal.MaterialExpressionTransform)
    quiet(world_delta, 'transform_source_type',
          unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    quiet(world_delta, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    editing.connect_material_expressions(delta, '', world_delta, '')
    combined = custom('Fort authored detail plus rain film',
        'return normalize(Dry+Delta);', {'Dry': dry['normal'], 'Delta': world_delta},
        unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    editing.connect_material_property(combined, '', prop.MP_NORMAL)

    roughness = editing.get_material_property_input_node(surface, prop.MP_ROUGHNESS)
    bounded = custom('Porous fort materials retain a rough wet surface',
        'float role=floor(UV.x+.0001); '
        'float floorValue=role<1.5 || role>6.5 ? .42 : (role<2.5 ? .34 : (role<4.5 ? .85 : .30)); '
        'return max(WetRoughness,min(DryRoughness,floorValue));',
        {'UV': uv, 'WetRoughness': roughness, 'DryRoughness': dry['roughness']},
        unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    editing.connect_material_property(bounded, '', prop.MP_ROUGHNESS)
