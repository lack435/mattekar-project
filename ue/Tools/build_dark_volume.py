"""Build and save M_AcDarkVolume, the darkness in place of retail's darkness cards (#4635).

Run in the editor's Python console, outside PIE:  py "<checkout>/ue/Tools/build_dark_volume.py"

A thin Custom node over AcDarkVolume in ue/Plugins/AcBridge/Shaders/Private/AcGlow.ush. AcDarkVolume
(AcBridge, for the darkness card stand-ins in UAcGlowCardLightComponent) draws it on the engine
sphere, scaled to the card's darkness, and writes per component: radius in cm (custom data 0), the
card's cell box in world cm, min (1-3) and max (4-6), and its opacity in its middle (7). Keep these
indices in step with AcDarkVolume.cpp. Unlit and modulating: it multiplies what is behind it by the
light that gets through, as retail's alpha-blended black sprite did, so stacked cards darken together. Drawn on the sphere's inside faces only, without a depth test, so it shows from
inside and out; AcDarkVolume hides it behind nearer geometry and keeps it to the card's cell itself.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Effects/Glow'
NAME = 'M_AcDarkVolume'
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


def _vector(material, name, first, default):
    """Three consecutive custom data floats as one float3."""
    pair = _node(material, unreal.MaterialExpressionAppendVector)
    editing.connect_material_expressions(_data(material, name + 'X', first, default), '', pair, 'A')
    editing.connect_material_expressions(_data(material, name + 'Y', first + 1, default), '', pair, 'B')
    vector = _node(material, unreal.MaterialExpressionAppendVector)
    editing.connect_material_expressions(pair, '', vector, 'A')
    editing.connect_material_expressions(_data(material, name + 'Z', first + 2, default), '', vector, 'B')
    return vector


def build():
    require_no_play_session('Building the dark volume')
    path = ROOT + '/' + NAME
    material = unreal.load_asset(path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError('Cannot create ' + path)
    clear_expressions(material)
    with batch(material) as compiled:
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MODULATE)
        quiet(material, 'two_sided', True)
        quiet(material, 'disable_depth_test', True)
        nodes = surface_node(material,
            'float Inside = saturate(-FaceSign);\n'
            'float3 Through = (1 - saturate(Opacity * Inside * AcDarkVolume(Camera, Pixel, Center, Radius, BoxMin, '
            'BoxMax, SceneDepth, ResolvedView.ViewForward))).xxx;', dict(
                FaceSign=_node(material, unreal.MaterialExpressionTwoSidedSign),
                Camera=_node(material, unreal.MaterialExpressionCameraPositionWS),
                Pixel=_node(material, unreal.MaterialExpressionWorldPosition),
                Center=_node(material, unreal.MaterialExpressionObjectPositionWS),
                Radius=_data(material, 'DarkRadius', 0, 100.),
                BoxMin=_vector(material, 'DarkBoxMin', 1, -1e9),
                BoxMax=_vector(material, 'DarkBoxMax', 4, 1e9),
                Opacity=_data(material, 'DarkOpacity', 7, 0.),
                SceneDepth=_node(material, unreal.MaterialExpressionSceneDepth)),
            (('Through', 3),))
        nodes['Through'].set_editor_property('include_file_paths', [INCLUDE])
        editing.connect_material_property(nodes['Through'], '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if compiled.errors:
        raise RuntimeError(NAME + ': ' + str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(NAME + ': ' + str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Could not save ' + path)
    print('DARKVOLUME_BUILT', NAME)


if __name__ == '__main__':
    build()
