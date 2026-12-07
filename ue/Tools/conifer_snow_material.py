"""Resting snow on authored conifers, driven by a per-vertex weight baked in UV3.y."""
import unreal


def snow_weight_code(snow):
    lo, hi = snow['instance_range']
    exposure = '(1.0-UV.y)'
    if 'exponent' in snow:
        exposure = 'pow(saturate(1.0-UV.y),%.4g)' % snow['exponent']
    # Half-metre cells, wrapped to keep the sine argument small at world-scale coordinates.
    return ('float2 C=floor(Origin.xy/50.0); C-=997.0*floor(C/997.0);'
            'float R=frac(sin(dot(C,float2(12.9898,78.233)))*43758.5453);'
            'float W=saturate(%s*%.4g*lerp(%.4g,%.4g,R));' % (exposure, snow['amount'], lo, hi))


def apply(material, snow):
    """Whiten needles and upper wood toward the recipe's snow colour.

    The art-lab bake stores the snow weight in Blender's UV3 V; glTF export flips V and the
    importer keeps it, so the weight here is 1 - UV3.y. 'amount' is a gain, clamped to full
    snow; each placed tree scales it by a stable hash of its world position within
    'instance_range', so a stand mixes greener and snowier crowns. Applied after the wet film
    so rain never darkens the snow."""
    mel = unreal.MaterialEditingLibrary
    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)
    uv = node(unreal.MaterialExpressionTextureCoordinate, 2200, 500)
    uv.set_editor_property('coordinate_index', 3)
    origin = node(unreal.MaterialExpressionTransformPosition, 2200, 620)
    origin.set_editor_property('transform_source_type',
                               unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    origin.set_editor_property('transform_type',
                               unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    assert mel.connect_material_expressions(node(unreal.MaterialExpressionConstant3Vector, 2000, 620),
                                            '', origin, '')
    weight = snow_weight_code(snow)
    color = ','.join('%.4g' % float(v) for v in snow['color'])
    for prop, tint, y in ((unreal.MaterialProperty.MP_BASE_COLOR, '', 400),
                          (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, '*0.6', 520)):
        source = mel.get_material_property_input_node(material, prop)
        custom = node(unreal.MaterialExpressionCustom, 2500, y)
        custom.set_editor_property('description', 'Conifer resting snow')
        custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for name in ('Surface', 'UV', 'Origin'):
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            inputs.append(item)
        custom.set_editor_property('inputs', inputs)
        custom.set_editor_property('code', weight + 'return lerp(Surface,float3(' + color + ')' + tint + ',W);')
        assert mel.connect_material_expressions(source, '', custom, 'Surface')
        assert mel.connect_material_expressions(uv, '', custom, 'UV')
        assert mel.connect_material_expressions(origin, '', custom, 'Origin')
        assert mel.connect_material_property(custom, '', prop)
