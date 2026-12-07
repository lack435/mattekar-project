"""Specialize bounded terrain effects where their spatial mask is zero."""
import unreal


def specialize_volcanic_layer(material):
    """Keep the full master as fallback; regional instances disable this switch."""
    return _specialize_zero(material, 'VolcanicLayerEnabled',
        unreal.MaterialExpressionScalarParameter, 'parameter_name', 'VolcanicGroundStrength')


def specialize_tundra_layer(material):
    """Fold only the ellipse to zero; preserve the existing outside-region fringe.

    The transition-band Custom node can return nonzero even at zero bedrock mask.
    Bypassing the whole tundra color path would therefore change other regions.
    """
    return _specialize_zero(material, 'TundraCompositionEnabled',
        unreal.MaterialExpressionCustom, 'description', 'Rebase-stable tundra eligibility ellipse')


def _specialize_zero(material, switch_name, source_type, source_property, source_value):
    mel = unreal.MaterialEditingLibrary
    expressions = list(mel.get_material_expressions(material))
    for node in expressions:
        if (isinstance(node, unreal.MaterialExpressionStaticSwitchParameter)
                and str(node.get_editor_property('parameter_name')) == switch_name):
            node.set_editor_property('default_value', True)
            return 0
    strength = next((node for node in expressions
                     if isinstance(node, source_type)
                     and str(node.get_editor_property(source_property)) == source_value), None)
    if strength is None:
        return 0
    links = []
    for node in expressions:
        for name, source in zip(mel.get_material_expression_input_names(node),
                                mel.get_inputs_for_material_expression(material, node)):
            if source == strength:
                links.append((node, str(name)))
    gate = mel.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter)
    gate.set_editor_property('parameter_name', switch_name)
    gate.set_editor_property('default_value', True)
    zero = mel.create_material_expression(material, unreal.MaterialExpressionConstant)
    zero.set_editor_property('r', 0.0)
    assert mel.connect_material_expressions(strength, '', gate, 'True')
    assert mel.connect_material_expressions(zero, '', gate, 'False')
    for node, name in links:
        assert mel.connect_material_expressions(gate, '', node, name)
    return 1


def build_non_volcanic_variants(tools, parent, root, verify):
    """Regional variants, using the existing terrain quality-switch contract."""
    mel = unreal.MaterialEditingLibrary
    switches = {str(n) for n in mel.get_static_switch_parameter_names(parent)}
    if 'VolcanicLayerEnabled' not in switches:
        return 0  # A terrain build without the optional volcanic layer needs no specialization.
    _build_region(tools, parent, root, verify, 'NoVolcanic', True,
                  'TundraCompositionEnabled' in switches)
    if 'TundraCompositionEnabled' in switches:
        _build_region(tools, parent, root, verify, 'Common', False, True)


def _build_region(tools, parent, root, verify, region, tundra_enabled, has_tundra):
    mel = unreal.MaterialEditingLibrary
    for tier_index, tier in enumerate(('Off', 'Low', 'High', 'Ultra')):
        name = 'MI_AcSurfaceTerrain_' + region + '_' + tier
        path = root + '/' + name
        instance = unreal.load_asset(path)
        if instance is None:
            instance = tools.create_asset(name, root, unreal.MaterialInstanceConstant,
                                          unreal.MaterialInstanceConstantFactoryNew())
        if not isinstance(instance, unreal.MaterialInstanceConstant):
            raise RuntimeError('Invalid regional terrain material: ' + path)
        instance.set_editor_property('parent', parent)
        mel.set_material_instance_static_switch_parameter_value(instance, 'VolcanicLayerEnabled', False)
        if has_tundra:
            mel.set_material_instance_static_switch_parameter_value(
                instance, 'TundraCompositionEnabled', tundra_enabled)
        mel.set_material_instance_static_switch_parameter_value(instance, 'SurfaceTierEnabled', tier_index > 0)
        mel.set_material_instance_static_switch_parameter_value(instance, 'SurfaceTierHigh', tier_index >= 2)
        mel.update_material_instance(instance)
        verify([parent, instance])
        if not unreal.EditorAssetLibrary.save_loaded_asset(instance):
            raise RuntimeError('Failed to save regional terrain material: ' + path)
