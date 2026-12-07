"""Build the magma pool (#3657) from its exact promoted payload: the cooling-magma material and the
pool surface the fire at the volcano's 03F2 cave entrance lays (UAcFireplaceFireComponent).

Run in the editor with PIE stopped: py ue/Tools/import_magma_pool.py
"""
import hashlib
import json
import os
from pathlib import Path
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_runtime_content_base import connect, connect_property, expression, scalar
from material_graph_edit import clear_expressions
import material_weather_intent

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/MagmaPool'
# Beside the fire kits: the authored-mesh importer saves there.
FOLDER = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props'

# Broken crust plates (30 to 60 cm) over the melt, in the pool's own metres so they hold still as
# the world's origin moves. The domain is warped and the cells jittered hard, so the plates read
# as torn slabs, not tiles; the cracks between them open and close along their length, and where
# the crust has broken up altogether the melt lies open in irregular pools. Each plate's cracks
# pulse on its own slow cycle and the open melt swells and recedes, so the heat breathes without
# flowing. Heat (vertex colour red) is full inside the pool and none at its lip.
FIELD = r"""
float2 P = UV * 2.6;
P += 0.30 * float2(sin(P.y * 1.7 + 1.3) + 0.6 * sin(P.y * 3.7 + P.x * 1.1),
                   cos(P.x * 1.9 + 0.4) + 0.6 * sin(P.x * 3.3 - P.y * 1.3));
float2 I = floor(P), F = frac(P);
float First = 100.0, Second = 100.0, Plate = 0.0;
[unroll] for (int Y = -1; Y <= 1; ++Y)
[unroll] for (int X = -1; X <= 1; ++X)
{
    float2 C = float2(X, Y), K = I + C;
    float2 H = frac(sin(float2(dot(K, float2(127.1, 311.7)), dot(K, float2(269.5, 183.3)))) * 43758.5453);
    float2 D = C + 0.04 + H * 0.92 - F;
    float Distance = length(D);
    if (Distance < First) { Second = First; First = Distance; Plate = H.x; }
    else { Second = min(Second, Distance); }
}
float Gap = Second - First;
// The cracks run from hairlines to hand-wide rifts along their length.
float Open = 0.5 + 0.5 * sin(UV.x * 3.1 + sin(UV.y * 2.3) * 1.7 + Plate * 9.0);
float Width = lerp(0.015, 0.11, Open * Open);
float Crack = 1.0 - smoothstep(0.0, Width, Gap);
float Shoulder = 1.0 - smoothstep(Width, Width * 3.5 + 0.06, Gap);
// Open melt where the crust has broken up: slow, irregular, low-frequency patches.
float2 Q = UV * 0.9;
float Broken = sin(Q.x * 1.3 + sin(Q.y * 2.1 + 0.7) * 1.4) * sin(Q.y * 1.7 + sin(Q.x * 1.9 + 2.2) * 1.2 + Clock * 0.012);
float Melt = smoothstep(0.2, 0.65, Broken) * smoothstep(0.05, 0.4, Gap + Broken * 0.3);
float Period = lerp(18.0, 34.0, frac(Plate * 7.13));
float Pulse = 0.5 + 0.5 * sin(Clock * 6.2831853 / Period + Plate * 40.0);
float Swell = 0.5 + 0.5 * sin(Clock * 0.21 + Q.x * 1.7 - Q.y * 1.1);
float Molten = saturate(max(Crack, Melt));
float Hot = Heat * saturate(Crack * (0.4 + 0.6 * Pulse) + Melt * (0.6 + 0.4 * Swell));
return float4(Plate, Heat * Molten, Hot, Heat * Shoulder);
"""
# The cold crust is near-black basalt, a shade warmer and redder toward its cracks.
COLOUR = r"""
float3 Crust = lerp(float3(0.008, 0.0075, 0.007), float3(0.02, 0.018, 0.016), Field.x);
Crust = lerp(Crust, float3(0.05, 0.016, 0.006), Field.w * 0.6);
return lerp(Crust, float3(0.08, 0.016, 0.002), Field.y);
"""
# Molten rock glows red-orange, the hottest toward yellow; the crust beside a crack holds a dull
# red heat. Cold (the fire out), the pool keeps a faint ember.
EMISSIVE = r"""
float Hot = Field.z;
float3 Glow = lerp(float3(1.0, 0.13, 0.015), float3(1.0, 0.5, 0.1), smoothstep(0.6, 1.0, Hot));
float3 Ember = float3(1.0, 0.1, 0.01) * Field.w * 0.006;
return (Glow * pow(Hot, 1.5) + Ember) * Gain * lerp(0.06, 1.0, Enabled);
"""
ROUGHNESS = r"""
return lerp(lerp(0.8, 0.94, Field.x), 0.4, Field.y);
"""


def custom(mat, description, code, output, inputs, x, y):
    node = expression(mat, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property('description', description)
    node.set_editor_property('code', code)
    node.set_editor_property('output_type', output)
    fields = []
    for name in inputs:
        field = unreal.CustomInput()
        field.set_editor_property('input_name', name)
        fields.append(field)
    node.set_editor_property('inputs', fields)
    for name, (source, pin) in inputs.items():
        connect(unreal.MaterialEditingLibrary, source, pin, node, name)
    return node


def material():
    mel = unreal.MaterialEditingLibrary
    name = 'M_magma_pool'
    mat = unreal.load_asset(FOLDER+'/'+name)
    if mat is None:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    else:
        clear_expressions(mat)
    uv = expression(mat, unreal.MaterialExpressionTextureCoordinate, -1200, 0)
    colour = expression(mat, unreal.MaterialExpressionVertexColor, -1200, 120)
    clock = expression(mat, unreal.MaterialExpressionTime, -1200, 260)
    enabled = scalar(mat, 'HeatEnabled', 1.0, -1200, 360)
    gain = scalar(mat, 'HeatGain', 24.0, -1200, 460)
    field = custom(mat, 'Magma crust plates and seams', FIELD, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                   {'UV': (uv, ''), 'Heat': (colour, 'R'), 'Clock': (clock, '')}, -800, 100)
    base = custom(mat, 'Magma crust colour', COLOUR, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Field': (field, '')}, -400, -100)
    glow = custom(mat, 'Magma glow', EMISSIVE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Field': (field, ''), 'Gain': (gain, ''), 'Enabled': (enabled, '')}, -400, 100)
    rough = custom(mat, 'Magma roughness', ROUGHNESS, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                   {'Field': (field, '')}, -400, 300)
    connect_property(mel, base, '', unreal.MaterialProperty.MP_BASE_COLOR)
    connect_property(mel, glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    connect_property(mel, rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(mat)
    # Molten rock in a cave mouth under the volcano: rain never reaches it, and it would boil off.
    material_weather_intent.exempt(mat, 'sheltered-molten')
    # Look development recompiles it in PIE, where it cannot be saved.
    in_pie = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not in_pie and not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Could not save '+name)
    return mat


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before building the magma pool')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    entry = manifest['assets'][0]
    raw = (SOURCE/entry['file']).read_bytes()
    if hashlib.sha256(raw).hexdigest() != entry['sha256']:
        raise RuntimeError('Promotion hash mismatch: '+entry['file'])
    data = json.loads(raw)
    if data['schema'] != 'mattekar.authored-static-mesh.v1' or data['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported authored payload: '+entry['file'])
    mat = material()
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']], mat, FOLDER+'/SM_magma_pool', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh or not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Could not import SM_magma_pool')
    print('MAGMA_POOL_IMPORTED', len(data['triangles'])//3, 'triangles')


if __name__ == '__main__':
    # 'material' rebuilds only the material, for look development (PIE may run).
    material() if sys.argv[1:] == ['material'] else build()
