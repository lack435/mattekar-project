"""Build and save M_AcRemasteredHaze, the Remastered look of retail's haze cards.

Run in the editor's Python console, outside PIE:  py "<checkout>/ue/Tools/remastered_haze.py"

Retail's haze cards (AcParticleHazeCard.h) are flat horizontal sheets that bloom and fade in
seconds; Remastered holds lasting haze where they scatter instead, lenses of glowing air
(AcGlowLens in ue/Plugins/AcBridge/Shaders/Private/AcGlow.ush) with a body from every side,
gathered along each view ray and stopped at the scene, so they meet the floor and walls smoothly.
UAcHazeCardComponent draws each on the engine sphere, squashed to the lens, and writes per lens:
opacity (custom data 2), seed (3) and the lens radius in cm (4); the tint, strength, flatness and
drift rate are the instance's (AcHazeCard::CreateStandInMaterial).
Additive and unlit; drawn on the sphere's inside faces without a depth test, like M_AcGlowSphere,
so it shows from inside and out and the ray, not the depth test, stops at the scene.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Effects/Haze'
NAME = 'M_AcRemasteredHaze'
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
    require_no_play_session('Building the haze material')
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
        origin = _node(material, unreal.MaterialExpressionTransformPosition,
            transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL,
            transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        editing.connect_material_expressions(_node(material, unreal.MaterialExpressionConstant3Vector), '', origin, '')
        tint = _node(material, unreal.MaterialExpressionVectorParameter, parameter_name='HazeTint',
            default_value=unreal.LinearColor(1.0, 0.1, 0.75, 1.0))
        drift = _node(material, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(_node(material, unreal.MaterialExpressionTime), '', drift, 'A')
        editing.connect_material_expressions(_node(material, unreal.MaterialExpressionScalarParameter,
            parameter_name='HazeDrift', default_value=1.2), '', drift, 'B')
        nodes = surface_node(material,
            'float Inside = saturate(-FaceSign);\n'
            'float3 Glow = Tint * (Strength * Opacity * Inside * AcGlowLens(Camera, Pixel, Center, Radius, Flatness, '
            'SceneDepth, ResolvedView.ViewForward, Drift, Seed));', dict(
                FaceSign=_node(material, unreal.MaterialExpressionTwoSidedSign),
                Tint=tint,
                Strength=_node(material, unreal.MaterialExpressionScalarParameter,
                    parameter_name='HazeStrength', default_value=0.024),
                Flatness=_node(material, unreal.MaterialExpressionScalarParameter,
                    parameter_name='HazeFlatness', default_value=0.35),
                Opacity=_data(material, 'ParticleOpacity', 2, 1.),
                Camera=_node(material, unreal.MaterialExpressionCameraPositionWS),
                Pixel=_node(material, unreal.MaterialExpressionWorldPosition),
                Center=origin,
                Radius=_data(material, 'HazeRadius', 4, 100.),
                SceneDepth=_node(material, unreal.MaterialExpressionSceneDepth),
                Seed=_data(material, 'HazeSeed', 3, 0.),
                Drift=drift),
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
    print('REMASTERED_HAZE_BUILT', NAME)


if __name__ == '__main__':
    build()
