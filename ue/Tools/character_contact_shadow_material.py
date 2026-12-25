"""Build the soft dark under a character scene's figure (#9476), one decal under the body and one under each foot, with
PIE stopped. Strength is how dark its middle is.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/CharacterScreens'
NAME = 'M_CharacterContactShadow'

FALLOFF = """
float Reach = saturate(1 - 2 * length(UV - 0.5));
return saturate(Strength) * Reach * Reach * (3 - 2 * Reach);
"""


def build():
    require_no_play_session('Building the contact shadow')
    path = ROOT + '/' + NAME
    material = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path)
                else unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                    NAME, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    edit = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        clear_expressions(material)
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        material.set_editor_property('material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
        inputs = {
            'UV': edit.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, -600, 0),
            'Strength': edit.create_material_expression(material, unreal.MaterialExpressionScalarParameter, -600, 200),
        }
        inputs['Strength'].set_editor_property('parameter_name', 'Strength')
        inputs['Strength'].set_editor_property('default_value', 0.5)
        node = edit.create_material_expression(material, unreal.MaterialExpressionCustom, -300, 0)
        quiet(node, 'code', FALLOFF)
        quiet(node, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        node.set_editor_property('inputs', pins)
        for name, source in inputs.items():
            if not edit.connect_material_expressions(source, '', node, name):
                raise RuntimeError('Cannot connect ' + name)
        black = edit.create_material_expression(material, unreal.MaterialExpressionConstant3Vector, -300, -200)
        for source, channel in [(black, unreal.MaterialProperty.MP_BASE_COLOR),
                                (node, unreal.MaterialProperty.MP_OPACITY)]:
            if not edit.connect_material_property(source, '', channel):
                raise RuntimeError('Cannot connect ' + str(channel))
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Cannot save ' + path)
    print('CHARACTER_CONTACT_SHADOW_SAVED', path)


if __name__ == '__main__':
    build()
