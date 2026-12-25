"""The master of winter's lying snow slabs on roofs and tops (ADR 0062, #7940).

UAcWinterRoofSnow attaches a generated slab (AcWinterRoofSnowMesh) under each snowy outdoor placement while Winter
is in effect, and hides it otherwise, so this master needs no season gate of its own. The slab's vertex colour
carries its depth (R, 255 = 51 cm, or frost on ice), rolled edge (G) and ice fringe (B, or how far snow on stone has broken up). Patches on the metre grid (UV0)
modulate the same settled snow and world-space facets as the underlying cap. A=0 marks a walkable deck, with
traffic wear in R. Snow takes no rain.

Run in the editor with PIE stopped: py ue/Tools/winter_roof_snow_material.py
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, require_no_play_session  # noqa: E402
from material_weather_intent import exempt  # noqa: E402
import precision_field  # noqa: E402
from snow_glint_graph import SNOW_SHADING_INCLUDE, apply_surface_glints  # noqa: E402
from winter_cap_graph import PATCH_HLSL, REVEAL_HLSL, WORLD_MPC  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Seasons'
NAME = 'M_WinterRoofSnow'


def retain_roof_surfaces():
    """Run after reimporting the kits. Keep only faces the underlying shell cannot approximate."""
    require_no_play_session('Retaining winter roof surfaces')
    root = '/Game/Mattekar/Rendition/Holtburg/'
    sho = '/Game/Mattekar/Rendition/WorldArt/Sho/'
    meshes = [
        root + 'Tavern/SM_Roof',
        root + 'Fixtures/SM_Well',
        root + 'Town/GeneralStore/SM_roof',
        root + 'Town/TraderShack/SM_roof',
        '/Game/Mattekar/Rendition/WorldArt/DryreachCottage/SM_01001050',
        '/Game/Mattekar/Rendition/WorldArt/LytelthorpeLogCottage/SM_010017FE',
        sho + 'Smith/SM_exterior',
        sho + 'Inn/SM_exterior',
        sho + 'Trader/SM_exterior',
        sho + 'Archmage/SM_exterior',
        sho + 'Fletcher/SM_exterior',
        sho + 'Scribe/SM_exterior',
        sho + 'BlackSwan/SM_roof',
        sho + 'Jeweler/SM_roof',
        sho + 'Grocer/SM_roof_lower',
        sho + 'Grocer/SM_roof_upper',
        sho + 'Grocer/Shingled/SM_exterior',
        sho + 'Tower/SM_roof_lower',
        sho + 'Tower/SM_roof_upper',
        sho + 'Arcanum/SM_roof_shop',
        sho + 'Arcanum/SM_roof_tower',
        sho + 'Arcanum/SM_roof_lantern',
        sho + 'Arcanum/SM_roof_bay',
        sho + 'ArcanumB/SM_roof_shop',
        sho + 'ArcanumB/SM_roof_lantern',
        sho + 'ArcanumC/SM_roof_shop',
        sho + 'ArcanumC/SM_roof_lantern',
        sho + 'ArcanumC/SM_roof_porch',
        sho + 'Gates/SM_architecture',
    ]
    meshes += [root + 'Fixtures/Props/SM_railing_' + part + '_oak' for part in ('open_rail', 'post', 'end_panel')]
    meshes += [root + 'Fixtures/Props/SM_alchemy_forge_' + part for part in ('wood', 'stone', 'crucible')]
    for prefix in ('Grocer/SM_', 'Town/Remaster/SM_Barn', 'Town/Remaster/SM_Fletcher', 'Town/Remaster/SM_Mage'):
        meshes += [root + prefix + 'Thatch_' + side for side in ('east', 'west')]
    for path in meshes:
        mesh = unreal.load_asset(path)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Missing winter roof surface ' + path)
        if not mesh.get_editor_property('allow_cpu_access'):
            mesh.set_editor_property('allow_cpu_access', True)
            if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, False):
                raise RuntimeError('Could not retain ' + path)
            print('WINTER_ROOF_RETAINED', path)


COLOR_HLSL = """
DeckMask = 1.0;
[branch] if (Roof < 0.5)
{
    // Broader than the footpath churn. World anchoring carries the patches across span joints.
    float Scuff = AcThawNoise(LWCAbsXY, 158.0, float2(0.559193, 0.829038), float2(4.3, -7.05));
    float Grit = AcThawNoise(LWCAbsXY, 39.0, float2(-0.642788, 0.766044), float2(-4.7, 12.9));
    float Wear = Depth + 0.39 * Scuff + 0.13 * Grit;
    float Slush = smoothstep(0.18, 0.78, Wear);
    // Break through to the actual wet paving and timber under the busiest feet.
    DeckMask = 1.0 - smoothstep(0.55, 0.90, Wear);
    Roughness = lerp(0.64, 0.37, Slush);
    Specular = AC_SNOW_SPECULAR;
    float3 Packed = AcSnowAlbedo * float3(0.50, 0.48, 0.46);
    float3 Film = lerp(Packed, float3(0.115, 0.107, 0.098), Slush);
    return AcSnowShadeAlbedo(Film, Parameters.TangentToWorld[2], 1.0, Parameters.CameraVector);
}
// A cold glassy core and milky rim. Keep it opaque in the snow draw.
[branch] if (Ice > 0.5)
{
    Roughness = lerp(0.19, AC_SNOW_ROUGHNESS, Depth);
    Specular = 0.52;
    float Rim = 1.0 - saturate(dot(Parameters.TangentToWorld[2], Parameters.CameraVector));
    float3 Glacier = lerp(float3(0.38, 0.49, 0.60), float3(0.79, 0.88, 0.92), Rim * Rim);
    return lerp(Glacier, AcSnowAlbedo, Depth);
}
// Snow on leaning stone breaks into crusts and flecks as it runs out (AcWinterRoofSnowMesh::ThinColor is bare).
[branch] if (Ice > 0.0)
{
    float Whole = 1.0 - saturate(Ice * 255.0 / 120.0);
    float Crust = 0.26 * AcThawNoise(LWCAbsXY, 31.0, float2(0.819152, 0.573576), float2(6.4, -3.9))
        + 0.16 * AcThawNoise(LWCAbsXY, 11.0, float2(-0.258819, 0.965926), float2(-9.1, 5.2))
        + 0.10 * AcThawNoise(LWCAbsXY, 3.7, float2(0.529919, 0.848048), float2(2.7, 14.6));
    float Bare = clamp(0.5 + Crust, 0.14, 0.86);
    DeckMask = smoothstep(Bare - 0.12, Bare + 0.12, Whole);
}
// Two octaves of value noise on the slab's own metre grid, hashed on integer cells.
float Patches = 0.0;
float Weight = 0.6;
float Scale = 0.8;
[unroll] for (int Octave = 0; Octave < 2; ++Octave)
{
    float2 P = UV * Scale + Octave * 13.7;
    float2 I = floor(P);
    float2 F = P - I;
    F = F * F * (3.0 - 2.0 * F);
    float Corner[4];
    [unroll] for (int K = 0; K < 4; ++K)
    {
        int2 C = (int2)I + int2(K & 1, K >> 1);
        uint H = (uint)C.x * 1664525u + (uint)C.y * 1013904223u;
        H ^= H >> 16; H *= 0x7feb352du; H ^= H >> 15; H *= 0x846ca68bu; H ^= H >> 16;
        Corner[K] = (float)(H & 0xffffffu) / 16777216.0;
    }
    Patches += lerp(lerp(Corner[0], Corner[1], F.x), lerp(Corner[2], Corner[3], F.x), F.y) * Weight;
    Weight = 0.4;
    Scale = 3.1;
}
// Thin snow at the edge of the cover reads a touch greyer, as packed and wind-worn.
float Fresh = saturate(Depth * 255.0 * 0.2 / 12.0);
float3 Snow = AcSnowAlbedo * lerp(0.90, 1.0, Patches) * lerp(0.94, 1.0, Fresh);
Roughness = AC_SNOW_ROUGHNESS;
Specular = AC_SNOW_SPECULAR;
return AcSnowShadeAlbedo(Snow, Parameters.TangentToWorld[2], 1.0, Parameters.CameraVector);
"""


def _node(material, cls, x, y, **properties):
    node = unreal.MaterialEditingLibrary.create_material_expression(material, cls, x, y)
    for key, value in properties.items():
        node.set_editor_property(key, value)
    return node


def _connect(source, output, target, pin):
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, output, target, pin):
        raise RuntimeError('Winter roof snow: cannot connect ' + pin)


def build():
    require_no_play_session('Building the winter roof snow master')
    path = ROOT + '/' + NAME
    material = unreal.load_asset(path)
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, ROOT, unreal.Material,
                                                                          unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError('Cannot create ' + path)
    clear_expressions(material)
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(material) as compiled:
        material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
        material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        material.set_editor_property('two_sided', False)
        uv = _node(material, unreal.MaterialExpressionTextureCoordinate, -900, 0)
        vertex = _node(material, unreal.MaterialExpressionVertexColor, -900, 160)
        colour = _node(material, unreal.MaterialExpressionCustom, -500, 0, description='Winter roof snow colour',
                       output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3, code=COLOR_HLSL,
                       include_file_paths=[SNOW_SHADING_INCLUDE, '/Plugin/AcBridge/Private/AcSeasonThaw.ush'])
        outputs = []
        for name in ('Roughness', 'Specular', 'DeckMask'):
            entry = unreal.CustomOutput()
            entry.set_editor_property('output_name', name)
            entry.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            outputs.append(entry)
        colour.set_editor_property('additional_outputs', outputs)
        inputs = []
        for name in ('UV', 'Depth', 'Ice', 'Roof', 'AbsXY'):
            entry = unreal.CustomInput()
            entry.set_editor_property('input_name', name)
            inputs.append(entry)
        colour.set_editor_property('inputs', inputs)
        _connect(uv, '', colour, 'UV')
        _connect(vertex, 'R', colour, 'Depth')
        _connect(vertex, 'B', colour, 'Ice')
        _connect(vertex, 'A', colour, 'Roof')
        for output, channel in (('', prop.MP_BASE_COLOR), ('Roughness', prop.MP_ROUGHNESS),
                                ('Specular', prop.MP_SPECULAR)):
            if not mel.connect_material_property(colour, output, channel):
                raise RuntimeError('Winter roof snow: cannot connect ' + str(channel))
        position = precision_field.add_world_position_cm(
            lambda cls, x, y: _node(material, cls, x, y), '/Game/Mattekar/RuntimeContent/MPC_AcWorld', -900, 360)
        xy = _node(material, unreal.MaterialExpressionComponentMask, -700, 360, r=True, g=True, b=False, a=False)
        _connect(position, '', xy, '')
        _connect(xy, '', colour, 'AbsXY')
        roof = _node(material, unreal.MaterialExpressionReroute, -700, 560)
        _connect(vertex, 'A', roof, '')
        apply_surface_glints(material, lambda: position, 'float W = Roof;', {'Roof': roof})
        # The dedicated slab uses its own primitive data, separate from the cap
        # on the placement. The ice can never outlast the slab supporting it.
        weight = _node(material, unreal.MaterialExpressionScalarParameter, -700, 820,
                       parameter_name='RoofSnowWeight', default_value=1.0,
                       use_custom_primitive_data=True, primitive_data_index=0)
        season = _node(material, unreal.MaterialExpressionCollectionParameter, -900, 970,
                       collection=unreal.load_asset(WORLD_MPC), parameter_name='SeasonWinter')
        distance = _node(material, unreal.MaterialExpressionDistance, -700, 1150)
        _connect(_node(material, unreal.MaterialExpressionCameraPositionWS, -950, 1100), '', distance, 'A')
        _connect(_node(material, unreal.MaterialExpressionWorldPosition, -950, 1260), '', distance, 'B')
        inputs = []
        for name in ('Slab', 'Ice', 'WorldPos', 'Season', 'RangeCm', 'DeckMask'):
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', name)
            inputs.append(pin)
        mask = _node(material, unreal.MaterialExpressionCustom, -450, 820,
                     description='Cap reveal on ice and slab fade at range', inputs=inputs,
                     output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                     include_file_paths=['/Engine/Private/RandomInterleavedGradientNoise.ush'],
                     code="""
#if PIXELSHADER
float Coverage = Slab * DeckMask;
[branch] if (Ice > 0.5)
{
    Coverage = min(Coverage, 1.0 - smoothstep(2400.0, 3600.0, RangeCm));
    float Winter = saturate(Season);
    [branch] if (Winter < 1.0)
    {
""" + PATCH_HLSL + REVEAL_HLSL + """
        Coverage = min(Coverage, Reveal);
    }
}
if (Coverage < 1.0)
    return Coverage > InterleavedGradientNoise(Parameters.SvPosition.xy, View.StateFrameIndexMod8) ? 1.0 : 0.0;
#endif
return 1.0;
""")
        _connect(weight, '', mask, 'Slab')
        _connect(colour, 'DeckMask', mask, 'DeckMask')
        _connect(vertex, 'B', mask, 'Ice')
        _connect(position, '', mask, 'WorldPos')
        _connect(season, '', mask, 'Season')
        _connect(distance, '', mask, 'RangeCm')
        if not mel.connect_material_property(mask, '', prop.MP_OPACITY_MASK):
            raise RuntimeError('Cannot connect roof snow fade')
        exempt(material, 'snow-shell')
    if compiled.errors:
        raise RuntimeError(NAME + ': ' + str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(NAME + ': ' + str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Could not save ' + path)
    print('WINTER_ROOF_SNOW_SAVED', path)
    return material


if __name__ == '__main__':
    retain_roof_surfaces()
    build()
