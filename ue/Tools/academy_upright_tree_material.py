"""The accepted Academy tree finish, shared by saved import and local audition."""
import unreal


def configure(material, settings):
    editing = unreal.MaterialEditingLibrary
    nodes = list(editing.get_material_expressions(material))
    custom = [node for node in nodes if isinstance(node, unreal.MaterialExpressionCustom)]
    leaf = next(node for node in custom
                if node.get_editor_property('description') == 'Baked original needle color')
    low, high = [','.join(str(float(x)) for x in settings['palette_tint'][name]) for name in ('low', 'high')]
    exponent = float(settings['canopy_shade_exponent'])
    # The accepted ramp was tuned while auditions sRGB-encoded vertex RGB (#4143). The saved
    # import and the audition now both deliver the authored values, so the R/B palette and
    # shade controls are encoded here to keep that look; alpha stays linear for rooted wind.
    controls = ('float2 Controls=float2(Color.r,Color.b);'
                'Controls=lerp(Controls*12.92,1.055*pow(max(Controls,0.0),1.0/2.4)-0.055,step(0.0031308,Controls));')
    leaf.set_editor_property('code', controls+'return lerp(Color.rgb,Atlas.rgb*lerp(float3('+low+'),float3('+high+'),saturate(Controls.x*2.5))*pow(saturate(Controls.y*2.0),'+str(exponent)+'),step(Color.r,Color.g));')
    # The audition uses one root frame. Match it when importing semantic UVs from GLB.
    pivot = next(node for node in custom
                 if node.get_editor_property('description') == 'Branch pivot in centimetres')
    pivot.set_editor_property('code', 'return float3(0,0,0);')
    transmission = next(node for node in custom
                        if node.get_editor_property('code').startswith('return Color.rgb*step(MaskColor.r,MaskColor.g)'))
    transmission.set_editor_property('code', 'return Color.rgb*step(MaskColor.r,MaskColor.g)*'+str(float(settings['leaf_subsurface_scale']))+';')
    bark = next((node for node in custom
                 if node.get_editor_property('description') == 'Academy bark reflectance'), None)
    if bark is None:
        surface = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
        color = next(node for node in nodes if isinstance(node, unreal.MaterialExpressionVertexColor))
        bark = editing.create_material_expression(material, unreal.MaterialExpressionCustom, 2100, 300)
        bark.set_editor_property('description', 'Academy bark reflectance')
        bark.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for name in ('Surface', 'Color'):
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', name)
            inputs.append(pin)
        bark.set_editor_property('inputs', inputs)
        assert editing.connect_material_expressions(surface, '', bark, 'Surface')
        assert editing.connect_material_expressions(color, '', bark, 'Color')
        assert editing.connect_material_property(bark, '', unreal.MaterialProperty.MP_BASE_COLOR)
    bark.set_editor_property('code', 'return Surface*lerp(1.0,'+str(float(settings['bark_value_scale']))+',step(Color.g,Color.r));')
