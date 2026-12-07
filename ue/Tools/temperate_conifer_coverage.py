"""Keep authored needle sprays legible after their fine cutouts become subpixel."""
import unreal


COVERAGE_CONIFERS = frozenset((
    'temperate-green-fir', 'temperate-sapling', 'temperate-tiered-fir',
    'temperate-blue-fir', 'temperate-ochre-fir', 'temperate-great-fir',
    # The hanging crown lost its upper tiers to bare spires around 185 m.
    'temperate-weathered-ochre-fir', 'temperate-hanging-great-fir', 'temperate-perky-green-fir',
    'temperate-perky-blue-fir', 'temperate-perky-tiered-fir', 'temperate-perky-tall-fir',
    'temperate-perky-sapling', 'temperate-perky-large-sapling', 'temperate-perky-giant-fir',
    'snow-laden-sapling', 'snow-laden-blue-fir', 'snow-laden-tiered-fir',
    'snow-laden-large-sapling', 'snow-laden-green-fir'))


def apply(material, opacity):
    mel = unreal.MaterialEditingLibrary
    depth = mel.create_material_expression(material, unreal.MaterialExpressionPixelDepth)
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom)
    node.set_editor_property('description', 'Preserve distant conifer crown coverage')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    inputs = []
    for name in ('Opacity', 'Depth'):
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    node.set_editor_property('inputs', inputs)
    # Keep close needles and solid wood unchanged. Existing alpha-coverage mips
    # alone still lost most of the crown in the 200 m Holtburg street view.
    node.set_editor_property('code',
        'return saturate(Opacity*lerp(1.0,2.6,smoothstep(5000.0,16000.0,Depth)));')
    assert mel.connect_material_expressions(opacity, '', node, 'Opacity')
    assert mel.connect_material_expressions(depth, '', node, 'Depth')
    assert mel.connect_material_property(node, '', unreal.MaterialProperty.MP_OPACITY_MASK)
