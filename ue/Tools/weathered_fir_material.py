"""Keep the hanging needle sprays from reflecting the sky as glossy sheets."""
import unreal

# Needles with baked sky visibility (UV3.x, rain exposure) keep a restrained wet
# sheen where rain reaches them; sheltered and underside needles stay at their
# dry roughness/specular, since the renderer cannot occlude sky reflection there.
SKY_CODE = {
    'WetRoughness': 'float Exposed=smoothstep(0.1,0.6,Sky.x);'
        'return lerp(Surface,lerp(max(Surface,0.9),max(Surface,0.45),Exposed),'
        'step(Color.r+0.001,Color.g));',
    'WetSpecular': 'float Exposed=smoothstep(0.1,0.6,Sky.x);'
        'return lerp(Surface,lerp(min(Surface,0.15),min(Surface,0.3),Exposed),'
        'step(Color.r+0.001,Color.g));',
}


def apply(material, sky=False):
    mel = unreal.MaterialEditingLibrary
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 1400, 700)
    exposure = None
    if sky:
        exposure = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 1400, 1250)
        exposure.set_editor_property('coordinate_index', 3)
    for prop, pin, code, y in (
        (unreal.MaterialProperty.MP_ROUGHNESS, 'WetRoughness',
         'return lerp(Surface,max(Surface,0.72),step(Color.r+0.001,Color.g));', 800),
        (unreal.MaterialProperty.MP_SPECULAR, 'WetSpecular',
         'return lerp(Surface,min(Surface,0.12),step(Color.r+0.001,Color.g));', 950),
    ):
        source = mel.get_material_property_input_node(material, prop)
        # Behind its tier gate (issue #2770) the film output reaches the root as the gate's only pin.
        output = pin if _is_film(source) else ''
        node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, 1700, y)
        node.set_editor_property('description', 'Weathered fir '+pin)
        node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        inputs = []
        for name in ('Surface', 'Color') + (('Sky',) if sky else ()):
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            inputs.append(item)
        node.set_editor_property('inputs', inputs)
        node.set_editor_property('code', SKY_CODE[pin] if sky else code)
        assert mel.connect_material_expressions(source, output, node, 'Surface')
        assert mel.connect_material_expressions(color, '', node, 'Color')
        if sky:
            assert mel.connect_material_expressions(exposure, '', node, 'Sky')
        assert mel.connect_material_property(node, '', prop)
    soften_film(material)
    # Fresh builds create the film before the needle sky input exists.
    if sky and not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True):
        raise RuntimeError('Cannot connect the baked sky exposure to the rain film')


def _is_film(node):
    return (isinstance(node, unreal.MaterialExpressionCustom) and
            node.get_editor_property('description') == 'Vegetation moving water film')


def soften_film(material):
    mel = unreal.MaterialEditingLibrary
    wet = next(n for n in mel.get_material_expressions(material) if _is_film(n))
    # The film's normal delta feeds its SurfaceTierHigh gate (issue #2770); before the tier gates
    # it fed the normal's Add directly.
    gates = [n for n in mel.get_material_expressions(material)
             if isinstance(n, unreal.MaterialExpressionStaticSwitchParameter) and
             str(n.get_editor_property('parameter_name')) == 'SurfaceTierHigh']
    if gates:
        consumer, pin = gates[0], 'True'
    else:
        normal = mel.get_material_property_input_node(material, unreal.MaterialProperty.MP_NORMAL)
        consumer, pin = mel.get_inputs_for_material_expression(material, normal)[0], 'B'
    assert _is_film(mel.get_inputs_for_material_expression(material, consumer)[0 if gates else 1])
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 1400, 1100)
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, 1700, 1100)
    node.set_editor_property('description', 'Weathered fir restrained needle film relief')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('Delta', 'Color'):
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', 'return Delta*lerp(1.0,0.025,step(Color.r+0.001,Color.g));')
    assert mel.connect_material_expressions(wet, 'FilmNormalDelta', node, 'Delta')
    assert mel.connect_material_expressions(color, '', node, 'Color')
    assert mel.connect_material_expressions(node, '', consumer, pin)
