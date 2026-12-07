"""Remove the InteriorCellAmbient emissive fill from saved authored materials (#2900).

Authored (/Game/Mattekar/Rendition) materials take no retail cell fill: an emissive
fill ignores normals, AO and shadows and flattens their relief, so an authored room
is lit by its own lighting pass (ADR 0041). The builders no longer add the term;
this editor script removes it from materials saved before that change.

The fill is the CPD-bound InteriorCellAmbient scalar multiplied into the emissive.
The script folds that parameter to zero through Multiply/Add chains, so any other
emission (paper glow, flames) stays connected, then deletes the dead nodes and the
inputs that only fed them. A graph shape it cannot fold, or a fill that also feeds
another output, is reported before any edit and left as is.

Editor only, outside PIE:
    py remove_authored_interior_fill.py          report what would change
    py remove_authored_interior_fill.py apply    rewrite and save
"""
import sys

import unreal

ROOT = '/Game/Mattekar/Rendition'
PARAMETER = 'InteriorCellAmbient'
mel = unreal.MaterialEditingLibrary
ZERO = 'zero'
SAME = 'same'
PROPERTIES = ('MP_BASE_COLOR', 'MP_METALLIC', 'MP_SPECULAR', 'MP_ROUGHNESS', 'MP_ANISOTROPY',
              'MP_EMISSIVE_COLOR', 'MP_OPACITY', 'MP_OPACITY_MASK', 'MP_NORMAL', 'MP_TANGENT',
              'MP_WORLD_POSITION_OFFSET', 'MP_SUBSURFACE_COLOR', 'MP_CUSTOM_DATA0',
              'MP_CUSTOM_DATA1', 'MP_AMBIENT_OCCLUSION', 'MP_REFRACTION', 'MP_PIXEL_DEPTH_OFFSET',
              'MP_SHADING_MODEL', 'MP_DISPLACEMENT', 'MP_MATERIAL_ATTRIBUTES', 'MP_FRONT_MATERIAL',
              'MP_SURFACE_THICKNESS')


class Unfoldable(Exception):
    pass


def material_paths():
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    for data in registry.get_assets_by_path(ROOT, recursive=True):
        if str(data.asset_class_path.asset_name) == 'Material':
            yield str(data.package_name) + '.' + str(data.asset_name)


def fill_parameters(material):
    return [e for e in mel.get_material_expressions(material)
            if isinstance(e, unreal.MaterialExpressionScalarParameter)
            and str(e.get_editor_property('parameter_name')) == PARAMETER]


def inputs_of(material, expression):
    names = [str(n) for n in mel.get_material_expression_input_names(expression)]
    nodes = list(mel.get_inputs_for_material_expression(material, expression))
    return list(zip(names, nodes))


def output_of(expression, node):
    """The output name of node as expression reads it ('' for the default output)."""
    result = mel.get_input_node_output_name_for_material_expression(expression, node)
    return str(result[-1] if isinstance(result, tuple) else result)


def fold(material, expression, fills):
    """ZERO when expression is zero once every fill parameter is zero; SAME when it never
    reads one; else (node, output) for the surviving value. Unfoldable otherwise."""
    if expression in fills:
        return ZERO
    if not depends_on(material, expression, fills):
        return SAME
    pins = dict(inputs_of(material, expression))
    values = {pin: fold(material, pins[pin], fills) if pins.get(pin) else None for pin in ('A', 'B')}
    if isinstance(expression, unreal.MaterialExpressionMultiply) and ZERO in values.values():
        return ZERO
    if isinstance(expression, unreal.MaterialExpressionAdd):
        if values['A'] == ZERO and values['B'] == ZERO:
            return ZERO
        for dead, live in (('A', 'B'), ('B', 'A')):
            if values[dead] == ZERO and values[live] == SAME:
                return (pins[live], output_of(expression, pins[live]))
            if values[dead] == ZERO and isinstance(values[live], tuple):
                return values[live]
    raise Unfoldable(expression.get_class().get_name())


def depends_on(material, expression, fills, seen=None):
    seen = set() if seen is None else seen
    if expression in fills:
        return True
    if expression in seen:
        return False
    seen.add(expression)
    return any(node and depends_on(material, node, fills, seen) for _, node in inputs_of(material, expression))


def referenced(material):
    """Every expression some property or other expression reads."""
    used = set()
    for name in PROPERTIES:
        prop = getattr(unreal.MaterialProperty, name, None)
        node = mel.get_material_property_input_node(material, prop) if prop is not None else None
        if node:
            used.add(node)
    for expression in mel.get_material_expressions(material):
        for _, node in inputs_of(material, expression):
            if node:
                used.add(node)
    return used


def delete_dead(material, candidates):
    """Delete candidates nothing reads any more, then the inputs that only fed them."""
    pending = set(candidates)
    deleted = 0
    while pending:
        used = referenced(material)
        dead = [e for e in pending if e not in used]
        if not dead:
            break
        for expression in dead:
            pending.discard(expression)
            pending.update(node for _, node in inputs_of(material, expression) if node)
            mel.delete_material_expression(material, expression)
            deleted += 1
    return deleted


def migrate(material, apply):
    fills = fill_parameters(material)
    if not fills:
        return None
    emissive = mel.get_material_property_input_node(material, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # Refuse before any edit: a fill that reaches another output would survive the fold.
    for name in PROPERTIES:
        prop = getattr(unreal.MaterialProperty, name, None)
        root = mel.get_material_property_input_node(material, prop) if prop is not None else None
        if name != 'MP_EMISSIVE_COLOR' and root and depends_on(material, root, fills):
            raise Unfoldable('fill also feeds ' + name)
    readers =[e for e in mel.get_material_expressions(material)
               if any(node in fills for _, node in inputs_of(material, e))]
    if emissive is None or not depends_on(material, emissive, fills):
        result, kept = 'unused', None
    else:
        folded = fold(material, emissive, fills)
        result, kept = ('removed', None) if folded == ZERO else ('kept other emission', folded)
    if not apply:
        return result
    candidates = set(fills) | set(readers)
    if kept:
        node, output = kept
        if not mel.connect_material_property(node, output, unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise Unfoldable('cannot reconnect emissive')
        candidates.add(emissive)
    elif result == 'removed':
        # Deleting the emissive root clears the property input.
        candidates.update(node for _, node in inputs_of(material, emissive) if node)
        mel.delete_material_expression(material, emissive)
    delete_dead(material, candidates)
    if fill_parameters(material):
        raise Unfoldable('parameter still read')
    mel.recompile_material(material)
    return result


def main():
    apply = sys.argv[1:] == ['apply']
    if apply and unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before saving authored materials')
    counts = {}
    for path in material_paths():
        material = unreal.load_asset(path)
        try:
            result = migrate(material, apply)
        except Unfoldable as error:
            result = 'UNFOLDABLE ' + str(error)
            print('INTERIOR_FILL', path, result)
        if result is None:
            continue
        if result != 'removed':
            print('INTERIOR_FILL', path, result)
        counts[result] = counts.get(result, 0) + 1
        if apply and not result.startswith('UNFOLDABLE'):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
            if errors:
                raise RuntimeError(path + ': ' + '; '.join(errors))
            if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
                raise RuntimeError('Cannot save ' + path)
    print('INTERIOR_FILL', 'applied' if apply else 'report', counts)


main()
