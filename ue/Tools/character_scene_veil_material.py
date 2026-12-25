"""Build the dark a character scene's figure stands in until its place is whole (#9476), with PIE stopped. It covers
the whole view but for what writes custom depth, which is the figure. Veil is how much of the place it hides.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/CharacterScreens'
NAME = 'M_CharacterSceneVeil'

# The figure stands in a faint pool of light on a floor of its own, darkest right under it, before a wall that is lightest
# behind its chest. All of it is worked out from the lens, whatever the world's origin.
GROUND = """
float3 Ray = normalize(World);
float2 Hit = Ray.xy * (Feet.z / min(Ray.z, -0.001)) - Feet.xy;
float Reach = length(Hit);
float Floor = Ray.z < -0.001 ? exp(-Reach * Reach / (PoolReach * PoolReach)) : 0;
float Under = 1 - 0.75 * exp(-Reach * Reach / 2200);
float Aside = length(Ray - normalize(Feet + float3(0, 0, 125)));
float Wall = 0.55 + 1.3 * exp(-Aside * Aside / 0.03);
return (Dark * Wall + Pool * Floor * Under) * Exposure;
"""
COVER = """
return saturate(Veil) * (Figure.r < 100000 && Figure.r <= Scene.r + 1 ? 0 : 1);
"""


def custom(material, code, output, inputs, y):
    edit = unreal.MaterialEditingLibrary
    node = edit.create_material_expression(material, unreal.MaterialExpressionCustom, -300, y)
    quiet(node, 'code', code)
    quiet(node, 'output_type', output)
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        quiet(pin, 'input_name', name)
        pins.append(pin)
    node.set_editor_property('inputs', pins)
    for name, (source, pin) in inputs.items():
        if not edit.connect_material_expressions(source, pin, node, name):
            raise RuntimeError('Cannot connect ' + name)
    return node


def build():
    require_no_play_session('Building the character scene veil')
    path = ROOT + '/' + NAME
    material = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path)
                else unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                    NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    edit = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        clear_expressions(material)
        for name, value in {
                'material_domain': unreal.MaterialDomain.MD_SURFACE,
                'blend_mode': unreal.BlendMode.BLEND_TRANSLUCENT,
                'shading_model': unreal.MaterialShadingModel.MSM_UNLIT,
                'two_sided': True,
                'disable_depth_test': True,
                'use_translucency_vertex_fog': False}.items():
            material.set_editor_property(name, value)

        def make(kind, y, **properties):
            node = edit.create_material_expression(material, kind, -700, y)
            for name, value in properties.items():
                node.set_editor_property(name, value)
            return node

        def vector(name, value, y):
            return make(unreal.MaterialExpressionVectorParameter, y, parameter_name=name, default_value=value)

        def scalar(name, value, y):
            return make(unreal.MaterialExpressionScalarParameter, y, parameter_name=name, default_value=value)

        depth = unreal.SceneTextureId
        ground = custom(material, GROUND, unreal.CustomMaterialOutputType.CMOT_FLOAT3, {
            'World': (make(unreal.MaterialExpressionWorldPosition, 0,
                           world_position_shader_offset=unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE), ''),
            'Feet': (vector('Feet', unreal.LinearColor(900, 0, -105, 0), 100), ''),
            'Dark': (vector('Dark', unreal.LinearColor(0.025, 0.018, 0.012, 1), 300), ''),
            'Pool': (vector('Pool', unreal.LinearColor(0.12, 0.08, 0.05, 1), 500), ''),
            'PoolReach': (scalar('PoolReach', 220.0, 700), ''),
            'Exposure': (make(unreal.MaterialExpressionEyeAdaptationInverse, 800), ''),
        }, 0)
        cover = custom(material, COVER, unreal.CustomMaterialOutputType.CMOT_FLOAT1, {
            'Veil': (scalar('Veil', 1.0, 900), ''),
            'Figure': (make(unreal.MaterialExpressionSceneTexture, 1000,
                            scene_texture_id=depth.PPI_CUSTOM_DEPTH), ''),
            'Scene': (make(unreal.MaterialExpressionSceneTexture, 1200,
                           scene_texture_id=depth.PPI_SCENE_DEPTH), ''),
        }, 600)
        for source, channel in [(ground, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                                (cover, unreal.MaterialProperty.MP_OPACITY)]:
            if not edit.connect_material_property(source, '', channel):
                raise RuntimeError('Cannot connect ' + str(channel))
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Cannot save ' + path)
    print('CHARACTER_SCENE_VEIL_SAVED', path)


if __name__ == '__main__':
    build()
