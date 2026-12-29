"""Front-surface translucent twins of the dissolve masters (#4750).

A fade or a steady translucency drew through a masked dissolve twin whose temporal dither reads as a
screen-door grain, worst on a character the close camera fills the screen with. Each twin built here,
<dither master>Front beside it, is that saved dither master duplicated and made translucent:

- Visible pass: opacity is the dither's own coverage (cutout x (1 - AcDissolve)) times a front test
  against custom depth. Every component of one object writes custom depth with the object's stencil
  value (FadeStencil, set by UAcEffectsDomain), so a body, its armour, hair and held items draw only
  their nearest surface together: no inner faces, no back of the head through the face. Another
  object's custom depth (a different stencil) never hides this one.
- Shadow pass: the original dither, cast as masked, with AcDissolve replaced by ShadowDissolve (a
  ShadowPassSwitch on the fade input). The effects domain sets ShadowDissolve to the object's own
  translucency, so a camera fade keeps the full shadow and a Hollow weapon's shadow is as strong as
  today.

The twin copies the saved master rather than rebuilding its graph, so it carries every parameter,
the weather stage and its tier gates; rebuild it whenever the dither master is rebuilt (each
builder calls build() after saving its dither master). build() also authors the twin's surface tier
set (authored_surface_tiers), so a fade draws the player's tier like the dither does. Run it in a
running editor: the tier set's shader-map guard needs rendering resources.

  py ue/Tools/front_surface_twin.py            rebuild every twin from the saved dither masters
"""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_graph_edit import batch, quiet  # noqa: E402

RUNTIME_CONTENT = '/Game/Mattekar/RuntimeContent'
DITHER_MASTERS = (
    RUNTIME_CONTENT + '/M_RuntimeContentSurfaceDissolve',
    RUNTIME_CONTENT + '/M_AcBodyDissolve',
    RUNTIME_CONTENT + '/M_AcPaletteLutDissolve',
    RUNTIME_CONTENT + '/M_CreaturePilotPbrDissolve',
)
# The object's nearest surface: draw where this pixel is it, or where the nearest custom depth belongs to
# another object. The bias scales with distance for depth precision.
FRONT_SURFACE = """float Bias = max(2.0, 0.004 * Pixel);
bool Own = abs(Stencil.r - FadeStencil) < 0.5;
return (!Own || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;"""


def twin_path(dither_path):
    """'/Game/X/M_Y' or '/Game/X/M_Y.M_Y' -> '/Game/X/M_YFront'."""
    return dither_path.split('.', 1)[0] + 'Front'


def _fade_parameter(edit, material, start):
    """(parameter, consumer, input name) for the AcDissolve scalar under `start`."""
    stack, seen = [start], set()
    while stack:
        expression = stack.pop()
        if expression is None or expression.get_name() in seen:
            continue
        seen.add(expression.get_name())
        inputs = edit.get_inputs_for_material_expression(material, expression)
        names = edit.get_material_expression_input_names(expression)
        for index, source in enumerate(inputs):
            if (isinstance(source, unreal.MaterialExpressionScalarParameter)
                    and str(source.get_editor_property('parameter_name')) == 'AcDissolve'):
                return source, expression, str(names[index]) if index < len(names) else ''
            stack.append(source)
    return None, None, None


def build(dither_path):
    """Build (or rebuild) the front-surface twin of the saved dither master at dither_path."""
    edit = unreal.MaterialEditingLibrary
    assets = unreal.EditorAssetLibrary
    source_path = dither_path.split('.', 1)[0]
    target = twin_path(source_path)
    if not assets.does_asset_exist(source_path):
        raise RuntimeError('No dither master at ' + source_path)
    if assets.does_asset_exist(target):
        assets.delete_asset(target)
    material = assets.duplicate_asset(source_path, target)
    if material is None:
        raise RuntimeError('Could not duplicate ' + source_path)
    with batch(material) as graph:
        dither = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_OPACITY_MASK)
        inputs = edit.get_inputs_for_material_expression(material, dither) if dither else []
        coverage = inputs[0] if inputs else None
        if coverage is None:
            raise RuntimeError(source_path + ': its opacity mask is not a dither of a coverage')
        fade, consumer, consumer_input = _fade_parameter(edit, material, coverage)
        if fade is None:
            raise RuntimeError(source_path + ': no AcDissolve parameter feeds its coverage')

        def node(kind, x, y):
            return edit.create_material_expression(material, kind, x, y)

        # The shadow pass reads the object's own translucency, not the fade.
        shadow_fade = node(unreal.MaterialExpressionScalarParameter, -1100, 2000)
        shadow_fade.set_editor_property('parameter_name', 'ShadowDissolve')
        shadow_fade.set_editor_property('default_value', 0.0)
        fade_switch = node(unreal.MaterialExpressionShadowReplace, -900, 2000)
        edit.connect_material_expressions(fade, '', fade_switch, 'Default')
        edit.connect_material_expressions(shadow_fade, '', fade_switch, 'Shadow')
        if not edit.connect_material_expressions(fade_switch, '', consumer, consumer_input):
            raise RuntimeError(source_path + ': could not route the fade through the shadow switch')

        pixel = node(unreal.MaterialExpressionPixelDepth, -900, 1500)
        custom_depth = node(unreal.MaterialExpressionSceneTexture, -900, 1600)
        custom_depth.set_editor_property('scene_texture_id', unreal.SceneTextureId.PPI_CUSTOM_DEPTH)
        custom_stencil = node(unreal.MaterialExpressionSceneTexture, -900, 1700)
        custom_stencil.set_editor_property('scene_texture_id', unreal.SceneTextureId.PPI_CUSTOM_STENCIL)
        fade_stencil = node(unreal.MaterialExpressionScalarParameter, -900, 1800)
        fade_stencil.set_editor_property('parameter_name', 'FadeStencil')
        front = node(unreal.MaterialExpressionCustom, -600, 1600)
        front.set_editor_property('code', FRONT_SURFACE)
        front.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        front.set_editor_property('description', 'Object front surface')
        entries = []
        for input_name in ('Pixel', 'Custom', 'Stencil', 'FadeStencil'):
            entry = unreal.CustomInput()
            entry.set_editor_property('input_name', input_name)
            entries.append(entry)
        front.set_editor_property('inputs', entries)
        edit.connect_material_expressions(pixel, '', front, 'Pixel')
        edit.connect_material_expressions(custom_depth, 'Color', front, 'Custom')
        edit.connect_material_expressions(custom_stencil, 'Color', front, 'Stencil')
        edit.connect_material_expressions(fade_stencil, '', front, 'FadeStencil')
        visible = node(unreal.MaterialExpressionMultiply, -300, 1500)
        edit.connect_material_expressions(coverage, '', visible, 'A')
        edit.connect_material_expressions(front, '', visible, 'B')
        opacity = node(unreal.MaterialExpressionShadowReplace, -100, 1500)
        edit.connect_material_expressions(visible, '', opacity, 'Default')
        edit.connect_material_expressions(dither, '', opacity, 'Shadow')
        if not edit.connect_material_property(opacity, '', unreal.MaterialProperty.MP_OPACITY):
            raise RuntimeError(source_path + ': could not connect the twin opacity')

        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        # Forward-lit translucency takes local lights unshadowed by default, so a lamp upstairs or behind a wall
        # lit a character faded by the close camera (#10174). The high-quality trace biases along the normal;
        # the single sample would let the body, which still casts its shadow, blotch itself.
        quiet(material, 'allow_translucent_local_light_shadow', True)
        quiet(material, 'translucent_local_light_shadow_quality', 1.0)
        quiet(material, 'output_translucent_velocity', True)
        quiet(material, 'allow_translucent_custom_depth_writes', True)
        # Custom depth skips pixels below the mask's clip value. At the default third, a strongly faded body wrote
        # none, so the front test hid nothing and a sleeve showed the arm inside it (#10174).
        # The velocity pass reads the same value: the body also keeps its own motion vectors that far down,
        # which is wanted, and leaves no smear behind it in motion.
        quiet(material, 'opacity_mask_clip_value', 0.02)
        quiet(material, 'cast_dynamic_shadow_as_masked', True)
        quiet(material, 'used_with_skeletal_mesh', True)
        quiet(material, 'used_with_static_mesh', True)
    if graph.errors:
        raise RuntimeError(target + ' failed to compile: ' + str(graph.errors))
    # The weather intent is package metadata, which a duplicate does not carry: take the master's.
    import material_weather_intent
    declared = material_weather_intent.exemption(unreal.load_asset(source_path))
    if declared.startswith('Exempt:'):
        material_weather_intent.exempt(material, declared[len('Exempt:'):])
    material_weather_intent.require(material, target)
    if not assets.save_loaded_asset(material):
        raise RuntimeError('Could not save ' + target)
    # The twin keeps the master's tier gates, so it needs its own tier set, or every tier would draw the
    # full weather branch while it fades. The save hook only governs lit opaque and masked masters and
    # skips a translucent twin, so author the set here.
    import authored_surface_tiers
    if authored_surface_tiers.has_tier_gates(material):
        authored_surface_tiers.refresh_saved([target])
        if not authored_surface_tiers.has_saved_tiers(target):
            raise RuntimeError(target + ': no surface tier set was authored')
    unreal.log('[front_surface_twin] built ' + target)
    return target


def build_all():
    return [build(path) for path in DITHER_MASTERS]


if __name__ == '__main__':
    print('FRONT_SURFACE_TWINS ' + ' '.join(build_all()))
