"""Build and save M_AcGlowSphere, the glowing air in place of retail's glow cards.

Run in the editor's Python console, outside PIE:  py "<checkout>/ue/Tools/build_glow_sphere.py"

A thin Custom node over ue/Plugins/AcBridge/Shaders/Private/AcGlow.ush. AcGlowSphere (AcBridge,
for the glow card stand-ins and the lava run) draws it on the engine sphere, scaled to the glow,
and writes per component: colour (custom data 0-2), radius in cm (3), seed (4) and the drift
clock (5). Keep these indices in step with AcGlowSphere.cpp. Additive and unlit; drawn on the sphere's
inside faces only, without a depth test, so it shows from inside and out and is never cut off where
the sphere's far side lies behind a wall; AcGlowSphere stops each ray at the scene itself.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Effects/Glow'
NAME = 'M_AcGlowSphere'
INCLUDE = '/Plugin/AcBridge/Private/AcGlow.ush'

editing = unreal.MaterialEditingLibrary


def _node(material, kind, **values):
    expression = editing.create_material_expression(material, kind)
    for key, value in values.items():
        quiet(expression, key, value)
    return expression


def _data(material, name, index, default):
    scalar = _node(material, unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=default)
    quiet(scalar, 'use_custom_primitive_data', True)
    quiet(scalar, 'primitive_data_index', index)
    return scalar


def build():
    require_no_play_session('Building the glow sphere')
    path = ROOT + '/' + NAME
    material = unreal.load_asset(path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError('Cannot create ' + path)
    clear_expressions(material)
    with batch(material) as compiled:
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'two_sided', True)
        quiet(material, 'disable_depth_test', True)
        colour = _node(material, unreal.MaterialExpressionAppendVector)
        red_green = _node(material, unreal.MaterialExpressionAppendVector)
        editing.connect_material_expressions(_data(material, 'GlowRed', 0, 1.), '', red_green, 'A')
        editing.connect_material_expressions(_data(material, 'GlowGreen', 1, 1.), '', red_green, 'B')
        editing.connect_material_expressions(red_green, '', colour, 'A')
        editing.connect_material_expressions(_data(material, 'GlowBlue', 2, 1.), '', colour, 'B')
        nodes = surface_node(material,
            'float Inside = saturate(-FaceSign);\n'
            'float3 Glow = Colour * Inside * AcGlowSphere(Camera, Pixel, Center, Radius, SceneDepth, '
            'ResolvedView.ViewForward, Drift, Seed);', dict(
                FaceSign=_node(material, unreal.MaterialExpressionTwoSidedSign),
                Colour=colour,
                Camera=_node(material, unreal.MaterialExpressionCameraPositionWS),
                Pixel=_node(material, unreal.MaterialExpressionWorldPosition),
                Center=_node(material, unreal.MaterialExpressionObjectPositionWS),
                Radius=_data(material, 'GlowRadius', 3, 100.),
                SceneDepth=_node(material, unreal.MaterialExpressionSceneDepth),
                Seed=_data(material, 'GlowSeed', 4, 0.),
                Drift=_data(material, 'GlowDrift', 5, 0.)),
            (('Glow', 3),))
        nodes['Glow'].set_editor_property('include_file_paths', [INCLUDE])
        exposed = _node(material, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(nodes['Glow'], '', exposed, 'A')
        editing.connect_material_expressions(_node(material, unreal.MaterialExpressionEyeAdaptationInverse), '', exposed, 'B')
        editing.connect_material_property(exposed, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if compiled.errors:
        raise RuntimeError(NAME + ': ' + str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(NAME + ': ' + str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Could not save ' + path)
    print('GLOWSPHERE_BUILT', NAME)


if __name__ == '__main__':
    build()
