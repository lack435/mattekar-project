"""Shared Sho saved-asset shader budget and winter sky-fill emissive policy (#9854)."""

DEFAULT_PIXEL_BUDGET = 1600
SHO_ROOF_MATERIAL = '/Game/Mattekar/Rendition/WorldArt/Sho/Smith/M_roof'
# Accepted post-#9689 Sho roof master with winter_cap_graph shingle_and_walls (1839 pixel instructions).
PIXEL_BUDGETS = {
    SHO_ROOF_MATERIAL: 2000,
}

NON_ROOF_WINTER_PROFILES = frozenset(('ledge', 'fixture', 'carving', 'point'))
SKY_FILL_DESCRIPTION = 'Winter cap sky light'
SNOW_COLOR_DESCRIPTION = 'Winter cap colour'
SKY_FILL_INPUT_NAMES = ('Value', 'Snow', 'Alpha', 'Fill', 'Occlusion')
SNOW_COLOR_INPUT_NAMES = ('Base', 'Alpha', 'Patches', 'ShadeFloor', 'ShadeGain', 'Geo')


def pixel_budget_for(path, default=DEFAULT_PIXEL_BUDGET):
    """Return the calibrated pixel instruction budget for a saved material path."""
    return max(default, PIXEL_BUDGETS.get(path, default))


def _normalize_hlsl(text):
    return str(text).replace('\r\n', '\n').strip()


def _load_winter_defaults():
    import apply_winter_caps
    import winter_cap_graph
    return (
        apply_winter_caps.CAPS,
        winter_cap_graph.SKY_FILL_HLSL,
        winter_cap_graph.COLOR_HLSL,
        winter_cap_graph.SKY_FILL,
        winter_cap_graph.SKY_FILL_DATA_INDEX,
        winter_cap_graph.MARKER,
    )


def is_winter_sky_fill_only(
    asset,
    path,
    *,
    caps=None,
    sky_fill_hlsl=None,
    snow_color_hlsl=None,
    sky_fill_param=None,
    sky_fill_slot=None,
    cap_marker=None,
    mel=None,
    unreal_mod=None,
):
    """Return True only when MP_EMISSIVE_COLOR is solely the accepted winter-cap sky fill."""
    if any(v is None for v in (caps, sky_fill_hlsl, snow_color_hlsl, sky_fill_param, sky_fill_slot, cap_marker)):
        (
            default_caps,
            default_hlsl,
            default_snow_hlsl,
            default_param,
            default_slot,
            default_marker,
        ) = _load_winter_defaults()
        if caps is None:
            caps = default_caps
        if sky_fill_hlsl is None:
            sky_fill_hlsl = default_hlsl
        if snow_color_hlsl is None:
            snow_color_hlsl = default_snow_hlsl
        if sky_fill_param is None:
            sky_fill_param = default_param
        if sky_fill_slot is None:
            sky_fill_slot = default_slot
        if cap_marker is None:
            cap_marker = default_marker

    profile = caps.get(path)
    if not profile or profile in NON_ROOF_WINTER_PROFILES:
        return False

    if unreal_mod is None:
        import unreal as unreal_mod
    if mel is None:
        mel = unreal_mod.MaterialEditingLibrary

    node = mel.get_material_property_input_node(asset, unreal_mod.MaterialProperty.MP_EMISSIVE_COLOR)
    if not isinstance(node, unreal_mod.MaterialExpressionCustom):
        return False
    if str(node.get_editor_property('description')) != SKY_FILL_DESCRIPTION:
        return False
    if _normalize_hlsl(node.get_editor_property('code')) != _normalize_hlsl(sky_fill_hlsl):
        return False

    custom_inputs = list(node.get_editor_property('inputs') or ())
    pin_names = tuple(str(pin.get_editor_property('input_name')) for pin in custom_inputs)
    if pin_names != SKY_FILL_INPUT_NAMES:
        return False

    connected = list(mel.get_inputs_for_material_expression(asset, node) or ())
    if len(connected) != len(SKY_FILL_INPUT_NAMES) or any(item is None for item in connected):
        return False
    by_pin = dict(zip(SKY_FILL_INPUT_NAMES, connected))

    # Any underlying non-zero or dynamic emissive (e.g. InteriorCellAmbient) must still fail.
    value_node = by_pin['Value']
    if not isinstance(value_node, unreal_mod.MaterialExpressionConstant):
        return False
    if float(value_node.get_editor_property('r')) != 0.0:
        return False

    alpha_node = by_pin['Alpha']
    if not isinstance(alpha_node, unreal_mod.MaterialExpressionComponentMask):
        return False
    if (
        not bool(alpha_node.get_editor_property('r'))
        or bool(alpha_node.get_editor_property('g'))
        or bool(alpha_node.get_editor_property('b'))
        or bool(alpha_node.get_editor_property('a'))
    ):
        return False
    alpha_inputs = list(mel.get_inputs_for_material_expression(asset, alpha_node) or ())
    if len(alpha_inputs) != 1 or not isinstance(alpha_inputs[0], unreal_mod.MaterialExpressionCustom):
        return False
    if str(alpha_inputs[0].get_editor_property('description')) != cap_marker:
        return False

    snow_node = by_pin['Snow']
    if not isinstance(snow_node, unreal_mod.MaterialExpressionCustom):
        return False
    if str(snow_node.get_editor_property('description')) != SNOW_COLOR_DESCRIPTION:
        return False
    if _normalize_hlsl(snow_node.get_editor_property('code')) != _normalize_hlsl(snow_color_hlsl):
        return False
    snow_custom_inputs = list(snow_node.get_editor_property('inputs') or ())
    snow_pin_names = tuple(str(pin.get_editor_property('input_name')) for pin in snow_custom_inputs)
    if snow_pin_names != SNOW_COLOR_INPUT_NAMES:
        return False
    snow_connected = list(mel.get_inputs_for_material_expression(asset, snow_node) or ())
    if len(snow_connected) != len(SNOW_COLOR_INPUT_NAMES) or any(item is None for item in snow_connected):
        return False
    if snow_connected[1] != alpha_node:
        return False

    fill_node = by_pin['Fill']
    if not isinstance(fill_node, unreal_mod.MaterialExpressionScalarParameter):
        return False
    if str(fill_node.get_editor_property('parameter_name')) != sky_fill_param:
        return False
    if float(fill_node.get_editor_property('default_value')) != 0.0:
        return False
    if not bool(fill_node.get_editor_property('use_custom_primitive_data')):
        return False
    if int(fill_node.get_editor_property('primitive_data_index')) != sky_fill_slot:
        return False

    return True


def has_disallowed_emissive(asset, path, *, emissive_materials=(), mel=None, unreal_mod=None, **kwargs):
    """Return True when MP_EMISSIVE_COLOR is wired outside allowlisted or winter sky-fill paths."""
    if path in emissive_materials:
        return False
    if unreal_mod is None:
        import unreal as unreal_mod
    if mel is None:
        mel = unreal_mod.MaterialEditingLibrary
    if not mel.get_material_property_input_node(asset, unreal_mod.MaterialProperty.MP_EMISSIVE_COLOR):
        return False
    return not is_winter_sky_fill_only(asset, path, mel=mel, unreal_mod=unreal_mod, **kwargs)
