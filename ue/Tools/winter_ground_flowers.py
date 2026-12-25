"""Winter on the small orange and yellow rosettes (020007A5/A6)."""
import unreal

from material_graph_edit import batch, quiet, require_no_play_session
from seasonal_vegetation_material import custom_node, find_custom, root_input, season_inputs


# Both setups are a single coloured rosette. There is no woody part to keep.
# Stagger the loss of whole heads like the flowering bushes. Use the mask so
# turning off wind offsets at distance cannot bring the flowers back.
RESPONSE = 'Winter ground flower'
WEIGHT = '''
float Winter = saturate(Season) * step(0.5, Enabled);
float Straw = Winter * saturate(Cover * 2.0);
float Hide = Cover > 0.5 && Winter > 0.15 + 0.70 * Random ? 1.0 : 0.0;
return float2(Straw, Hide);
'''
TINT = '''
float L = dot(Surface, float3(0.2126, 0.7152, 0.0722));
return lerp(Surface, L * float3(0.80, 0.64, 0.40), Response.x);
'''


def apply(material, *, authored):
    """Keep the runtime master's cutout. The authored mesh starts opaque."""
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    output = unreal.CustomMaterialOutputType
    prefix = RESPONSE + ' '
    weight = find_custom(material, prefix + 'response')
    if weight is None:
        season, cover = season_inputs(material, 2500, 1600)
        enabled = mel.create_material_expression(material, unreal.MaterialExpressionScalarParameter, 2500, 1800)
        enabled.set_editor_property('parameter_name', 'WinterGroundFlower')
        enabled.set_editor_property('use_custom_primitive_data', True)
        enabled.set_editor_property('primitive_data_index', 11)  # AcPrimitiveDataSlots::GroundFlower
        random = mel.create_material_expression(material, unreal.MaterialExpressionPerInstanceRandom, 2500, 1900)
        weight = custom_node(material, prefix + 'response', WEIGHT,
                             [('Season', season, ''), ('Cover', cover, ''), ('Enabled', enabled, ''),
                              ('Random', random, '')], output.CMOT_FLOAT2, 2780, 1600)
    else:
        weight.set_editor_property('code', WEIGHT)

    def wrap(target, name, code, kind, y):
        existing = find_custom(material, prefix + name)
        if existing:
            existing.set_editor_property('code', code)
            return
        bindings = [('Response', weight, '')]
        if target != prop.MP_OPACITY_MASK or not authored:
            source, pin = root_input(material, target)
            bindings.append(('Surface', source, pin))
        node = custom_node(material, prefix + name, code, bindings, kind, 3100, y)
        if not mel.connect_material_property(node, '', target):
            raise RuntimeError('Cannot connect ' + name + ' on ' + material.get_name())

    wrap(prop.MP_BASE_COLOR, 'straw', TINT, output.CMOT_FLOAT3, 1200)
    if authored:
        wrap(prop.MP_SUBSURFACE_COLOR, 'transmission', TINT, output.CMOT_FLOAT3, 1400)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
    mask = 'return 1.0 - Response.y;' if authored else 'return Surface * (1.0 - Response.y);'
    wrap(prop.MP_OPACITY_MASK, 'mask', mask, output.CMOT_FLOAT1, 1600)


def refresh():
    require_no_play_session('Refreshing Winter ground flowers')
    runtime = '/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface'
    yellow = '/Game/Mattekar/Rendition/WorldArt/CloudScenery/Materials/M_YellowGroundcover_LOD'
    orange = '/Game/Mattekar/Rendition/WorldArt/CloudScenery/Materials/M_OrangeGroundcover_LOD0'
    for path in [runtime, orange] + [yellow + str(level) for level in range(4)]:
        material = unreal.load_asset(path)
        with batch(material) as build:
            apply(material, authored=path != runtime)
        errors = build.errors or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors or not unreal.EditorAssetLibrary.save_loaded_asset(material):
            raise RuntimeError(f'Winter ground flower failed on {path}: {errors}')
        print('Saved', path)
