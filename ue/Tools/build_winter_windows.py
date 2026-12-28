"""Build the additive leaded-glass overlay. Run build() in the editor with PIE stopped."""
import unreal

from glow_gain_graph import lighting_collection
from material_graph_edit import batch, clear_expressions, quiet
from material_weather_intent import exempt


# The exterior slot still draws its own glass. Add light between the lead strips,
# filtering the lattice to its mean at distance so it never breaks into sparkles.
GLASS = """
float2 p = UV * float2(5, 3);
float2 diagonal = float2(p.x+p.y, p.x-p.y);
float2 lead = abs(frac(diagonal + .5) - .5);
float2 filterWidth = max(fwidth(diagonal), .001);
float2 glass = smoothstep(.055 - .5*filterWidth, .055 + .5*filterWidth, lead);
glass = lerp(glass, .89, saturate(filterWidth));
float2 diamond = floor(diagonal);
float seed = frac(52.982 * frac(dot(diamond, float2(.0671,.00584))));
float light = lerp(.66, 1.0, seed);
float2 edge = abs(frac(UV) - .5) * 2;
float vignette = 1.0 - .53 * dot(edge,edge) * .5;
return Gain * float3(1,.32,.053) * light * vignette * glass.x * glass.y * 1.85;
"""

# Paper diffuses the light. Keep the actual timber lattice visible and vary
# the strength across each screen as if a lamp stood behind one end. One UV
# tile is one screen. Lamps stand behind some rooms, not all: sample a smooth
# 3D room-scale value-noise field in object-relative space so broad shoji walls
# (such as the Hebian-To pagoda and Shoushi jeweler) read as lit and dark rooms
# without pixel-derivative centre reconstruction or rounding seams (#8095, #8505).
PAPER = """
float2 p = frac(UV);
float diffuse = exp(-dot((p-.5)*float2(3.8,2.2), (p-.5)*float2(3.8,2.2)));
float light = .05 + .27 * diffuse + .035 * sin(12.56*p.x);
float3 q = Local / float3(340.0, 340.0, 520.0) + frac(dot(Origin, float3(.000731, .000917, .000413))) * 37.0;
float3 i = floor(q);
float3 f = q - i;
float3 u = f * f * (3.0 - 2.0 * f);
float v = 0.0;
[unroll]
for (int dz = 0; dz <= 1; ++dz)
{
    float wz = dz == 0 ? (1.0 - u.z) : u.z;
    [unroll]
    for (int dy = 0; dy <= 1; ++dy)
    {
        float wy = dy == 0 ? (1.0 - u.y) : u.y;
        [unroll]
        for (int dx = 0; dx <= 1; ++dx)
        {
            float wx = dx == 0 ? (1.0 - u.x) : u.x;
            float3 c = frac((i + float3(dx, dy, dz)) * float3(0.1031, 0.1030, 0.0973));
            c += dot(c, c.yzx + 33.33);
            v += frac((c.x + c.y) * c.z) * wx * wy * wz;
        }
    }
}
float lamp = smoothstep(0.42, 0.70, v);
return Gain * float3(1,.29,.051) * light * lamp;
"""


def build(screen_only=False):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before building winter windows")
    collection = lighting_collection()
    name = 'WinterWindowGlow'
    scalars = list(collection.get_editor_property('scalar_parameters'))
    if name not in {str(p.get_editor_property('parameter_name')) for p in scalars}:
        parameter = unreal.CollectionScalarParameter()
        parameter.set_editor_property('parameter_name', name)
        parameter.set_editor_property('default_value', 0.0)
        collection.set_editor_property('scalar_parameters', scalars + [parameter])
        if not unreal.EditorAssetLibrary.save_loaded_asset(collection):
            raise RuntimeError('Cannot save lighting collection')

    if not screen_only:
        _overlay(collection, name, 'M_WinterWindowGlow', GLASS)
    _overlay(collection, name, 'M_WinterScreenGlow', PAPER, rooms=True)


def _overlay(collection, name, asset, code, rooms=False):
    folder = '/Game/Mattekar/RuntimeContent'
    path = f'{folder}/{asset}'
    material = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path)
                else unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                    asset, folder, unreal.Material, unreal.MaterialFactoryNew()))
    edit = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'two_sided', True)
        # Before depth of field, so the Winter grade reaches the lit glass with every upscaler (#10073).
        quiet(material, 'translucency_pass', unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
        shader = edit.create_material_expression(material, unreal.MaterialExpressionCustom)
        quiet(shader, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        quiet(shader, 'code', code)
        uv = edit.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        gain = edit.create_material_expression(material, unreal.MaterialExpressionCollectionParameter)
        gain.set_editor_property('collection', collection)
        gain.set_editor_property('parameter_name', name)
        labels = ('UV', 'Gain', 'Local', 'Origin') if rooms else ('UV', 'Gain')
        pins = [unreal.CustomInput() for _ in labels]
        for pin, label in zip(pins, labels):
            quiet(pin, 'input_name', label)
        shader.set_editor_property('inputs', pins)
        edit.connect_material_expressions(uv, '', shader, 'UV')
        edit.connect_material_expressions(gain, '', shader, 'Gain')
        if rooms:
            # Relative to the object, so the field stays put on the building and keeps float precision.
            world = edit.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
            origin = edit.create_material_expression(material, unreal.MaterialExpressionObjectPositionWS)
            local = edit.create_material_expression(material, unreal.MaterialExpressionSubtract)
            edit.connect_material_expressions(world, '', local, 'A')
            edit.connect_material_expressions(origin, '', local, 'B')
            edit.connect_material_expressions(local, '', shader, 'Local')
            edit.connect_material_expressions(origin, '', shader, 'Origin')
        edit.connect_material_property(shader, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        edit.layout_material_expressions(material)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    exempt(material, 'emissive')
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError('Cannot save ' + path)
