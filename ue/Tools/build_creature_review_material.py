"""Build the unlit region inspection shader, with no creature or Local inputs.

Run through UE Python outside PIE. Region packing is linear RGB skin/cloth/metal;
leather is the residual weight. This shader never changes the normal PBR master.
"""
import unreal
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions


def build():
    editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    if editor.get_game_world():
        raise RuntimeError('Stop PIE before generating authored material assets')
    root = '/Game/Mattekar/RuntimeContent'
    name = 'M_CreatureReviewRegions'
    material = unreal.load_asset(root + '/' + name)
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, root, unreal.Material, unreal.MaterialFactoryNew())
    edit = unreal.MaterialEditingLibrary
    clear_expressions(material)
    material.set_editor_property('two_sided', True)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('used_with_skeletal_mesh', True)
    sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D, -600, 0)
    sample.set_editor_property('parameter_name', 'RegionMask')
    sample.set_editor_property('texture', unreal.load_asset(root + '/T_CreaturePilotDataDefault'))
    sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    gain = edit.create_material_expression(material, unreal.MaterialExpressionScalarParameter, -600, 250)
    gain.set_editor_property('parameter_name', 'Gain')
    gain.set_editor_property('default_value', 1.0)
    color = edit.create_material_expression(material, unreal.MaterialExpressionCustom, -200, 0)
    color.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('Mask', 'Gain'):
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    color.set_editor_property('inputs', inputs)
    color.set_editor_property('code', '''
float3 w = saturate(Mask);
float sum = w.r + w.g + w.b;
float leather = max(0.0, 1.0 - sum);
return Gain * (w.r * float3(0,1,1) + w.g * float3(0.08,0.15,1)
    + w.b * float3(1,1,0) + leather * float3(1,0.18,0)) / max(1.0,sum);
''')
    assert edit.connect_material_expressions(sample, 'RGB', color, 'Mask')
    assert edit.connect_material_expressions(gain, '', color, 'Gain')
    assert edit.connect_material_property(color, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    errors = edit.recompile_material(material)
    if errors:
        raise RuntimeError('Region shader compile failed: ' + str(errors))
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_REVIEW_REGIONS_READY ' + material.get_path_name())


if __name__ == '__main__':
    build()
