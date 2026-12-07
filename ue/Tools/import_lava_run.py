"""Build the lava run (#3707) from its exact promoted payload: the flowing-lava material and the flow
surface the 1554 volcano's run lays down its gully (UAcLavaRunComponent).

Run in the editor with PIE stopped: py ue/Tools/import_lava_run.py
"""
import hashlib
import json
import os
from pathlib import Path
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_runtime_content_base import connect_property, expression, scalar
from import_magma_pool import COLOUR, EMISSIVE, FOLDER, ROUGHNESS, custom
from material_graph_edit import clear_expressions
import material_weather_intent

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/LavaRun'

# Two looks, blended by how fresh the lava is (vertex colour green: full at the vent, none from a
# third of the way down). Lower down it is the magma pool's crust: torn plates over the melt, their
# cracks opening and closing, here drifting slowly downhill (V runs down the flow, in metres). Fresh,
# it is a molten cascade: braided channels of open melt streaming down quickly, stretched along the
# flow, with thin torn skins of crust riding between them. Each layer moves at one speed, so nothing
# shears as time runs on. Heat (vertex colour red) is full in the stream and none at its edges.
FIELD = r"""
float2 P = UV * 2.6;
P.y -= Clock * 0.05;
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
float Open = 0.5 + 0.5 * sin(P.x * 1.2 + sin(P.y * 0.9) * 1.7 + Plate * 9.0);
float Width = lerp(0.015, 0.11, Open * Open);
float Crack = 1.0 - smoothstep(0.0, Width, Gap);
float Shoulder = 1.0 - smoothstep(Width, Width * 3.5 + 0.06, Gap);
float2 Q = P * 0.35;
float Broken = sin(Q.x * 1.3 + sin(Q.y * 2.1 + 0.7) * 1.4) * sin(Q.y * 1.7 + sin(Q.x * 1.9 + 2.2) * 1.2 + Clock * 0.012);
float Melt = smoothstep(0.2, 0.65, Broken) * smoothstep(0.05, 0.4, Gap + Broken * 0.3);
float Period = lerp(18.0, 34.0, frac(Plate * 7.13));
float Pulse = 0.5 + 0.5 * sin(Clock * 6.2831853 / Period + Plate * 40.0);
float Swell = 0.5 + 0.5 * sin(Clock * 0.21 + Q.x * 1.7 - Q.y * 1.1);
float CrustMolten = saturate(max(Crack, Melt));
float CrustHot = saturate(Crack * (0.4 + 0.6 * Pulse) + Melt * (0.6 + 0.4 * Swell));
// The cascade: channels braiding as they stream down, skins tearing between them.
float2 M = float2(UV.x * 3.2, UV.y * 0.9 - Clock * 0.55);
float B1 = sin(M.x * 2.1 + sin(M.y * 1.3) * 2.2 + sin(M.y * 0.7 + 1.9) * 1.1);
float B2 = sin(M.x * 3.7 - sin(M.y * 1.9 + 0.4) * 1.6 + 0.8);
float Braid = smoothstep(0.1, 0.75, max(B1, B2 * 0.8));
float Tear = 0.5 + 0.5 * sin(M.x * 5.3 + M.y * 2.7 + sin(M.y * 3.1) * 1.2);
float Skin = smoothstep(0.55, 0.9, Tear) * (1.0 - Braid);
float RunMolten = saturate(1.0 - Skin * 0.85);
float RunHot = saturate(Braid + (1.0 - Skin) * 0.55);
float Molten = lerp(CrustMolten, RunMolten, Fresh);
float Hot = Heat * lerp(CrustHot, RunHot * 1.6, Fresh);
return float4(lerp(Plate, Tear, Fresh), Heat * Molten, Hot, Heat * lerp(Shoulder, Skin, Fresh));
"""


def material():
    mel = unreal.MaterialEditingLibrary
    name = 'M_lava_run'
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
    field = custom(mat, 'Lava run crust and cascade', FIELD, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                   {'UV': (uv, ''), 'Heat': (colour, 'R'), 'Fresh': (colour, 'G'), 'Clock': (clock, '')}, -800, 100)
    base = custom(mat, 'Lava crust colour', COLOUR, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Field': (field, '')}, -400, -100)
    glow = custom(mat, 'Lava glow', EMISSIVE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Field': (field, ''), 'Gain': (gain, ''), 'Enabled': (enabled, '')}, -400, 100)
    rough = custom(mat, 'Lava roughness', ROUGHNESS, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                   {'Field': (field, '')}, -400, 300)
    connect_property(mel, base, '', unreal.MaterialProperty.MP_BASE_COLOR)
    connect_property(mel, glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    connect_property(mel, rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(mat)
    # Molten rock: rain boils off it before it can wet or settle.
    material_weather_intent.exempt(mat, 'molten-rock')
    # Look development recompiles it in PIE, where it cannot be saved.
    in_pie = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not in_pie and not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Could not save '+name)
    return mat


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before building the lava run')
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
        [unreal.Vector2D(*v) for v in data['uvs']], mat, FOLDER+'/SM_lava_run', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh or not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Could not import SM_lava_run')
    print('LAVA_RUN_IMPORTED', len(data['triangles'])//3, 'triangles')


if __name__ == '__main__':
    # 'material' rebuilds only the material, for look development (PIE may run).
    material() if sys.argv[1:] == ['material'] else build()
