"""Saved coastal fortress finishes and the bounded native platform edge fit."""
import unreal

from import_cottage_props import promote
from import_cragstone_structures import ROOT, SOURCE
from material_graph_edit import mesh_position, model_normal, quiet
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather


def detail_tier(candidate):
    editing = unreal.MaterialEditingLibrary
    surface = next(node for node in editing.get_material_expressions(candidate)
                   if isinstance(node, unreal.MaterialExpressionCustom) and 'FineDetail' in node.get_editor_property('code'))
    high = editing.create_material_expression(candidate, unreal.MaterialExpressionConstant)
    low = editing.create_material_expression(candidate, unreal.MaterialExpressionConstant)
    quiet(high, 'r', 1)
    quiet(low, 'r', 0)
    enabled = editing.create_material_expression(candidate, unreal.MaterialExpressionStaticSwitchParameter)
    quiet(enabled, 'parameter_name', 'SurfaceTierEnabled')
    quiet(enabled, 'default_value', True)
    gate = editing.create_material_expression(candidate, unreal.MaterialExpressionStaticSwitchParameter)
    quiet(gate, 'parameter_name', 'SurfaceTierHigh')
    quiet(gate, 'default_value', True)
    pin = unreal.CustomInput()
    quiet(pin, 'input_name', 'FineDetail')
    quiet(surface, 'inputs', [*surface.get_editor_property('inputs'), pin])
    for source, target, name in ((high, enabled, 'True'), (low, enabled, 'False'),
                                 (enabled, gate, 'True'), (low, gate, 'False'), (gate, surface, 'FineDetail')):
        if not editing.connect_material_expressions(source, '', target, name):
            raise RuntimeError('Cannot connect coastal detail tier: '+name)


def fit_platform_edge(candidate):
    # The 1060 cm chamber fits inside the 1100 cm exterior folds. Only the
    # oversized rim moves into that wall thickness; marble and Z stay native.
    editing = unreal.MaterialEditingLibrary
    position = editing.create_material_expression(candidate, unreal.MaterialExpressionWorldPosition)
    quiet(position, 'world_position_shader_offset', unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    model = mesh_position(candidate, position)
    fit = editing.create_material_expression(candidate, unreal.MaterialExpressionCustom)
    pin = unreal.CustomInput()
    quiet(pin, 'input_name', 'Model')
    quiet(fit, 'inputs', [pin])
    quiet(fit, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(fit, 'code', 'return float3(clamp(Model.xy,-1070.0,1070.0)-Model.xy,0);')
    transform = editing.create_material_expression(candidate, unreal.MaterialExpressionTransform)
    quiet(transform, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    quiet(transform, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    if not (editing.connect_material_expressions(model, '', fit, 'Model') and
            editing.connect_material_expressions(fit, '', transform, '') and
            editing.connect_material_property(transform, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
        raise RuntimeError('Cannot connect coastal platform fit')


def import_rust():
    path = ROOT+'Coastal/T_BloodRust'
    task = unreal.AssetImportTask()
    for name, value in dict(filename=str(SOURCE/'Coastal/blood-rust.png'),
                            destination_path=ROOT+'Coastal', destination_name='T_BloodRust',
                            automated=True, replace_existing=True, save=False).items():
        task.set_editor_property(name, value)
    task.set_editor_property('factory', unreal.TextureFactory())
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(path)
    if not texture:
        raise RuntimeError('Missing coastal corrosion texture')
    for name, value in dict(srgb=True, never_stream=False,
                            compression_settings=unreal.TextureCompressionSettings.TC_BC7,
                            address_x=unreal.TextureAddress.TA_WRAP, address_y=unreal.TextureAddress.TA_WRAP,
                            power_of_two_mode=unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO,
                            mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SHARPEN2).items():
        texture.set_editor_property(name, value)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Cannot save coastal corrosion texture')
    return texture


def build():
    stone = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not stone:
        raise RuntimeError('Missing shared sanctuary mineral source')
    rust = import_rust()
    # Name, public shader, authored role mode, exterior weather response. The platform's marble,
    # greens and stairs are also worn by placements open to the sky, so they compose the gated
    # stage too, which stays dry under a roof (#4596).
    recipes = (
        ('Stone', 'stone', 1, weather.STONE), ('Roof', 'roof', 1, weather.STONE),
        ('Paving', 'approach-stone', 1, weather.STONE), ('Foundation', 'approach-stone', 2, weather.STONE),
        ('Iron', 'blood-rust', 1, weather.IRON), ('NativeIron', 'blood-rust', 0, weather.IRON),
        ('Plaque', 'plaque', 1, None), ('Green', 'green', 1, weather.STONE),
        ('DarkGreen', 'dark-green', 1, weather.STONE), ('Marble', 'floor-stone', 1, weather.STONE),
        ('Stair', 'stair-stone', 1, weather.STONE), ('StairBacking', 'stair-stone', 0, weather.STONE),
        ('GalleryFloor', 'gallery-floor', 1, None))
    result = []
    for name, shader, kind, response in recipes:
        path = SOURCE/'Coastal'/(shader+'.hlsl')
        code = path.read_text(encoding='ascii')
        def extend(candidate):
            if 'ModelNormal' in code:
                model_normal(candidate)
            detail_tier(candidate)
            quiet(candidate, 'two_sided', False)
            if name in ('Green', 'DarkGreen'):
                fit_platform_edge(candidate)
        candidate = material({'stone': {'base': rust if shader == 'blood-rust' else stone}}, path, kind,
                             model_space=True, exterior_weather={'response': response} if response is not None else None,
                             extend=extend)
        if response is None:
            exempt(candidate, 'interior')
        result.append(promote(candidate, ROOT+'Coastal/M_'+name))
    # The original approach rail faces are hidden; their native physics remains.
    candidate = unreal.new_object(unreal.Material)
    quiet(candidate, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
    quiet(candidate, 'two_sided', False)
    quiet(candidate, 'used_with_instanced_static_meshes', True)
    zero = unreal.MaterialEditingLibrary.create_material_expression(candidate, unreal.MaterialExpressionConstant)
    quiet(zero, 'r', 0)
    unreal.MaterialEditingLibrary.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    exempt(candidate, 'hidden-source')
    result.append(promote(candidate, ROOT+'Coastal/M_HiddenRail'))
    return result
