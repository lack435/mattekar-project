"""Compare original/pruned masonry on the GPU in the editor, outside PIE."""
import os
import sys
import unreal

sys.path.insert(0, os.path.dirname(__file__))
from holtburg_authored import authored_shader
from building_stone_optimization import prune_maintenance_neighbors


def verify():
    mel = unreal.MaterialEditingLibrary
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    if world is None:
        raise RuntimeError('Stop PIE before verifying the building shader')
    material = unreal.new_object(unreal.Material)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    uv = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
    compare = mel.create_material_expression(material, unreal.MaterialExpressionCustom)
    original = authored_shader('stone-01')
    optimized = prune_maintenance_neighbors(original).replace('Fieldstone', 'PrunedFieldstone').replace('stonework', 'pruned')
    compare.set_editor_property('code', original + optimized + '''
float2 p = UV * 72 - 4;
// Half the grid covers exact row boundaries and half-cell points.
if (UV.x > .5) p = floor(p * 2) * .5;
float2 aNormal, bNormal, aTraits, bTraits;
float4 a = stonework.maintenance(p, aNormal, aTraits);
float4 b = pruned.maintenance(p, bNormal, bTraits);
float4 error = abs(a-b) + float4(abs(aNormal-bNormal), abs(aTraits-bTraits));
return dot(error, 1).xxx;
''')
    compare.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    entry = unreal.CustomInput()
    entry.set_editor_property('input_name', 'UV')
    compare.set_editor_property('inputs', [entry])
    assert mel.connect_material_expressions(uv, '', compare, 'UV')
    assert mel.connect_material_property(compare, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(material)
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    errors = list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:
        raise RuntimeError(str(errors))
    target = unreal.RenderingLibrary.create_render_target2d(world, 512, 512,
        unreal.TextureRenderTargetFormat.RTF_RGBA32F, unreal.LinearColor(-1, -1, -1, 1))
    try:
        unreal.RenderingLibrary.draw_material_to_render_target(world, target, material)
        pixels = unreal.RenderingLibrary.read_render_target_raw(world, target, normalize=False)
        assert len(pixels) == 512 * 512, len(pixels)
        minimum = min(p.r for p in pixels)
        maximum = max(p.r for p in pixels)
        assert all(p.r == 0 and p.g == 0 and p.b == 0 for p in pixels), (minimum, maximum)
        print('BUILDING_PRUNING_GPU PASS', len(pixels), 'samples; exact field, normal and traits match')
    finally:
        unreal.RenderingLibrary.release_render_target2d(target)


if __name__ == '__main__':
    verify()
