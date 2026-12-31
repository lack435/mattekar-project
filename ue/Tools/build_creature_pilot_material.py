"""Build the authored creature PBR master; no creature or Local inputs are loaded.

Run in UE with PIE stopped: py <absolute path to this file>.
The data default is an original constant pixel, not an authored or retail map.
"""
import importlib
import os
from pathlib import Path
import struct
import sys
import zlib

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import surface_weather_graph
from material_graph_edit import batch, quiet, clear_expressions
# The editor's interpreter keeps sys.modules across runs; use the helper's current source.
importlib.reload(surface_weather_graph)

ROOT = '/Game/Mattekar/RuntimeContent'
RECOLOUR_INCLUDE = '/Plugin/AcBridge/Private/AcItemRecolor.ush'
METAL_REFLECTION_INCLUDE = '/Plugin/AcBridge/Private/AcMetalReflection.ush'
WEATHER_MPC = ROOT + '/MPC_AcWeather'
WORLD_MPC = ROOT + '/MPC_AcWorld'

# The variant tint (#3192): one tint per region-mask channel, each reaching as far as its
# palette.json region says (TintRegions; 0 leaves the authored colour). The mask's alpha is how much of that tint
# a texel takes: 1 (every opaque mask) all of it, 0 none, so paint retail never recolours (the Lugian helm's ivory
# horns) keeps its authored colour on every look. What all three channels hold (white) is the eye's share: palette-5's
# eyes tint (TintEyes) replaces the regions' there; its alpha is 0 for a palette without eyes, which leaves the mask as
# it was (#8541).
REGION_TINTS = """float3 M = saturate(Mask.rgb);
float E = min(M.r, min(M.g, M.b)) * saturate(Eyes.a);
M -= E;
float L = saturate(1.0 - M.r - M.g - M.b - E);
float3 One = float3(1.0, 1.0, 1.0);
float3 T = M.r * lerp(One, Skin, Regions.r) + M.g * lerp(One, Cloth, Regions.g) + M.b * lerp(One, Metal, Regions.b) + L * lerp(One, Leather, Regions.a) + E * Eyes.rgb;
return Base * lerp(One, T / max(M.r + M.g + M.b + L + E, 0.0001), saturate(Mask.a));"""

# A retail variant's markings (#3240: tattoos, cuffs, limb wraps; AcCreaturePilotMarkings.cpp): the overlay the pilot
# composes over the authored UVs (MarkingsMap: the live retail colour, alpha its coverage) draws over the tinted skin
# (region mask R) at MarkingsStrength (ac.CreatureMarkings). The authored base colour's luma over the skin's mean
# (MarkingsDetailLuma) keeps the authored grain under the paint.
MARKINGS = """float A = saturate(Marks.a) * saturate(Strength) * saturate(Mask.r);
[branch] if (A <= 0) return Tinted;
float Luma = dot(Base, float3(0.2126, 0.7152, 0.0722));
float Grain = clamp(Luma / max(DetailLuma, 0.0001), 0.5, 1.5);
return lerp(Tinted, Marks.rgb * Grain, A);"""

# A retail look's face (faces.json; AcCreaturePilotFaces.cpp): where the look's clothing swaps the face texture (the
# Virindi masks), the pilot picks that face's tile of faces.png, a vertical stack of FaceTiles.y tiles, and draws it over
# FaceRect (u0, v0, u1, v1 of the authored UVs), alpha its coverage, before the variant tint, so the tint and the
# rest of the material treat it as authored paint. FaceOn 0 (the default) leaves the authored face.
# The tile is sampled inside the branch, so a creature without faces pays no texture fetch; its gradients are taken
# before the branch, where they are defined, from the unclamped remap so a quad straddling the rect's edge keeps
# its true footprint. Only the sample coordinate is clamped into the tile.
FACE = """float2 F = (Uv - Rect.xy) / max(Rect.zw - Rect.xy, 1e-6);
float Count = max(Tiles.y, 1);
float2 Footprint = float2(F.x, (F.y + Tiles.x) / Count);
float2 Dx = ddx(Footprint);
float2 Dy = ddy(Footprint);
[branch] if (On <= 0 || any(F < 0) || any(F > 1)) return Base;
float2 T = float2(F.x, (saturate(F.y) + Tiles.x) / Count);
float4 Face = FaceMap.SampleGrad(FaceMapSampler, T, Dx, Dy);
return lerp(Base, Face.rgb, saturate(Face.a));"""

# The glow under a look's face (faces-glow.png, an optional stack laid out as faces.png): where the pilot draws a face
# tile, its glow tile replaces EmissiveMap's over the face's outline (alpha), so the Servant's ember eyes or the
# Apostate's lit face glow while the authored face's own glow (its eyes, in emissive.png) goes out with it. A payload
# with faces but no glow stack gets the black default: a swapped face does not glow. The tile is sampled as FACE does,
# and the map by explicit gradients too (the ray-tracing hit shaders have no implicit ones).
# The glow breathes (fx.json glow_pulse; GlowPulsePeriod seconds a breath, dimming by GlowPulseDepth at its lowest)
# where EmissiveMap's alpha is below 1: alpha 1 (every map's default) holds steady, 0 breathes fully. Each creature
# breathes in its own phase, from where it stands, so a group does not pulse in step. Depth 0 (the default) is steady.
FACE_GLOW = """float4 Map = EmissiveMap.SampleGrad(EmissiveMapSampler, Uv, ddx(Uv), ddy(Uv));
float Phase = frac(dot(Where, float3(0.000123, 0.000157, 0.000091)));
float Wave = (WaveSpeed > 0.001) ? (Position.z * 0.0085 * WaveSpeed) : 0.0;
float Cycle = frac(Time / max(Period, 0.001) + Phase - Wave);
float Breath = 0.5 - 0.5 * cos(6.2831853 * Cycle);
if (WaveSpeed > 0.001) {
    Breath = pow(Breath, 1.35);
}
float3 BaseGlow = Map.rgb;
if (MagmaFlow > 0.001) {
    float FlowMask = saturate((1.0 - Map.a) * 1.8);
    float BaseHeat = max(BaseGlow.r, max(BaseGlow.g, BaseGlow.b));
    if (FlowMask > 0.01 && BaseHeat > 0.01) {
        float T = Time * MagmaFlow;
        float3 P = Position * 0.14;
        float3 Warp = float3(
            sin(P.z * 1.45 + T * 1.25 + Phase * 6.283),
            cos(P.z * 1.25 - T * 1.05 + Phase * 4.17),
            sin(P.x * 1.30 + P.y * 1.15 + T * 0.85)
        ) * 0.68;
        float3 Q = P + Warp + float3(0.0, 0.0, T * 1.05);
        float C1 = sin(Q.x * 2.1 + sin(Q.z * 2.2 + Q.y * 1.6));
        float C2 = cos(Q.y * 2.7 - sin(Q.z * 2.6 - Q.x * 1.9));
        float C3 = sin((Q.x - Q.y) * 3.8 + Q.z * 3.6 + T * 1.85);
        float Surge = saturate(0.48 + 0.32 * C1 + 0.24 * C2 + 0.20 * C3);
        float3 B = Position * 0.22 + float3(0.0, 0.0, T * 0.88);
        float Boil = saturate(0.5 + 0.5 * sin(B.x * 2.6 + cos(B.y * 2.4 + T * 1.4)) * cos(B.z * 3.2 + T * 1.9));
        Boil = pow(Boil, 2.0);
        float Slag = smoothstep(0.42, 0.80, saturate(0.5 - 0.5 * C1 * C2 + 0.30 * C3));
        float Temp = saturate(BaseHeat * lerp(0.28, 1.42, Surge) + Boil * 0.46 * BaseHeat - Slag * 0.60 * BaseHeat);
        // True linear-space volcanic blackbody ramp (deep cherry -> vivid magma orange -> hot gold core).
        float3 DeepRed = float3(0.22, 0.004, 0.0005);
        float3 LavaOrange = float3(0.95, 0.095, 0.002);
        float3 HotGold = float3(1.00, 0.36, 0.015);
        float3 Flowing = lerp(DeepRed, LavaOrange, smoothstep(0.06, 0.58, Temp));
        Flowing = lerp(Flowing, HotGold, smoothstep(0.56, 1.00, Temp));
        float LumaBoost = lerp(0.38, 1.36, Surge) + Boil * 0.34;
        BaseGlow = lerp(BaseGlow, Flowing * saturate(BaseHeat * 1.18) * LumaBoost, FlowMask);
    }
}
if (TintClothOn > 0.5 && LiveCloth.a > 0.5) {
    float Peak = max(BaseGlow.r, max(BaseGlow.g, BaseGlow.b));
    float Mid = min(BaseGlow.r, max(BaseGlow.g, BaseGlow.b));
    float Hot = saturate((Mid / max(Peak, 0.0001) - 0.04) / 0.28);
    float3 CoreCol = saturate(LiveCloth.rgb + float3(0.45, 0.42, 0.14));
    BaseGlow = lerp(LiveCloth.rgb, CoreCol, Hot * 0.62) * Peak;
}
float3 Glow = BaseGlow * (1.0 - saturate(Depth) * saturate(1.0 - Map.a) * Breath);
float2 F = (Uv - Rect.xy) / max(Rect.zw - Rect.xy, 1e-6);
float Count = max(Tiles.y, 1);
float2 Footprint = float2(F.x, (F.y + Tiles.x) / Count);
float2 Dx = ddx(Footprint);
float2 Dy = ddy(Footprint);
[branch] if (On <= 0 || any(F < 0) || any(F > 1)) return Glow;
float2 T = float2(F.x, (saturate(F.y) + Tiles.x) / Count);
float4 Face = FaceGlowMap.SampleGrad(FaceGlowMapSampler, T, Dx, Dy);
return lerp(Glow, Face.rgb, saturate(Face.a));"""

# Wet ichor/slime coat (fx-6): slow downward-scrolling wet rivulets in pre-skinned local space where wet.png
# (WetMask) is painted, so it moves cleanly with skeletal limbs and never breaks across UV seams. Returns
# (BendLocal.xyz, WetCover). Branch-skipped at zero GPU cost when WetStrength <= 0 or WetMask == 0.
WET_FLOW = """float W = saturate(Mask) * saturate(Strength);
[branch] if (W <= 0.001) return float4(0, 0, 0, 0);
float Flow = Time * max(FlowSpeed, 0.0) * 16.0;
float3 P = Position * float3(0.32, 0.32, 0.14);
float S1 = sin(P.x * 2.1 + P.y * 1.7 + sin(P.z * 0.9 + Flow * 0.25));
float S2 = sin(P.x * 3.7 - P.y * 2.9 + cos(P.z * 1.3 + Flow * 0.18));
float Streak = saturate(0.5 + 0.5 * S1 * S2);
float DropPhase = P.z * 1.8 + Flow * 0.35 + S1 * 1.4;
float DropWave = 0.5 + 0.5 * sin(DropPhase);
float Rivulet = saturate(Streak * (0.45 + 0.55 * pow(DropWave, 2.2)));
float dZ = cos(DropPhase) * 1.8 * Streak;
float dXY = cos(P.x * 2.1 + P.y * 1.7) * 1.4;
float3 Bend = float3(dXY, -dXY * 0.7, dZ) * (0.14 * W);
return float4(Bend, W * (0.55 + 0.45 * Rivulet));"""

# The markings' glow (fx.json marking_glow, here MarkingsGlow): the mark's own colour where it covers the skin,
# at a fixed on-screen brightness (the caller compensates exposure, as for EmissiveMap), so tattoos that read as
# paint by day stand out once it is dark. 0 (the default) keeps them paint.
MARKINGS_GLOW = """float A = saturate(Marks.a) * saturate(Strength) * saturate(Mask.r);
return Marks.rgb * (A * max(Glow, 0));"""

# Wind through the fur (fx.json fur_sway_cm, here FurSway): the weather's travelling gust fronts,
# the ones foliage, rain and the pavilion canvas follow, push the fur downwind, and a finer ruffle
# stirs it even in still air. The vertex weight (Fur) runs from 0 at a tuft's root to 1 at its tip, so
# the body holds still while the tufts stream. Everything else is a function of position alone: the
# fur cards' hard edges and UV seams split vertices that share a position, and anything per vertex
# (its normal) would push the copies apart and open cracks. The offset is bounded so a storm never
# inflates the body. Sway is in the mesh's own centimetres: a creature drawn at twice the size sways
# twice as far.
FUR_WIND = """float Mask = saturate(Fur) * Sway * length(Scale) * (1 - saturate(Reduced));
[branch] if (Mask <= 0) return float3(0, 0, 0);
float Strength = saturate(length(Wind.xy));
float2 Direction = Strength > .0001 ? Wind.xy / length(Wind.xy) : float2(1, 0);
float2 AcrossDirection = float2(-Direction.y, Direction.x);
float2 Absolute = Position.xy + WorldOrigin.xy;
float Along = dot(Absolute, Direction) + PhaseOffset.x;
float Across = dot(Absolute, AcrossDirection) + PhaseOffset.y;
float Gust = AcWindDrive(AcWindPhase(Along, Time) + .25 * sin(Across * .001));
float Phase = dot(Absolute, float2(.09, .07)) + Position.z * .08;
float Ruffle = sin(Phase - Time * (2.3 + 3 * Strength)) * sin(dot(Absolute, float2(-.05, .11)) - Time * 1.7);
float Lift = sin(Phase * 1.3 + 1.7 - Time * (1.9 + 2.5 * Strength));
float3 Offset = float3(Direction * Strength * (.45 + .9 * Gust), 0)
              + float3(AcrossDirection * Ruffle, .5 * Lift) * (.15 + .45 * Strength);
Offset *= min(1, 1.5 / max(length(Offset), .0001));
return Offset * Mask;"""

# Shared mail (#4485): linked rings drawn where a payload's mail.png (MailMask) is set, so armour concepts and models keep
# mail as a plain panel. T_MailRings (mail_rings_texture) is a repeating patch of modelled four-in-one mail, MailPatchCm across: R and
# G how far the wire leans right and down, B how much of it shows. A payload whose unwrap keeps one scale over its mail says so
# (mail.json: MailUvCm, the unwrap's size in cm) and has the rings laid along it; any other has them projected along the mesh's own
# (pre-skinned) axes. Either way they keep one size and move with the mesh, and the patch's mips are their own far average.
# Returns the world-space lean (xyz) and how much of the wire shows (w). The base colour (and its palette recolour) shows
# through; the rings only shade it.
MAIL_RINGS = """float2 Along = Uv * UvCm / max(Patch, 0.1);
float3 At = Position / max(Patch, 0.1);
float2 AlongX = ddx(Along), AlongY = ddy(Along);
float3 AtX = ddx(At), AtY = ddy(At);
[branch] if (Mask <= 0) return float4(0, 0, 0, 0);
[branch] if (UvCm > 0)
{
    float3 Ring = Rings.SampleGrad(RingsSampler, Along, AlongX, AlongY).xyz;
    Ring.xy = Ring.xy * 2 - 1;
    return float4((Parameters.TangentToWorld[0] * Ring.x + Parameters.TangentToWorld[1] * Ring.y) * Mask, Ring.z);
}
float3 W = pow(abs(Normal), 20);
W /= max(W.x + W.y + W.z, 1e-6);
float3 A = Rings.SampleGrad(RingsSampler, float2(At.y, -At.z), float2(AtX.y, -AtX.z), float2(AtY.y, -AtY.z)).xyz;
float3 B = Rings.SampleGrad(RingsSampler, float2(At.x, -At.z), float2(AtX.x, -AtX.z), float2(AtY.x, -AtY.z)).xyz;
float3 C = Rings.SampleGrad(RingsSampler, At.xy, AtX.xy, AtY.xy).xyz;
A.xy = A.xy * 2 - 1;
B.xy = B.xy * 2 - 1;
C.xy = C.xy * 2 - 1;
float3 Lean = W.x * float3(0, A.x, -A.y) + W.y * float3(B.x, 0, -B.y) + W.z * float3(C.x, C.y, 0);
return float4(TransformLocalVectorToWorld(Parameters, Lean) * Mask, dot(W, float3(A.z, B.z, C.z)));"""


def data_texture(name, rgba):
    """A 1x1 linear data texture of one RGBA value: a PBR master's default for a map the payload may lack."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    path = ROOT + '/' + name
    texture = unreal.load_asset(path)
    if texture is None:
        def chunk(kind, data):
            return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
        png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', 1, 1, 8, 6, 0, 0, 0)) +
               chunk(b'IDAT', zlib.compress(bytes((0,) + tuple(rgba)))) + chunk(b'IEND', b''))
        # Imported from the project's Saved/, so the asset records a project-relative source path, never a machine's.
        imports = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / 'GeneratedImport'
        imports.mkdir(parents=True, exist_ok=True)
        source = imports / (name + '.png')
        source.write_bytes(png)
        task = unreal.AssetImportTask()
        task.set_editor_property('filename', str(source))
        task.set_editor_property('destination_path', ROOT)
        task.set_editor_property('destination_name', name)
        task.set_editor_property('automated', True)
        task.set_editor_property('save', False)
        tools.import_asset_tasks([task])
        texture = unreal.load_asset(path)
    if texture is None:
        raise RuntimeError('Could not create data texture ' + name)
    texture.set_editor_property('srgb', False)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    return texture


def import_linear_map(name, png):
    """Import (or replace) a generated repeating linear map under ROOT from its PNG bytes, with mips."""
    imports = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / 'GeneratedImport'
    imports.mkdir(parents=True, exist_ok=True)
    source = imports / (name + '.png')
    source.write_bytes(png)
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', str(source))
    task.set_editor_property('destination_path', ROOT)
    task.set_editor_property('destination_name', name)
    # The plain texture factory: Interchange records this machine's absolute path in the asset.
    task.set_editor_property('factory', unreal.TextureFactory())
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    task.set_editor_property('save', False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + '/' + name)
    if not texture or not task.get_editor_property('imported_object_paths'):
        raise RuntimeError('Could not import ' + name)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('srgb', False)
    texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Could not save ' + name)
    return texture


def mail_rings_texture():
    """T_MailRings, the shared mail's patch of linked rings: the committed asset, or a new bake of the art-lab's
    source/assets/mail-rings/bake.py when MATTEKAR_MAIL_RINGS names its PNG."""
    bake = os.environ.get('MATTEKAR_MAIL_RINGS')
    if bake:
        return import_linear_map('T_MailRings', Path(bake).read_bytes())
    texture = unreal.load_asset(ROOT + '/T_MailRings')
    if texture is None:
        raise RuntimeError('T_MailRings is missing: set MATTEKAR_MAIL_RINGS to its baked PNG')
    return texture


def neutral_data_texture():
    """The constant data texture the PBR masters' normal/roughness/metallic samples default to."""
    return data_texture('T_CreaturePilotDataDefault', (128, 128, 255, 255))


def node(material, kind, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(material, kind, x, y)


def wire(source, output, target, input_name):
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, output, target, input_name):
        raise RuntimeError('Failed material connection: ' + input_name)


def scalar(material, name, value, x, y):
    parameter = node(material, unreal.MaterialExpressionScalarParameter, x, y)
    parameter.set_editor_property('parameter_name', name)
    parameter.set_editor_property('default_value', value)
    return parameter


def custom(material, description, code, output_type, inputs, x, y, includes=()):
    """A Custom node with `inputs` (name -> source expression, or (expression, output))."""
    expression = node(material, unreal.MaterialExpressionCustom, x, y)
    expression.set_editor_property('description', description)
    expression.set_editor_property('output_type', output_type)
    expression.set_editor_property('include_file_paths', list(includes))
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    expression.set_editor_property('inputs', pins)
    expression.set_editor_property('code', code)
    for name, source in inputs.items():
        source, output = source if isinstance(source, tuple) else (source, '')
        wire(source, output, expression, name)
    return expression


def collection(material, path, name, x, y):
    parameter = node(material, unreal.MaterialExpressionCollectionParameter, x, y)
    parameter.set_editor_property('collection', unreal.load_asset(path))
    parameter.set_editor_property('parameter_name', name)
    return parameter


def region_mask(material, coordinates):
    """The payload's region mask (RegionMask: R skin, G cloth, B metal, the rest leather; A how much a texel is
    tinted)."""
    mask = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, 1100)
    mask.set_editor_property('parameter_name', 'RegionMask')
    mask.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
    mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    wire(coordinates, '', mask, 'UVs')
    return mask


def region_tints(material, base, mask, base_output='RGB'):
    """The region mask weighs one tint per channel, over the share of the tint its alpha gives."""
    inputs = {'Base': (base, base_output), 'Mask': (mask, 'RGBA')}
    for pin, parameter in (('Skin', 'TintSkin'), ('Cloth', 'TintCloth'), ('Metal', 'TintMetal'), ('Leather', 'TintLeather')):
        tint = node(material, unreal.MaterialExpressionVectorParameter, -420, 1100 + len(inputs) * 80)
        tint.set_editor_property('parameter_name', parameter)
        tint.set_editor_property('default_value', unreal.LinearColor(1, 1, 1, 1))
        inputs[pin] = tint
    reach = node(material, unreal.MaterialExpressionVectorParameter, -420, 1060)
    reach.set_editor_property('parameter_name', 'TintRegions')
    reach.set_editor_property('default_value', unreal.LinearColor(0, 0, 0, 0))
    inputs['Regions'] = (reach, 'RGBA')
    eyes = node(material, unreal.MaterialExpressionVectorParameter, -420, 1500)
    eyes.set_editor_property('parameter_name', 'TintEyes')
    eyes.set_editor_property('default_value', unreal.LinearColor(1, 1, 1, 0))
    inputs['Eyes'] = (eyes, 'RGBA')
    return custom(material, 'RegionTints', REGION_TINTS, unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, -40, 1100)


def markings(material, tinted, base, mask, coordinates):
    """The live variant's markings (MARKINGS) over the tinted skin; off (MarkingsStrength 0) until a pilot paints.
    Returns the base colour and the markings' exposure-compensated glow (MARKINGS_GLOW, MarkingsGlow)."""
    marks = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, 2300)
    marks.set_editor_property('parameter_name', 'MarkingsMap')
    marks.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
    marks.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    wire(coordinates, '', marks, 'UVs')
    strength = scalar(material, 'MarkingsStrength', 0.0, -420, 2300)
    inputs = {'Tinted': tinted, 'Base': base, 'Mask': (mask, 'RGB'), 'Marks': (marks, 'RGBA'),
              'Strength': strength, 'DetailLuma': scalar(material, 'MarkingsDetailLuma', 0.5, -420, 2360)}
    colour = custom(material, 'CreatureMarkings', MARKINGS, unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 200, 1100)
    glow = custom(material, 'CreatureMarkingsGlow', MARKINGS_GLOW, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Marks': (marks, 'RGBA'), 'Mask': (mask, 'RGB'), 'Strength': strength,
                   'Glow': scalar(material, 'MarkingsGlow', 0.0, -420, 2420)}, 200, 1240)
    exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 200, 1320)
    compensated = node(material, unreal.MaterialExpressionMultiply, 400, 1260)
    wire(glow, '', compensated, 'A')
    wire(exposure, '', compensated, 'B')
    return colour, compensated


def face(material, colour, coordinates):
    """The live look's face tile (FACE) over the authored base colour; off (FaceOn 0) until a pilot picks one.
    Returns it and the face's inputs, which the glow (emissive) reads too."""
    rect = node(material, unreal.MaterialExpressionVectorParameter, -1100, 2600)
    rect.set_editor_property('parameter_name', 'FaceRect')
    rect.set_editor_property('default_value', unreal.LinearColor(0, 0, 0, 0))
    tiles = node(material, unreal.MaterialExpressionVectorParameter, -1100, 2680)
    tiles.set_editor_property('parameter_name', 'FaceTiles')
    tiles.set_editor_property('default_value', unreal.LinearColor(0, 1, 0, 0))
    faces = node(material, unreal.MaterialExpressionTextureObjectParameter, -900, 2600)
    faces.set_editor_property('parameter_name', 'FaceMap')
    faces.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
    faces.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    on = scalar(material, 'FaceOn', 0.0, -650, 2800)
    drawn = custom(material, 'CreatureFace', FACE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                   {'Base': colour, 'FaceMap': faces, 'Uv': coordinates, 'Rect': (rect, 'RGBA'),
                    'Tiles': (tiles, 'RGBA'), 'On': on}, -420, 2600)
    return drawn, {'Rect': (rect, 'RGBA'), 'Tiles': (tiles, 'RGBA'), 'On': on}


def texture_object(material, name, x, y):
    """A colour texture object parameter, black by default."""
    texture = node(material, unreal.MaterialExpressionTextureObjectParameter, x, y)
    texture.set_editor_property('parameter_name', name)
    texture.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
    texture.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    return texture


def emissive(material, base, face_inputs, pre_pos, base_output=''):
    """A Remastered item part standing in for a luminous retail surface glows in its own colour
    (AcItemReplacement sets GlowScale from the retail surface; 0 everywhere else). A creature's
    optional emissive.png (EmissiveMap: its glowing eyes) glows at a fixed on-screen brightness,
    compensated for exposure like the pavilion's lit paper, so it reads alike by day and night.
    Under a look's face tile the face's glow tile (FaceGlowMap, FACE_GLOW) stands in for it."""
    glow = scalar(material, 'GlowScale', 0.0, -220, 860)
    surface = node(material, unreal.MaterialExpressionMultiply, 40, 860)
    wire(base, base_output, surface, 'A')
    wire(glow, '', surface, 'B')
    coordinates = node(material, unreal.MaterialExpressionTextureCoordinate, -900, 940)
    live_cloth = node(material, unreal.MaterialExpressionVectorParameter, -900, 1480)
    live_cloth.set_editor_property('parameter_name', 'LiveClothColor')
    live_cloth.set_editor_property('default_value', unreal.LinearColor(0, 0, 0, 0))
    sample = custom(material, 'CreatureGlow', FACE_GLOW, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                    {'EmissiveMap': texture_object(material, 'EmissiveMap', -900, 1020),
                     'FaceGlowMap': texture_object(material, 'FaceGlowMap', -900, 1100), 'Uv': coordinates,
                     'Time': node(material, unreal.MaterialExpressionTime, -900, 1180),
                     'Where': node(material, unreal.MaterialExpressionObjectPositionWS, -900, 1240),
                     'Period': scalar(material, 'GlowPulsePeriod', 4.0, -900, 1300),
                     'Depth': scalar(material, 'GlowPulseDepth', 0.0, -900, 1360),
                     'Position': pre_pos,
                     'WaveSpeed': scalar(material, 'GlowWaveSpeed', 0.0, -900, 1420),
                     'MagmaFlow': scalar(material, 'MagmaFlow', 0.0, -900, 1450),
                     'TintClothOn': scalar(material, 'EmissiveTintCloth', 0.0, -900, 1540),
                     'LiveCloth': (live_cloth, 'RGBA'),
                     **face_inputs}, -650, 940)
    strength = scalar(material, 'EmissiveStrength', 1.0, -420, 1000)
    scaled = node(material, unreal.MaterialExpressionMultiply, -220, 940)
    wire(sample, '', scaled, 'A')
    wire(strength, '', scaled, 'B')
    exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, -220, 1020)
    compensated = node(material, unreal.MaterialExpressionMultiply, 40, 960)
    wire(scaled, '', compensated, 'A')
    wire(exposure, '', compensated, 'B')
    total = node(material, unreal.MaterialExpressionAdd, 240, 900)
    wire(surface, '', total, 'A')
    wire(compensated, '', total, 'B')
    return total


def occupant_ambient(material, colour, output=''):
    """The occupant glow the streamer writes into custom primitive data 1 (AcWorldStreamerEnvCells.cpp):
    ac.NightCharacterAmbient on an animated actor outdoors at night, ac.InteriorObjectAmbient on an object
    in a building. Albedo-shaped and already exposure-compensated, the runtime masters' InteriorCellAmbient
    term. A creature pilot copies it from the driver it draws in place of; a Remastered item part carries it
    on its own primitive. This is the readability floor its retail stand-in gets (#3204), not the room fill
    ADR 0041 keeps off authored world art."""
    ambient = scalar(material, 'InteriorCellAmbient', 0.0, -220, 1240)
    ambient.set_editor_property('use_custom_primitive_data', True)
    ambient.set_editor_property('primitive_data_index', 1)
    glow = node(material, unreal.MaterialExpressionMultiply, 40, 1240)
    wire(colour, output, glow, 'A')
    wire(ambient, '', glow, 'B')
    return glow


def metal_reflection(material, base, metallic, roughness, normal):
    """The varied surroundings a worn garment's metal reflects (AcMetalReflection.ush). WornReflect is 0, so off, on
    every payload but a worn garment (AcWornGarments.cpp sets it); custom primitive data 30 (AcPrimitiveDataSlots::WornReflection) is 0
    unless ac.WornReflection is on. The glow terms keep the unscaled base colour."""
    shape = scalar(material, 'WornReflection', 0.0, 560, 2740)
    shape.set_editor_property('use_custom_primitive_data', True)
    shape.set_editor_property('primitive_data_index', 30)
    return custom(material, 'MetalReflection',
                  'return AcMetalReflection(Base, Metallic, Rough, Facing, CamVec, Reflect, Shape);',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                  {'Base': base, 'Metallic': metallic, 'Rough': roughness, 'Facing': normal,
                   'CamVec': node(material, unreal.MaterialExpressionCameraVectorWS, 560, 2620),
                   'Reflect': scalar(material, 'WornReflect', 0.0, 560, 2680),
                   'Shape': shape},
                  800, 2300, includes=(METAL_REFLECTION_INCLUDE,))


def object_scale(material, x, y):
    """The primitive's local X axis in world space; its length is the drawn scale (uniform for a pilot)."""
    axis = node(material, unreal.MaterialExpressionConstant3Vector, x - 200, y)
    axis.set_editor_property('constant', unreal.LinearColor(1, 0, 0, 1))
    to_world = node(material, unreal.MaterialExpressionTransform, x, y)
    to_world.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    to_world.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    wire(axis, '', to_world, '')
    return to_world


def fur_wind(material):
    """The mesh's per-vertex sway weight rides the vertex colour's red channel (0 at a tuft's root, 1
    at its tip); a mesh without one draws white, so fx.json may only sway a mesh that has it."""
    weights = node(material, unreal.MaterialExpressionVertexColor, -650, 1500)
    inputs = {'Fur': (weights, 'R'), 'Sway': scalar(material, 'FurSway', 0.0, -420, 1500),
              'Wind': collection(material, WEATHER_MPC, 'BiomeWind', -420, 1560),
              'Reduced': collection(material, WEATHER_MPC, 'BiomeReducedMotion', -420, 1620),
              'PhaseOffset': collection(material, WEATHER_MPC, 'WindPhaseOffset', -420, 1680),
              'WorldOrigin': collection(material, WORLD_MPC, 'WorldOriginCm', -420, 1740),
              'Position': node(material, unreal.MaterialExpressionWorldPosition, -420, 1800),
              'Time': node(material, unreal.MaterialExpressionTime, -420, 1860),
              'Scale': object_scale(material, -420, 1980)}
    return custom(material, 'CreatureFurWind', FUR_WIND, unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, -40, 1500,
                  includes=('/Plugin/AcBridge/Private/AcWindField.ush',))


MAGMA_HEAVE = """[branch] if (MagmaFlow <= 0.001) return float3(0.0, 0.0, 0.0);
float4 Em = EmissiveMap.SampleLevel(EmissiveMapSampler, Uv, 0);
float FlowMask = saturate((1.0 - Em.a) * 1.8);
float Lava = max(Em.r, max(Em.g, Em.b)) * FlowMask;
if (Lava <= 0.04) return float3(0.0, 0.0, 0.0);
float T = Time * MagmaFlow;
float3 P = PrePos * 0.14;
float B1 = sin(P.z * 2.1 + T * 1.55 + sin(P.x * 2.4 - P.y * 2.0));
float B2 = cos(P.x * 3.0 - P.z * 2.5 - T * 2.10 + cos(P.y * 2.7));
float Heave = pow(saturate(0.54 + 0.32 * B1 + 0.22 * B2), 1.45);
float ScaleLen = max(length(ScaleAxis), 0.05);
float Amount = smoothstep(0.08, 0.72, Lava) * (0.75 + 3.45 * Heave) * ScaleLen;
return normalize(NormalWS) * Amount;"""


def magma_heave(material, coordinates):
    """Pressurized outward volcanic swell strictly over molten lava fissures/blisters (EmissiveMap) when MagmaFlow > 0."""
    inputs = {
        'EmissiveMap': texture_object(material, 'EmissiveMap', -420, 2140),
        'Uv': coordinates,
        'PrePos': node(material, unreal.MaterialExpressionPreSkinnedPosition, -420, 2220),
        'NormalWS': node(material, unreal.MaterialExpressionVertexNormalWS, -420, 2280),
        'ScaleAxis': object_scale(material, -420, 2340),
        'MagmaFlow': scalar(material, 'MagmaFlow', 0.0, -420, 2400),
        'Time': node(material, unreal.MaterialExpressionTime, -420, 2460),
    }
    return custom(material, 'MagmaHeave', MAGMA_HEAVE, unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 180, 2220)


def data_parameter(material, name, x, y):
    """A texture object parameter the recolour reads texel by texel (Load), defaulting to a black data texture."""
    parameter = node(material, unreal.MaterialExpressionTextureObjectParameter, x, y)
    parameter.set_editor_property('parameter_name', name)
    parameter.set_editor_property('texture', data_texture('T_CreaturePilotMailDefault', (0, 0, 0, 255)))
    parameter.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    return parameter


def recolour(material, base, coordinates, source):
    """The loot recolour of a Remastered item, worn piece or garment (#4408, Shaders/Private/AcItemRecolor.ush): the
    alias hue shift and the palette tint over the authored base colour, each off until AcItemRecolor turns it on, so
    a creature pays two uniform branches. source is the swapped UV every map samples at."""
    inputs = {'Base': (base, 'RGB'), 'Uv': coordinates, 'SourceUv': source,
              'Hue': data_parameter(material, 'RecolorHue', -1100, -420),
              'HueTable': data_parameter(material, 'RecolorHueTable', -1100, -340),
              'HueOn': scalar(material, 'RecolorHueOn', 0.0, -1100, -260),
              'Regions': data_parameter(material, 'RecolorRegions', -1100, -180),
              'Palette': data_parameter(material, 'RecolorPalette', -1100, -100),
              'PaletteOn': scalar(material, 'RecolorPaletteOn', 0.0, -1100, -20),
              'IndexScale': scalar(material, 'RecolorIndexScale', 255.0, -1100, 60)}
    return custom(material, 'ItemRecolor',
                  'return AcItemRecolor(Base, Uv, SourceUv, Hue, HueTable, HueOn, Regions, Palette, PaletteOn, '
                  'IndexScale);', unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, -420, -200,
                  includes=(RECOLOUR_INCLUDE,))


def authored_pbr_graph(material, neutral):
    """The authored payload's map samples (BaseColor, NormalMap, RoughnessMap, MetallicMap, AoMap, keyed by parameter
    name, and its Occlusion value), its recoloured base colour (recolour(): use it, not the BaseColor sample) and its
    world-space normal, turned to the side the camera sees: the shared front of the PBR masters. Returns (samples,
    facing, coordinates, colour)."""
    coordinates = node(material, unreal.MaterialExpressionTextureCoordinate, -1300, 0)
    coordinates.set_editor_property('coordinate_index', 0)
    # A surface swap (#3254) samples every map at another pixel's UV; the mip follows the drawn UV's own footprint,
    # so the seams between swapped islands do not drop to a coarse mip.
    source = custom(material, 'ItemRecolorUv', 'return AcItemRecolorUv(Uv, Swap, On);',
                    unreal.CustomMaterialOutputType.CMOT_FLOAT2,
                    {'Uv': coordinates, 'Swap': data_parameter(material, 'RecolorSwap', -1100, 160),
                     'On': scalar(material, 'RecolorSwapOn', 0.0, -1100, 240)}, -900, 0, includes=(RECOLOUR_INCLUDE,))
    ddx = node(material, unreal.MaterialExpressionDDX, -900, 120)
    wire(coordinates, '', ddx, '')
    ddy = node(material, unreal.MaterialExpressionDDY, -900, 180)
    wire(coordinates, '', ddy, '')
    samples = {}
    for index, parameter in enumerate(('BaseColor', 'NormalMap', 'RoughnessMap', 'MetallicMap')):
        sample = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, index * 220)
        sample.set_editor_property('parameter_name', parameter)
        sample.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture') if index == 0 else neutral)
        sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if index == 0 else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        sample.set_editor_property('mip_value_mode', unreal.TextureMipValueMode.TMVM_DERIVATIVE)
        wire(source, '', sample, 'UVs')
        wire(ddx, '', sample, 'DDX(UVs)')
        wire(ddy, '', sample, 'DDY(UVs)')
        samples[parameter] = sample
    occlusion_sample(material, samples, source, ddx, ddy)
    # The export reflects X and flips UV V. Its bitangent is consequently the
    # negative reflected Blender bitangent: invert tangent-normal Y once here.
    scale = node(material, unreal.MaterialExpressionConstant3Vector, -420, 390)
    scale.set_editor_property('constant', unreal.LinearColor(2, -2, 2, 1))
    bias = node(material, unreal.MaterialExpressionConstant3Vector, -220, 390)
    bias.set_editor_property('constant', unreal.LinearColor(-1, 1, -1, 1))
    multiply = node(material, unreal.MaterialExpressionMultiply, -420, 220)
    add = node(material, unreal.MaterialExpressionAdd, -220, 220)
    normal = node(material, unreal.MaterialExpressionNormalize, -40, 220)
    wire(samples['NormalMap'], 'RGB', multiply, 'A')
    wire(scale, '', multiply, 'B')
    wire(multiply, '', add, 'A')
    wire(bias, '', add, 'B')
    wire(add, '', normal, 'VectorInput')
    # Match the established world-space facing correction for the live skinned
    # tangent basis (see build_runtime_content_base.py), now with the detail map.
    to_world = node(material, unreal.MaterialExpressionTransform, 160, 220)
    to_world.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    to_world.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    wire(normal, '', to_world, '')
    facing = surface_weather_graph.visible_side_normal(material, to_world, 360, 220)
    colour = recolour(material, samples['BaseColor'], coordinates, source)
    return samples, facing, coordinates, colour


def occlusion_sample(material, samples, source, ddx, ddy):
    """The payload's baked occlusion (AoMap, ao.png at half the roughness map's size, #8962), white where a payload has
    none: adds the AoMap sample and its Occlusion value to samples."""
    ao = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, 880)
    ao.set_editor_property('parameter_name', 'AoMap')
    ao.set_editor_property('texture', data_texture('T_CreaturePilotAoDefault', (255, 255, 255, 255)))
    ao.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    ao.set_editor_property('mip_value_mode', unreal.TextureMipValueMode.TMVM_DERIVATIVE)
    wire(source, '', ao, 'UVs')
    wire(ddx, '', ao, 'DDX(UVs)')
    wire(ddy, '', ao, 'DDY(UVs)')
    samples['AoMap'] = ao
    samples['Occlusion'] = (ao, 'R')


def ambient_occlusion(material, occlusion):
    """The payload's baked occlusion (occlusion_sample()'s Occlusion) raised to AoStrength. The #8962 pilot (tusker-plate,
    broad-sword, night) read the baked map as faint at 1; 2 makes the plate rims and the crossguard joint read."""
    return custom(material, 'AmbientOcclusion', 'return pow(max(Occlusion, 0.001), max(Strength, 0));',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                  {'Occlusion': occlusion, 'Strength': scalar(material, 'AoStrength', 2.0, -220, 1160)}, -40, 1120)


def interpolated(material, kind, x, y):
    """A vertex-shader-only value (the pre-skinned position or normal) carried to the pixel shader."""
    source = node(material, kind, x - 200, y)
    carried = node(material, unreal.MaterialExpressionVertexInterpolator, x, y)
    wire(source, '', carried, '')
    return carried


def mail(material, samples, facing, colour, pre_pos, pre_nrm):
    """The shared mail (MAIL_RINGS) over the authored surface (colour: the recoloured base colour): returns (base
    colour, normal, roughness, metallic) expressions, each the authored one where MailMask is black."""
    coordinates = node(material, unreal.MaterialExpressionTextureCoordinate, -900, 1900)
    mask = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, 1900)
    mask.set_editor_property('parameter_name', 'MailMask')
    # No mail unless the payload has a mask: a black linear default (mail.png loads linear, bakes to BC4).
    mask.set_editor_property('texture', data_texture('T_CreaturePilotMailDefault', (0, 0, 0, 255)))
    mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(coordinates, '', mask, 'UVs')
    patch = node(material, unreal.MaterialExpressionTextureObject, -420, 1760)
    patch.set_editor_property('texture', mail_rings_texture())
    patch.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    rings = custom(material, 'MailRings', MAIL_RINGS, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        'Mask': (mask, 'R'),
        'Uv': coordinates,
        'Position': pre_pos,
        'Normal': pre_nrm,
        'Rings': patch,
        'Patch': scalar(material, 'MailPatchCm', 11.7, -420, 2120),
        'UvCm': scalar(material, 'MailUvCm', 0.0, -420, 2180)}, -40, 1960)
    bend = node(material, unreal.MaterialExpressionComponentMask, 160, 1960)
    for channel, keep in zip('rgba', (True, True, True, False)):
        bend.set_editor_property(channel, keep)
    wire(rings, '', bend, '')
    inputs = {'Base': colour, 'Facing': facing, 'Bend': bend, 'Rings': rings,
              'Mask': (mask, 'R'), 'Rough': (samples['RoughnessMap'], 'R'), 'Metal': (samples['MetallicMap'], 'R'),
              'Strength': scalar(material, 'MailBend', 1.0, 340, 2120),
              'RingRough': scalar(material, 'MailRoughness', 0.34, 340, 2180),
              'Gap': scalar(material, 'MailGapShade', 0.03, 340, 2240)}
    # One Custom node per output keeps the blend in one place: each returns its own channel of the mail.
    blend = """float M = saturate(Mask);
float C = saturate(Rings.w);
%s"""
    base = custom(material, 'MailBase', blend % 'return Base * lerp(1, lerp(Gap, 1, C), M);',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 1900)
    normal = custom(material, 'MailNormal', blend % 'return normalize(Facing * max(sqrt(saturate(1 - dot(Bend, Bend))), 0.2) + Bend * Strength);',
                    unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 1980)
    roughness = custom(material, 'MailRoughness', blend % 'return lerp(Rough, lerp(0.8, RingRough, C), M);',
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2060)
    metallic = custom(material, 'MailMetallic', blend % 'return lerp(Metal, 0.9 * C, M);',
                      unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2140)
    return base, normal, roughness, metallic


def predator_surface(material, base, normal, roughness, coordinates, pre_pos):
    """fx-6 biological surface response: opt-in dielectric specular + glossy chitin grazing Fresnel
    (SurfaceSpecular) and glistening wet ichor coat with downward scrolling rivulets (WetMask + WetStrength).
    All parameters default to 0, leaving existing creatures untouched (specular stays 0)."""
    wet_mask = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -420, 2320)
    wet_mask.set_editor_property('parameter_name', 'WetMask')
    wet_mask.set_editor_property('texture', data_texture('T_CreaturePilotMailDefault', (0, 0, 0, 255)))
    wet_mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(coordinates, '', wet_mask, 'UVs')
    wet_strength = scalar(material, 'WetStrength', 0.0, -420, 2420)
    wet_flow_speed = scalar(material, 'WetFlowSpeed', 0.0, -420, 2480)
    wet_darkening = scalar(material, 'WetDarkening', 0.0, -420, 2540)
    surface_spec = scalar(material, 'SurfaceSpecular', 0.0, -420, 2600)
    flow = custom(material, 'WetFlow', WET_FLOW, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        'Mask': (wet_mask, 'R'),
        'Strength': wet_strength,
        'FlowSpeed': wet_flow_speed,
        'Position': pre_pos,
        'Time': node(material, unreal.MaterialExpressionTime, -420, 2660)}, -40, 2380)
    bend_local = node(material, unreal.MaterialExpressionComponentMask, 160, 2380)
    for channel, keep in zip('rgba', (True, True, True, False)):
        bend_local.set_editor_property(channel, keep)
    wire(flow, '', bend_local, '')
    bend_world = node(material, unreal.MaterialExpressionTransform, 340, 2380)
    bend_world.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    bend_world.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    wire(bend_local, '', bend_world, '')
    cam_vec = node(material, unreal.MaterialExpressionCameraVectorWS, 340, 2480)
    inputs = {'Base': base, 'Facing': normal, 'Bend': bend_world, 'Flow': flow,
              'Mask': (wet_mask, 'R'), 'Strength': wet_strength, 'Darkening': wet_darkening,
              'Rough': roughness, 'SurfaceSpec': surface_spec, 'CamVec': cam_vec}
    out_base = custom(
        material, 'WetBase',
        'float C = saturate(Flow.w);'
        'float3 Dark = Base * (1.0 - saturate(Darkening) * C);'
        'float Gloss = pow(saturate(1.0 - Rough), 2.2);'
        'float Rim = pow(1.0 - saturate(dot(normalize(Facing), normalize(CamVec))), 3.8) * saturate(SurfaceSpec) * Gloss;'
        'return Dark + (Dark * 0.55 + float3(0.06, 0.04, 0.04)) * (Rim * 0.45);',
        unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 2300)
    out_normal = custom(
        material, 'WetNormal',
        'return normalize(Facing + Bend);',
        unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 2380)
    out_rough = custom(
        material, 'WetRoughness',
        'float W = saturate(Mask) * saturate(Strength);'
        'float C = saturate(Flow.w);'
        'return lerp(Rough, lerp(0.09, 0.03, C), W);',
        unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2460)
    out_spec = custom(
        material, 'SurfaceSpecularOut',
        'float C = saturate(Flow.w);'
        'float BaseSpec = saturate(SurfaceSpec) * lerp(1.0, 0.22, saturate(Rough));'
        'return saturate(lerp(BaseSpec, 0.90, C));',
        unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2540)
    return out_base, out_normal, out_rough, out_spec


def build_saliva():
    """M_CreatureSaliva: the drool a creature's fx.json hangs from its mouth (AcCreaturePilotDrool), drawn
    as instanced ellipsoids. Clear and glossy: see-through face-on, denser and catching the light at
    its edges, the way a wet thread reads."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureSaliva')
    if material is None:
        material = tools.create_asset('M_CreatureSaliva', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'used_with_instanced_static_meshes', True)
        colour = node(material, unreal.MaterialExpressionConstant3Vector, -400, 0)
        colour.set_editor_property('constant', unreal.LinearColor(0.72, 0.74, 0.66, 1))
        fresnel = node(material, unreal.MaterialExpressionFresnel, -600, 200)
        fresnel.set_editor_property('exponent', 2.5)
        opacity = node(material, unreal.MaterialExpressionLinearInterpolate, -300, 200)
        for value, pin in ((0.35, 'A'), (0.9, 'B')):
            constant = node(material, unreal.MaterialExpressionConstant, -500, 160 if pin == 'A' else 260)
            constant.set_editor_property('r', value)
            wire(constant, '', opacity, pin)
        wire(fresnel, '', opacity, 'Alpha')
        roughness = node(material, unreal.MaterialExpressionConstant, -300, 360)
        roughness.set_editor_property('r', 0.08)
        specular = node(material, unreal.MaterialExpressionConstant, -300, 440)
        specular.set_editor_property('r', 0.9)
        for source, prop in ((colour, unreal.MaterialProperty.MP_BASE_COLOR), (opacity, unreal.MaterialProperty.MP_OPACITY),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS), (specular, unreal.MaterialProperty.MP_SPECULAR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed saliva connection')
    if graph.errors:
        raise RuntimeError('Saliva material compile failed: ' + str(graph.errors))
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_SALIVA_READY ' + material.get_path_name())


def build_acid_drool():
    """M_CreatureAcidDrool: corrosive bile-green Olthoi acid for fx-6 drool_style='acid' (AcCreaturePilotDrool),
    matching weapon-acid's M_AcWeaponAcidDrop look: murky dark-green core, bright sickly yellow-green wet rim,
    crisp wet specular highlight, and a restrained exposure-compensated rim glow so it reads in dark hives too."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureAcidDrool')
    if material is None:
        material = tools.create_asset('M_CreatureAcidDrool', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'used_with_instanced_static_meshes', True)
        fresnel = node(material, unreal.MaterialExpressionFresnel, -620, 120)
        fresnel.set_editor_property('exponent', 2.0)
        core = node(material, unreal.MaterialExpressionConstant3Vector, -620, -80)
        core.set_editor_property('constant', unreal.LinearColor(0.08, 0.24, 0.02, 1))
        rim = node(material, unreal.MaterialExpressionConstant3Vector, -620, 20)
        rim.set_editor_property('constant', unreal.LinearColor(0.58, 0.92, 0.10, 1))
        colour = node(material, unreal.MaterialExpressionLinearInterpolate, -320, -20)
        wire(core, '', colour, 'A')
        wire(rim, '', colour, 'B')
        wire(fresnel, '', colour, 'Alpha')
        opacity = node(material, unreal.MaterialExpressionLinearInterpolate, -320, 180)
        for value, pin in ((0.72, 'A'), (0.98, 'B')):
            constant = node(material, unreal.MaterialExpressionConstant, -520, 150 if pin == 'A' else 230)
            constant.set_editor_property('r', value)
            wire(constant, '', opacity, pin)
        wire(fresnel, '', opacity, 'Alpha')
        roughness = node(material, unreal.MaterialExpressionConstant, -320, 320)
        roughness.set_editor_property('r', 0.05)
        specular = node(material, unreal.MaterialExpressionConstant, -320, 400)
        specular.set_editor_property('r', 0.95)
        # Subtle exposure-compensated rim glow matching M_AcWeaponAcidDrop so acid reads in dark Olthoi hives.
        glow_scale = node(material, unreal.MaterialExpressionConstant, -520, 480)
        glow_scale.set_editor_property('r', 0.55)
        glow_rgb = node(material, unreal.MaterialExpressionMultiply, -320, 480)
        wire(colour, '', glow_rgb, 'A')
        wire(glow_scale, '', glow_rgb, 'B')
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, -320, 560)
        emissive_out = node(material, unreal.MaterialExpressionMultiply, -120, 500)
        wire(glow_rgb, '', emissive_out, 'A')
        wire(exposure, '', emissive_out, 'B')
        for source, prop in ((colour, unreal.MaterialProperty.MP_BASE_COLOR),
                             (opacity, unreal.MaterialProperty.MP_OPACITY),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR),
                             (emissive_out, unreal.MaterialProperty.MP_EMISSIVE_COLOR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed acid drool connection')
    if graph.errors:
        raise RuntimeError('Acid drool material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureAcidDrool')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_ACID_DROOL_READY ' + material.get_path_name())


def build_blood_drool():
    """M_CreatureBloodDrool: thick glossy arterial blood for fx-6 drool_style='blood' and per-point
    style='blood' (AcCreaturePilotDrool): deep venous-crimson core, wet translucent ruby Fresnel rim,
    and razor-sharp wet specular catchlights without emissive glow so it stays grounded at night."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureBloodDrool')
    if material is None:
        material = tools.create_asset('M_CreatureBloodDrool', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'used_with_instanced_static_meshes', True)
        fresnel = node(material, unreal.MaterialExpressionFresnel, -620, 120)
        fresnel.set_editor_property('exponent', 2.2)
        core = node(material, unreal.MaterialExpressionConstant3Vector, -620, -80)
        core.set_editor_property('constant', unreal.LinearColor(0.055, 0.003, 0.003, 1))
        rim = node(material, unreal.MaterialExpressionConstant3Vector, -620, 20)
        rim.set_editor_property('constant', unreal.LinearColor(0.36, 0.012, 0.010, 1))
        colour = node(material, unreal.MaterialExpressionLinearInterpolate, -320, -20)
        wire(core, '', colour, 'A')
        wire(rim, '', colour, 'B')
        wire(fresnel, '', colour, 'Alpha')
        opacity = node(material, unreal.MaterialExpressionLinearInterpolate, -320, 180)
        for value, pin in ((0.84, 'A'), (0.99, 'B')):
            constant = node(material, unreal.MaterialExpressionConstant, -520, 150 if pin == 'A' else 230)
            constant.set_editor_property('r', value)
            wire(constant, '', opacity, pin)
        wire(fresnel, '', opacity, 'Alpha')
        roughness = node(material, unreal.MaterialExpressionConstant, -320, 320)
        roughness.set_editor_property('r', 0.04)
        specular = node(material, unreal.MaterialExpressionConstant, -320, 400)
        specular.set_editor_property('r', 0.96)
        for source, prop in ((colour, unreal.MaterialProperty.MP_BASE_COLOR),
                             (opacity, unreal.MaterialProperty.MP_OPACITY),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed blood drool connection')
    if graph.errors:
        raise RuntimeError('Blood drool material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureBloodDrool')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_BLOOD_DROOL_READY ' + material.get_path_name())


def build_magma_bridge():
    """M_CreatureMagmaBridge: viscous, continuously flowing molten-magma joint bridges for fx-7 bindings.style='magma'
    (AcCreaturePilotBindings procedural mesh). Seamless cylindrical magma currents scroll along UV.y from upper/core
    boulders into lower/limb boulders, with dark charred volcanic basalt slag ribbons clinging near the rock collars
    and tearing open into incandescent orange-gold molten cores through the stretched necks."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureMagmaBridge')
    if material is None:
        material = tools.create_asset('M_CreatureMagmaBridge', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    surface_code = r'''
float NeckHeat = saturate(VCol.r);
float Seed = VCol.g;
float StretchHeat = saturate(VCol.b);
float Thick = saturate(VAlpha);
float Angle = Uv.x * 6.2831853;
float2 Ring = float2(cos(Angle), sin(Angle));
// Strictly constant per-strand speed: never multiply Time by a frame-varying parameter like StretchHeat,
// or stretching a limb jumps the phase by Time * dStretch and rapidly scrolls the texture.
float FlowSpeed = 1.45 + (1.0 - Thick) * 0.25;
float FlowV = Uv.y * 3.0 - Time * FlowSpeed + Seed * 19.3;
// Seamless cylindrical domain-warped lava convection along the strand.
float W1 = sin(Ring.x * 2.4 + FlowV * 1.45 + sin(Ring.y * 2.1 - FlowV * 0.90));
float W2 = cos(Ring.y * 2.9 - FlowV * 2.05 + cos(Ring.x * 2.3 + FlowV * 1.20));
float W3 = sin((Ring.x - Ring.y) * 3.6 + FlowV * 3.25 + Time * 0.95);
float Field = saturate(0.50 + 0.30 * W1 + 0.24 * W2 + 0.16 * W3);
// Charred volcanic basalt slag ribbons ride the outer surface and tear open into fiery molten lava
// where the bridge necks down or stretches during limb swings.
float CrustBias = lerp(0.20, 0.48, Thick) * lerp(1.16, 0.64, NeckHeat) * (1.0 - 0.32 * StretchHeat);
float Molten = smoothstep(CrustBias, CrustBias + 0.34, Field);
float HotCore = smoothstep(0.62, 0.94, Field + 0.12 * NeckHeat + 0.12 * StretchHeat);
float Rim = pow(1.0 - saturate(dot(normalize(NormalWS), normalize(CamVec))), 1.75);
// Match M_CreaturePilotPbr linear-space volcanic blackbody exactly (rich crimson -> lava orange -> hot gold,
// never pale bleached cream).
float3 Crust = float3(0.018, 0.006, 0.005);
float3 DeepRed = float3(0.24, 0.004, 0.0005);
float3 Orange = float3(0.95, 0.088, 0.0018);
float3 Gold = float3(1.00, 0.31, 0.010);
float3 Lava = lerp(DeepRed, Orange, smoothstep(0.06, 0.58, Molten));
Lava = lerp(Lava, Gold, HotCore * 0.78);
float3 Col = lerp(Crust, Lava, Molten * (1.0 - Rim * 0.32));
float Glow = Molten * lerp(0.65, 1.45, HotCore) * (0.82 + 0.24 * NeckHeat + 0.20 * StretchHeat) * (1.0 - Rim * 0.28);
return float4(Col, Glow);
'''
    wpo_code = r'''
float Neck = saturate(VCol.r);
float Seed = VCol.g;
float Angle = Uv.x * 6.2831853;
float2 Ring = float2(cos(Angle), sin(Angle));
float FlowV = Uv.y * 3.4 - Time * 2.25 + Seed * 19.3;
float Ripple = sin(FlowV * 2.1 + Ring.x * 2.4) * 0.6 + cos(FlowV * 3.3 - Ring.y * 2.6) * 0.4;
return normalize(NormalWS) * (Ripple * 0.85 * Neck);
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_OPAQUE)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -760, -180)
        vcol = node(material, unreal.MaterialExpressionVertexColor, -760, -80)
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -760, 40)
        cam_vec = node(material, unreal.MaterialExpressionCameraVectorWS, -760, 140)
        time_node = node(material, unreal.MaterialExpressionTime, -760, 240)
        glow_param = scalar(material, 'BridgeGlow', 1.35, -200, 320)
        surf = custom(
            material, 'MagmaBridgeSurface', surface_code, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
            {'Uv': uv, 'VCol': vcol, 'VAlpha': (vcol, 'A'), 'NormalWS': normal_ws,
             'CamVec': cam_vec, 'Time': time_node},
            -440, 0)
        wpo = custom(
            material, 'MagmaBridgeWpo', wpo_code, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
            {'Uv': uv, 'VCol': vcol, 'NormalWS': normal_ws, 'Time': time_node},
            -440, 380)
        rgb = node(material, unreal.MaterialExpressionComponentMask, -200, -60)
        for ch, keep in zip('rgba', (True, True, True, False)):
            rgb.set_editor_property(ch, keep)
        wire(surf, '', rgb, '')
        heat = node(material, unreal.MaterialExpressionComponentMask, -200, 80)
        for ch, keep in zip('rgba', (False, False, False, True)):
            heat.set_editor_property(ch, keep)
        wire(surf, '', heat, '')
        base_scale = node(material, unreal.MaterialExpressionConstant, -200, -160)
        base_scale.set_editor_property('r', 0.36)
        base_col = node(material, unreal.MaterialExpressionMultiply, 20, -100)
        wire(rgb, '', base_col, 'A')
        wire(base_scale, '', base_col, 'B')
        # Wet glassy specular on exposed liquid lava, matte volcanic basalt on cooled slag ribbons.
        heat_sat = node(material, unreal.MaterialExpressionSaturate, -20, 40)
        wire(heat, '', heat_sat, '')
        rough_slag = node(material, unreal.MaterialExpressionConstant, -20, -10)
        rough_slag.set_editor_property('r', 0.82)
        rough_lava = node(material, unreal.MaterialExpressionConstant, -20, 110)
        rough_lava.set_editor_property('r', 0.16)
        roughness = node(material, unreal.MaterialExpressionLinearInterpolate, 160, 20)
        wire(rough_slag, '', roughness, 'A')
        wire(rough_lava, '', roughness, 'B')
        wire(heat_sat, '', roughness, 'Alpha')
        specular = node(material, unreal.MaterialExpressionConstant, 160, 120)
        specular.set_editor_property('r', 0.88)
        glow_scaled = node(material, unreal.MaterialExpressionMultiply, 20, 200)
        wire(heat, '', glow_scaled, 'A')
        wire(glow_param, '', glow_scaled, 'B')
        glow_rgb = node(material, unreal.MaterialExpressionMultiply, 160, 220)
        wire(rgb, '', glow_rgb, 'A')
        wire(glow_scaled, '', glow_rgb, 'B')
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 160, 320)
        emissive_out = node(material, unreal.MaterialExpressionMultiply, 320, 240)
        wire(glow_rgb, '', emissive_out, 'A')
        wire(exposure, '', emissive_out, 'B')
        for source, prop in ((base_col, unreal.MaterialProperty.MP_BASE_COLOR),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR),
                             (emissive_out, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                             (wpo, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed magma bridge connection')
    if graph.errors:
        raise RuntimeError('Magma bridge material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureMagmaBridge')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_MAGMA_BRIDGE_READY ' + material.get_path_name())


def build_magma_spatter():
    """M_CreatureMagmaSpatter: flung molten magma globs & cooling ground splatter puddles for fx-7 bindings.style='magma'
    (AcCreaturePilotBindings ISM). Organic lumpy 3D WPO turns airborne spheres into heavy irregular lava gobs and
    grounded spheres into irregular volcanic splatter puddles that cool smoothly from incandescent orange-gold to
    crusted dark basalt via PerInstanceCustomData (0=Heat, 1=Seed, 2=Grounded, 3=Age)."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureMagmaSpatter')
    if material is None:
        material = tools.create_asset('M_CreatureMagmaSpatter', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    wpo_code = r'''
float3 Offset = WorldPos - ObjectPos;
float Rad = length(Offset);
float3 Dir = normalize(NormalWS);
float S = Seed * 37.0;
// Irregular splat lobes on grounded puddles; heavy churning lumps while airborne.
float3 P = Dir * 2.8 + float3(S, S * 0.71, S * 1.33);
float L1 = sin(P.x * 2.3 + cos(P.z * 1.9 + P.y * 2.1));
float L2 = cos(P.y * 3.1 - sin(P.x * 2.5 - P.z * 2.2));
float Lump = L1 * 0.62 + L2 * 0.38;
float3 Disp = Dir * (Rad * lerp(0.26, 0.32, Grounded) * Lump);
Disp.z *= lerp(1.0, 0.28, Grounded);
return Disp;
'''
    surf_code = r'''
float S = Seed * 41.0;
float3 P = WorldPos * 0.30 + float3(S, S * 0.63, Time * 0.45);
float W1 = sin(P.x * 2.1 + sin(P.z * 1.8 + P.y * 1.6));
float W2 = cos(P.y * 2.7 - sin(P.z * 2.4 - P.x * 1.9));
float W3 = sin((P.x - P.y) * 3.5 + P.z * 3.0);
float Field = saturate(0.50 + 0.28 * W1 + 0.22 * W2 + 0.14 * W3);
// As Heat cools from 1 -> 0 on the ground, charred volcanic basalt crust overtakes the molten cracks.
float Cool = saturate(Heat);
float CrustCut = lerp(0.92, 0.22, Cool);
float Molten = smoothstep(CrustCut, CrustCut + 0.32, Field) * smoothstep(0.02, 0.25, Cool);
float HotCore = smoothstep(0.58, 0.92, Field) * Cool;
float Rim = pow(1.0 - saturate(dot(normalize(NormalWS), normalize(CamVec))), 1.75);
float3 Crust = float3(0.018, 0.007, 0.006);
float3 DeepRed = float3(0.24, 0.004, 0.0005);
float3 Orange = float3(0.95, 0.088, 0.0018);
float3 Gold = float3(1.00, 0.31, 0.010);
float3 Lava = lerp(DeepRed, Orange, smoothstep(0.06, 0.58, Molten));
Lava = lerp(Lava, Gold, HotCore * 0.80);
float3 Col = lerp(Crust, Lava, Molten * (1.0 - Rim * 0.26));
float Glow = Molten * lerp(0.55, 1.55, HotCore) * Cool * (1.0 - Rim * 0.22);
return float4(Col, Glow);
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_OPAQUE)
        quiet(material, 'used_with_instanced_static_meshes', True)
        world_pos = node(material, unreal.MaterialExpressionWorldPosition, -780, -180)
        obj_pos = node(material, unreal.MaterialExpressionObjectPositionWS, -780, -280)
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -780, -60)
        cam_vec = node(material, unreal.MaterialExpressionCameraVectorWS, -780, 40)
        time_node = node(material, unreal.MaterialExpressionTime, -780, 140)
        def inst(index, y, default_val):
            expr = node(material, unreal.MaterialExpressionPerInstanceCustomData, -780, y)
            expr.set_editor_property('data_index', index)
            expr.set_editor_property('const_default_value', default_val)
            return expr
        heat_in = inst(0, 240, 1.0)
        seed_in = inst(1, 320, 0.0)
        grounded_in = inst(2, 400, 0.0)
        glow_param = scalar(material, 'SpatterGlow', 1.0, -200, 320)
        surf = custom(
            material, 'MagmaSpatterSurface', surf_code, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
            {'WorldPos': world_pos, 'NormalWS': normal_ws, 'CamVec': cam_vec, 'Time': time_node,
             'Heat': heat_in, 'Seed': seed_in, 'Grounded': grounded_in},
            -440, 0)
        wpo = custom(
            material, 'MagmaSpatterWpo', wpo_code, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
            {'WorldPos': world_pos, 'ObjectPos': obj_pos, 'NormalWS': normal_ws,
             'Seed': seed_in, 'Grounded': grounded_in},
            -440, 380)
        rgb = node(material, unreal.MaterialExpressionComponentMask, -200, -60)
        for ch, keep in zip('rgba', (True, True, True, False)):
            rgb.set_editor_property(ch, keep)
        wire(surf, '', rgb, '')
        glow_val = node(material, unreal.MaterialExpressionComponentMask, -200, 80)
        for ch, keep in zip('rgba', (False, False, False, True)):
            glow_val.set_editor_property(ch, keep)
        wire(surf, '', glow_val, '')
        base_scale = node(material, unreal.MaterialExpressionConstant, -200, -160)
        base_scale.set_editor_property('r', 0.36)
        base_col = node(material, unreal.MaterialExpressionMultiply, 20, -100)
        wire(rgb, '', base_col, 'A')
        wire(base_scale, '', base_col, 'B')
        glow_sat = node(material, unreal.MaterialExpressionSaturate, -20, 40)
        wire(glow_val, '', glow_sat, '')
        rough_slag = node(material, unreal.MaterialExpressionConstant, -20, -10)
        rough_slag.set_editor_property('r', 0.85)
        rough_lava = node(material, unreal.MaterialExpressionConstant, -20, 110)
        rough_lava.set_editor_property('r', 0.16)
        roughness = node(material, unreal.MaterialExpressionLinearInterpolate, 160, 20)
        wire(rough_slag, '', roughness, 'A')
        wire(rough_lava, '', roughness, 'B')
        wire(glow_sat, '', roughness, 'Alpha')
        specular = node(material, unreal.MaterialExpressionConstant, 160, 120)
        specular.set_editor_property('r', 0.88)
        glow_scaled = node(material, unreal.MaterialExpressionMultiply, 20, 200)
        wire(glow_val, '', glow_scaled, 'A')
        wire(glow_param, '', glow_scaled, 'B')
        glow_rgb = node(material, unreal.MaterialExpressionMultiply, 160, 220)
        wire(rgb, '', glow_rgb, 'A')
        wire(glow_scaled, '', glow_rgb, 'B')
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 160, 320)
        emissive_out = node(material, unreal.MaterialExpressionMultiply, 320, 240)
        wire(glow_rgb, '', emissive_out, 'A')
        wire(exposure, '', emissive_out, 'B')
        for source, prop in ((base_col, unreal.MaterialProperty.MP_BASE_COLOR),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR),
                             (emissive_out, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                             (wpo, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed magma spatter connection')
    if graph.errors:
        raise RuntimeError('Magma spatter material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureMagmaSpatter')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_MAGMA_SPATTER_READY ' + material.get_path_name())


def water_flow_time(material, game_time, x, y):
    """Match the moving folds in FAcCreatureWaterBasinSim. The core uses game time."""
    flow = node(material, unreal.MaterialExpressionMultiply, x, y)
    flow.set_editor_property('const_b', 0.65)
    wire(game_time, '', flow, 'A')
    return flow


def build_water_crest():
    """Foam and thin films on the golem's falling water and ground impacts.
    The procedural mesh supplies the release time of each row and the flow across it."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureWaterCrest')
    if material is None:
        material = tools.create_asset('M_CreatureWaterCrest', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    web = unreal.load_asset(ROOT + '/T_CreatureWaterWeb') or build_water_web_texture()
    crest_code = r'''
// The body writes its nearest visible surface into CustomDepth. Let shallow
// folds merge into the water and suppress foam on the opposite side of a limb.
float Behind = BodyDepth.r > 0.0 ? PixelDepth - BodyDepth.r : 0.0;
float SpringLight = saturate(VCol.g);
float Vis = saturate(VAlpha) * (1.0 - 0.94 * (1.0 - SpringLight) * smoothstep(3.0, 18.0, Behind));
if (Vis <= 0.004) {
    OpacityOut = 0.0;
    RoughOut = 0.08;
    EmissiveOut = float3(0.0, 0.0, 0.0);
    NormalOut = NormalWS;
    return float3(0.0, 0.0, 0.0);
}
float Aeration = saturate(VCol.r);
float Thickness = saturate(VAlpha * 0.93);
float Stretch = saturate(VCol.b);
float3 N = normalize(NormalWS);
float3 V = normalize(CamVec);
// Keep two-sided thin curling crests oriented toward the camera for clean Fresnel & refraction.
if (dot(N, V) < 0.0) {
    N = -N;
}

// UV.y holds flight time only. Encoding the running clock in half-precision
// mesh UVs would eventually make entire rows sample the very same texel.
float2 Sheet = float2(Uv.x, Uv.y - Time);
float2 Eddy = 0.065 * float2(sin(Sheet.y * 10.8 + Sheet.x * 7.0), cos(Sheet.x * 12.0 - Sheet.y * 5.8));
float2 UvA = Sheet * float2(0.72, 0.89) + Eddy;
float2 UvB = Sheet * float2(2.04, 2.34) - Eddy * 1.45;
float4 SampleA = WebMap.SampleGrad(WebMapSampler, UvA, ddx(UvA), ddy(UvA));
float4 SampleB = WebMap.SampleGrad(WebMapSampler, UvB, ddx(UvB), ddy(UvB));
// Long clear channels punctuated by fine bands of aerated water.
float Clump = smoothstep(0.22, 0.84, SampleA.r * 0.76 + SampleA.g * 0.24);
float Grain = smoothstep(0.23, 0.79, SampleB.r * 0.56 + SampleB.g * 0.44);
float WebFilm = saturate(Clump * 0.68 + Grain * 0.38);
float FoldLight = smoothstep(0.42, 0.84, SampleA.g * 0.62 + SampleB.r * 0.38);
// The narrowing stream breaks into short runs of beads. Sample at the
// release time so the interruptions fall with the water as it accelerates.
float2 SprayUv = Sheet * float2(3.7, 9.4) + Eddy;
float2 Spray = WebMap.SampleGrad(WebMapSampler, SprayUv, ddx(SprayUv), ddy(SprayUv)).rg;
float Beads = smoothstep(0.25, 0.75, 0.60 * Spray.x + 0.40 * Spray.y);

// Perturb geometric crest normal with heavy-scale capillary ripples and bubble slopes.
float3 P = WorldPos * 0.078 + float3(Time * 0.22, -Time * 0.19, Time * 0.52);
float3 Rip = float3(
    cos(P.x * 2.1 + P.z * 1.7) * 0.38 + (SampleA.b - 0.5) * 0.75,
    sin(P.y * 2.0 - P.z * 1.6) * 0.38 + (SampleA.a - 0.5) * 0.75,
    cos(P.z * 2.2 + P.x * 1.4 - P.y * 1.3) * 0.28
);
float3 Tang = Rip - N * dot(Rip, N);
float3 Nw = normalize(N + Tang * lerp(0.22, 0.38, Aeration) + float3(0.0, 0.0, 0.30) + V * 0.22);
NormalOut = Nw;

// Keep the middle of a full pour continuous. Only the stretched film and
// margins can tear into strands. A neck in the simulation still opens up.
float Fullness = smoothstep(0.20, 0.92, Thickness) * (1.0 - smoothstep(0.38, 0.82, Stretch));
float Holes = 0.015 + 0.49 * Stretch + 0.13 * (1.0 - Thickness);
Holes += smoothstep(0.57, 0.98, Stretch) * (0.12 - 0.19 * Grain);
float TearMask = lerp(smoothstep(Holes - 0.14, Holes + 0.12, WebFilm), 1.0, Fullness);
// A short free fall can already be tearing at the wrist. The longer
// guided flows down the limbs and around the basin keep their film.
float Fray = smoothstep(0.27, 0.56, Stretch) * (1.0 - smoothstep(0.22, 0.36, Uv.y));
float Broken = smoothstep(0.41, 0.69, 0.68 * Beads + 0.32 * WebFilm);
TearMask *= lerp(1.0, Broken, Fray);
float Foam = smoothstep(0.48, 1.0, Aeration * 0.48 + WebFilm * 0.42 + FoldLight * 0.26);
Foam = max(Foam, Fray * Beads);
float NdotV = saturate(dot(Nw, V));
float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
float Fresnel = 0.04 + 0.96 * pow(OneMinusNdotV, 2.55);
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
float DayLift = saturate(Sun.z * 2.6 + 0.18);
float EffExp = max(Exposure, View.OneOverPreExposure);

// Cold stormy North-Atlantic breaking surf: airy pale sea-aqua shifting cleanly to crisp whitewater foam.
float3 DeepAqua = float3(0.005, 0.028, 0.053);
float3 MidCerulean = float3(0.051, 0.139, 0.181);
float3 WaterCol = lerp(DeepAqua, MidCerulean, saturate(0.32 + Thickness * 0.45 * Clump + Fresnel * 0.40));
float3 WhiteWater = lerp(float3(0.56, 0.74, 0.82), float3(0.96, 0.99, 1.00), smoothstep(0.10, 0.78, DayLift));
float3 BaseCol = lerp(WaterCol, WhiteWater, saturate(smoothstep(0.14, 0.84, Foam) * 0.96));

float ClearAlpha = 0.21 + Thickness * 0.25 + Fresnel * 0.15 + Fullness * (0.10 + 0.21 * Clump);
float FoamAlpha = 0.21 + 0.36 * Foam;
OpacityOut = saturate(max(ClearAlpha, FoamAlpha) * TearMask * Vis * saturate(Strength) * 0.80);
RoughOut = lerp(0.08, 0.34, Foam);
float3 Scatter = BaseCol * (0.13 + 0.87 * Foam) * lerp(0.032, 0.24, DayLift);
Scatter += WhiteWater * Beads * (0.08 + 0.34 * Fray) * lerp(0.15, 1.0, DayLift);
Scatter += float3(0.002, 0.019, 0.037) * Thickness * Clump * (1.0 - Foam) * lerp(0.10, 1.0, DayLift);
Scatter += float3(0.53, 0.72, 0.74) * (Fresnel + FoldLight * 0.65) * lerp(0.065, 0.30, DayLift);
Scatter += float3(0.022, 0.14, 0.91) * (0.07 * Thickness + SpringLight * (0.45 + 0.72 * WebFilm));
Scatter += float3(0.15, 0.56, 0.91) * SpringLight * Foam * FoldLight;
EmissiveOut = Scatter * EffExp * Vis * saturate(Strength);
return BaseCol;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'screen_space_reflections', False)
        quiet(material, 'refraction_method', unreal.RefractionMode.RM_NONE)
        quiet(material, 'output_translucent_velocity', True)
        quiet(material, 'two_sided', True)
        quiet(material, 'tangent_space_normal', False)

        world_pos = node(material, unreal.MaterialExpressionWorldPosition, -780, -280)
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -780, -180)
        cam_vec = node(material, unreal.MaterialExpressionCameraVectorWS, -780, -80)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -780, 20)
        vcol = node(material, unreal.MaterialExpressionVertexColor, -780, 120)
        game_time = node(material, unreal.MaterialExpressionTime, -980, 220)
        time_node = water_flow_time(material, game_time, -780, 220)
        body_depth = node(material, unreal.MaterialExpressionSceneTexture, -780, 820)
        body_depth.set_editor_property('scene_texture_id', unreal.SceneTextureId.PPI_CUSTOM_DEPTH)
        pixel_depth = node(material, unreal.MaterialExpressionPixelDepth, -780, 300)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, -780, 700)
        web_tex = node(material, unreal.MaterialExpressionTextureObject, -780, 380)
        web_tex.set_editor_property('texture', web)
        web_tex.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -780, 500)
        colour.set_editor_property('parameter_name', 'WaterColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.14, 0.84, 1.0, 1.0))
        strength = scalar(material, 'WaterStrength', 1.0, -780, 620)

        surf = node(material, unreal.MaterialExpressionCustom, -320, 60)
        quiet(surf, 'description', 'Falling water and contact foam')
        quiet(surf, 'code', crest_code)
        quiet(surf, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        outputs = []
        for name, out_type in (
            ('OpacityOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ('RoughOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ('EmissiveOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ('NormalOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        ):
            pin = unreal.CustomOutput()
            pin.set_editor_property('output_name', name)
            pin.set_editor_property('output_type', out_type)
            outputs.append(pin)
        surf.set_editor_property('additional_outputs', outputs)

        in_map = [
            ('WorldPos', world_pos, ''), ('NormalWS', normal_ws, ''), ('CamVec', cam_vec, ''),
            ('Uv', uv, ''), ('VCol', vcol, ''), ('VAlpha', vcol, 'A'), ('Time', time_node, ''),
            ('BodyDepth', body_depth, 'Color'), ('PixelDepth', pixel_depth, ''), ('Exposure', exposure, ''), ('WebMap', web_tex, ''),
            ('WaterColour', colour, ''), ('Strength', strength, ''),
        ]
        pins = []
        for name, _, _ in in_map:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        surf.set_editor_property('inputs', pins)
        for name, src, out_pin in in_map:
            wire(src, out_pin, surf, name)

        spec = node(material, unreal.MaterialExpressionConstant, -40, 320)
        spec.set_editor_property('r', 0.28)
        for source, pin_name, prop in (
            (surf, '', unreal.MaterialProperty.MP_BASE_COLOR),
            (surf, 'OpacityOut', unreal.MaterialProperty.MP_OPACITY),
            (surf, 'RoughOut', unreal.MaterialProperty.MP_ROUGHNESS),
            (surf, 'EmissiveOut', unreal.MaterialProperty.MP_EMISSIVE_COLOR),
            (surf, 'NormalOut', unreal.MaterialProperty.MP_NORMAL),
            (spec, '', unreal.MaterialProperty.MP_SPECULAR),
        ):
            if not edit.connect_material_property(source, pin_name, prop):
                raise RuntimeError('Failed water crest connection: ' + str(prop))
    if graph.errors:
        raise RuntimeError('Water crest material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureWaterCrest')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_WATER_CREST_READY ' + material.get_path_name())


def build_water_puddle():
    """Wet ground and moving ripple highlights beneath the water golem.
    The foot splash mesh and particles carry the whitewater above this decal."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureWaterPuddle')
    if material is None:
        material = tools.create_asset('M_CreatureWaterPuddle', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    puddle_code = r'''
OpacityOut = 0.0;
RoughnessOut = 0.5;
NormalOut = float3(0.0, 0.0, 1.0);
EmissiveOut = float3(0.0, 0.0, 0.0);
float2 p = (UV - 0.5) * 2.0;
float r = length(p);
if (r > 0.98 || Strength <= 0.001) {
    return float3(0.01, 0.02, 0.03);
}

// Organic irregular wet puddle pooled around both live foot projections (WaterLegs = LegL.xy, LegR.zw).
float2 legL = Legs.xy;
float2 legR = Legs.zw;
float ang = atan2(p.y, p.x);
float s = Seed * 19.0;
float warp = 0.10 * sin(ang * 3.0 + s) + 0.06 * cos(ang * 5.0 - s * 1.3 + r * 3.5)
           + 0.04 * sin((p.x - p.y) * 9.0 + s * 2.1);

float dL = length(p - legL);
float dR = length(p - legR);
float dC = length(p - (legL + legR) * 0.5);
float minFoot = min(dL, dR);

// A darker patch under each impact with a shallow wash joining the two.
float poolL = 1.0 - smoothstep(0.18, 0.48 + warp, dL);
float poolR = 1.0 - smoothstep(0.18, 0.48 - warp * 0.85, dR);
float poolMid = (1.0 - smoothstep(0.09, 0.61 + warp * 0.6, dC)) * 0.58;
float edgeClip = 1.0 - smoothstep(0.76, 0.96, r);
float wetMask = saturate(max(max(poolL, poolR), poolMid)) * edgeClip;
if (wetMask <= 0.002) {
    return float3(0.01, 0.02, 0.03);
}

// Break the outward ripples where the two wave fronts cross.
float2 phase = float2(dL, dR) * 32.0 - Time * 2.2 + float2(s, s * 1.7 + 1.3);
phase += 0.21 * sin(phase.yx * 1.6) + 0.23 * sin(p.yx * 45.0 + p.xy * 24.0);
float2 attenuation = exp(-float2(dL, dR) * 2.6);
float2 slope = sin(phase);
float ripL = slope.x * attenuation.x;
float ripR = slope.y * attenuation.y;
float2 dirL = (dL > 1e-4) ? ((p - legL) / dL) : float2(1.0, 0.0);
float2 dirR = (dR > 1e-4) ? ((p - legR) / dR) : float2(-1.0, 0.0);
float2 chop = float2(
    cos(p.x * 18.0 + p.y * 12.0 + Time * 1.4) * 0.12,
    sin(p.y * 19.0 - p.x * 13.0 - Time * 1.25) * 0.12
);
float2 grad = (dirL * ripL + dirR * ripR) * 0.24 + chop * wetMask;
NormalOut = normalize(float3(grad.x, grad.y, 1.0));

// Organic non-orthogonal 3-wave water caustic network (zero orthogonal grid lines!) across wet cobblestones.
float2 cw = float2(
    sin(p.y * 5.2 + p.x * 2.1 + Time * 0.62 + s) * 0.34 + cos(p.x * 3.7 - p.y * 4.4 - Time * 0.48) * 0.22,
    cos(p.x * 4.9 - p.y * 2.4 - Time * 0.55 - s) * 0.34 + sin(p.y * 4.1 + p.x * 3.3 + Time * 0.44) * 0.22
);
float2 q1 = p * 5.8 + cw;
float2 q2 = p * 9.1 - cw * 0.75 + float2(-Time * 0.28, Time * 0.24);
float dA1 = dot(q1, float2( 1.000,  0.000));
float dB1 = dot(q1, float2(-0.480,  0.877));
float dC1 = dot(q1, float2(-0.560, -0.828));
float wA = abs(sin(dA1 * 1.95 + Time * 0.78) + cos(dB1 * 2.15 - Time * 0.66) + sin(dC1 * 1.80 + Time * 0.54)) * 0.333;
float dA2 = dot(q2, float2( 0.848,  0.530));
float dB2 = dot(q2, float2(-0.914,  0.407));
float dC2 = dot(q2, float2( 0.087, -0.996));
float wB = abs(sin(dA2 * 1.75 - Time * 0.86) + cos(dB2 * 2.05 + Time * 0.72) + sin(dC2 * 1.90 - Time * 0.61)) * 0.333;
// Razor-thin delicate liquid caustic threads (high exponent 8.5 -> fine bright filaments, zero white polka dots!)
float web = saturate(pow(saturate(1.0 - wA), 8.5) * 0.75 + pow(saturate(1.0 - wB), 7.8) * 0.48);

// Only short arcs at the crests catch light. Keep the ground visible
// through the troughs, including between overlapping footfalls.
float2 crest = smoothstep(0.965, 1.0, slope) * attenuation;
float glint = max(crest.x, crest.y) * smoothstep(0.065, 0.12, minFoot)
            * smoothstep(0.06, 0.52, web);

float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
float DayLift = saturate(Sun.z * 2.5 + 0.24);

float3 caustics = float3(0.20, 0.54, 0.68) * web * lerp(0.010, 0.068, DayLift);
float3 reflection = float3(0.52, 0.77, 0.90) * glint * lerp(0.036, 0.24, DayLift);
EmissiveOut = (caustics + reflection) * wetMask * Strength;
RoughnessOut = 0.09;
float soak = 1.0 - smoothstep(0.09, 0.31, minFoot);
OpacityOut = saturate(wetMask * (0.46 + 0.29 * soak + 0.14 * glint) * Strength);
return float3(0.003, 0.007, 0.011);
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -680, -200)
        game_time = node(material, unreal.MaterialExpressionTime, -880, -110)
        time_node = water_flow_time(material, game_time, -680, -110)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -680, -20)
        colour.set_editor_property('parameter_name', 'WaterColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.20, 0.30, 0.37, 1.0))
        strength = scalar(material, 'WaterStrength', 1.0, -680, 120)
        seed = scalar(material, 'WaterSeed', 0.0, -680, 190)
        legs = node(material, unreal.MaterialExpressionVectorParameter, -680, 270)
        legs.set_editor_property('parameter_name', 'WaterLegs')
        legs.set_editor_property('default_value', unreal.LinearColor(0.22, 0.0, -0.22, 0.0))

        puddle = node(material, unreal.MaterialExpressionCustom, -220, 80)
        quiet(puddle, 'description', 'Water golem ground puddle and caustics')
        quiet(puddle, 'code', puddle_code)
        quiet(puddle, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        extra = []
        for out_name, out_type in (
            ('OpacityOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ('RoughnessOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ('NormalOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ('EmissiveOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        ):
            out_pin = unreal.CustomOutput()
            out_pin.set_editor_property('output_name', out_name)
            out_pin.set_editor_property('output_type', out_type)
            extra.append(out_pin)
        puddle.set_editor_property('additional_outputs', extra)
        in_map = [('UV', uv, ''), ('Time', time_node, ''), ('Color', colour, ''),
                  ('Strength', strength, ''), ('Seed', seed, ''), ('Legs', legs, 'RGBA')]
        pins = []
        for name, _, _ in in_map:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        puddle.set_editor_property('inputs', pins)
        for name, src, out_pin in in_map:
            wire(src, out_pin, puddle, name)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 80, 180)
        wire(puddle, 'EmissiveOut', exposure, 'LightValueInput')
        for src, pin_name, prop in (
            (puddle, '', unreal.MaterialProperty.MP_BASE_COLOR),
            (puddle, 'RoughnessOut', unreal.MaterialProperty.MP_ROUGHNESS),
            (puddle, 'NormalOut', unreal.MaterialProperty.MP_NORMAL),
            (exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR),
            (puddle, 'OpacityOut', unreal.MaterialProperty.MP_OPACITY),
        ):
            if not edit.connect_material_property(src, pin_name, prop):
                raise RuntimeError('Failed water puddle decal connection: ' + str(prop))
    if graph.errors:
        raise RuntimeError('Water puddle decal material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureWaterPuddle')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_WATER_PUDDLE_READY ' + material.get_path_name())


WATER_DROP = """
// Red selects a suspended bubble (0) or gravity-driven spray (1).
// Bubbles carry age and seed in GB.
float2 p = (UV - 0.5) * 2.0;
float EffExp = max(Exposure, View.OneOverPreExposure);
[branch] if (PColor.r < 0.75) {
    float Age = PColor.g;
    float Phase = 6.283185 * (PColor.b + Age * 0.64);
    float2 Swirl = float2(sin(Phase + 4.0 * p.y), cos(Phase - 3.0 * p.x));
    float2 Bubble = p + 0.044 * Swirl;
    float Radial = dot(Bubble, Bubble);
    NormalOut = normalize(CamVec);
    RoughOut = 0.71;
    // Bright cap and a broken caustic beneath a nearly transparent lens.
    float Edge = 1.0 - smoothstep(0.62, 0.90, Radial);
    float Ring = smoothstep(0.29, 0.66, Radial) * Edge;
    float2 Focus = Bubble + float2(0.22, 0.51) + 0.06 * Swirl;
    float Glint = exp(-24.0 * dot(Focus, Focus));
    float Arc = saturate(0.46 + Bubble.x * 0.64 + Bubble.y * 0.73);
    float Light = saturate(Glint + Ring * Arc + 0.24 * Edge);
    float3 Lens = lerp(float3(0.009, 0.092, 0.78), float3(0.21, 0.78, 1.32), Light);
    OpacityOut = saturate((Edge * 0.23 + Ring * (0.22 + 0.49 * Arc) + Glint * 1.20) * PAlpha);
    EmissiveOut = (Lens + float3(0.69, 0.90, 1.0) * Glint) * EffExp;
    return Lens * 0.27;
}
// Blue selects round drops or velocity-aligned streaks for the spray.
float2 Drop = float2((p.x + 0.08 * p.y) / (0.80 - 0.32 * p.y), p.y * 1.04);
float2 q = lerp(p, Drop, PColor.b);
float d = length(q);
float AA = clamp(0.65 * fwidth(d), 0.025, 0.26);
float Shape = 1.0 - smoothstep(0.90 - AA, 0.90 + AA, d);
float2 Nxy = clamp(q * 0.52, -0.74, 0.74);
float Nz = sqrt(max(1.0 - dot(Nxy, Nxy), 0.30));
float3 V = normalize(CamVec);
float3 Nw = normalize(ResolvedView.ViewRight * Nxy.x - ResolvedView.ViewUp * Nxy.y + V * Nz + float3(0.0, 0.0, 0.35));
NormalOut = Nw;
float Rim = smoothstep(0.30, 0.92, d);
float2 Focus = q + float2(0.18, 0.30);
float Caustic = exp(-dot(Focus, Focus) * 7.5) * (0.42 + 0.58 * saturate(PColor.g));
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
float DayLift = saturate(Sun.z * 2.6 + 0.18);
float3 RimGlass = lerp(float3(0.36, 0.56, 0.66), float3(0.66, 0.84, 0.92), DayLift);
float3 CoreLight = lerp(float3(0.64, 0.80, 0.88), float3(0.98, 0.995, 1.00), DayLift);
float3 BaseCol = lerp(RimGlass, CoreLight, saturate(Caustic * 0.92 + (1.0 - Rim) * 0.36));
OpacityOut = saturate(PAlpha * Shape * (0.24 + 0.62 * Rim + 0.50 * Caustic));
RoughOut = 0.06;
EmissiveOut = BaseCol * (0.34 + 0.66 * saturate(Caustic + Rim * 0.55)) * lerp(0.032, 0.38, DayLift) * EffExp * Shape * PAlpha;
return BaseCol;
"""

WATER_FLIPBOOK = """
// Decodes an NxN normal-mapped Mantaflow FLIP breaking-water atlas across PColor.r (normalized age 0..1).
// Atlas channels: R=0.5+0.5*nx (+X right), G=0.5+0.5*ny (+Y down in UV), B=aerated whitewater foam, A=crisp alpha.
// Zero RM_2D_OFFSET refraction + upward sky-biased normals + day-scaled whitewater sky scatter prevent dark
// charcoal/pepper speckling over grass and keep splashes reading as bright, frothy, sunlit sea-spray!
float Grid = max(GridSize, 1.0);
float Total = Grid * Grid;
float Phase = saturate(PColor.r) * (Total - 1.001);
float FrameA = floor(Phase);
float FrameB = min(FrameA + 1.0, Total - 1.0);
float Blend = frac(Phase);
float FlipSign = (PColor.g > 0.5) ? -1.0 : 1.0;
float2 LocalUv = float2(PColor.g > 0.5 ? (1.0 - UV.x) : UV.x, UV.y);
float2 CellA = float2(fmod(FrameA, Grid), floor(FrameA / Grid));
float2 CellB = float2(fmod(FrameB, Grid), floor(FrameB / Grid));
float2 UvA = (CellA + LocalUv) / Grid;
float2 UvB = (CellB + LocalUv) / Grid;
float2 DdxUv = ddx(LocalUv) / Grid;
float2 DdyUv = ddy(LocalUv) / Grid;
float4 TapA = WebMap.SampleGrad(WebMapSampler, UvA, DdxUv, DdyUv);
float4 TapB = WebMap.SampleGrad(WebMapSampler, UvB, DdxUv, DdyUv);
float4 Sample = lerp(TapA, TapB, Blend);
float2 Nxy = (Sample.rg * 2.0 - 1.0) * float2(FlipSign, 1.0);
float Nz = sqrt(max(1.0 - dot(Nxy, Nxy), 0.16));
float3 V = normalize(CamVec);
float3 NwRaw = normalize(ResolvedView.ViewRight * Nxy.x - ResolvedView.ViewUp * Nxy.y + V * Nz);
float3 Nw = normalize(NwRaw + float3(0.0, 0.0, 0.55) + V * 0.45);
NormalOut = Nw;
float Foam = saturate(Sample.b);
float NdotV = saturate(dot(NwRaw, V));
float Fresnel = 0.06 + 0.94 * pow(max(1.0 - NdotV, 1e-4), 2.1);
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
float DayLift = saturate(Sun.z * 2.6 + 0.18);
float EffExp = max(Exposure, View.OneOverPreExposure);
// Luminous aerated sea-spray aqua shifting rapidly into crisp bright whitewater surf (zero black pepper specks!).
float3 MistCol = lerp(float3(0.18, 0.34, 0.42), float3(0.68, 0.82, 0.89), saturate(0.28 + Fresnel * 0.65));
float3 FoamCol = lerp(float3(0.56, 0.74, 0.82), float3(0.97, 0.99, 1.00), smoothstep(0.10, 0.78, DayLift));
float FoamBlend = smoothstep(0.05, 0.58, Foam);
float3 BaseCol = lerp(MistCol, FoamCol, FoamBlend);
float GlassAlpha = 0.025 + Fresnel * 0.24;
float FoamAlpha = 0.18 + 0.86 * Foam;
OpacityOut = saturate(Sample.a * PAlpha * max(GlassAlpha, FoamAlpha));
RoughOut = lerp(0.10, 0.32, Foam);
EmissiveOut = BaseCol * (0.28 + 0.72 * FoamBlend) * lerp(0.028, 0.34, DayLift) * EffExp * Sample.a * PAlpha;
return BaseCol;
"""


def import_water_flipbook_texture(asset_name, png_path):
    """Import a linear RGBA Mantaflow breaking-water flipbook PNG into RuntimeContent."""
    task = unreal.AssetImportTask()
    task.filename = str(png_path)
    task.destination_path = ROOT
    task.destination_name = asset_name
    task.automated = True
    task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + '/' + asset_name)
    if texture is None:
        raise RuntimeError('Failed to import flipbook texture: ' + str(png_path))
    texture.set_editor_property('srgb', False)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    texture.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    print('CREATURE_WATER_FLIPBOOK_TEX_READY ' + texture.get_path_name())
    return texture


def build_water_breakup(breakup_png=None, impact_png=None):
    """Build M_CreatureWaterBreakup (8x8 crest breakup) and M_CreatureWaterImpact (6x6 impact splash)."""
    for mat_name, tex_name, png_path, grid in (
        ('M_CreatureWaterBreakup', 'T_CreatureWaterBreakup', breakup_png, 8.0),
        ('M_CreatureWaterImpact', 'T_CreatureWaterImpact', impact_png, 6.0),
    ):
        tex = import_water_flipbook_texture(tex_name, png_path) if png_path else unreal.load_asset(ROOT + '/' + tex_name)
        if tex is None:
            raise RuntimeError('Missing flipbook texture ' + tex_name + '; pass png_path first')
        _build_water_sprite(mat_name, WATER_FLIPBOOK, tex, grid_size=grid, surface_lit=True)


def build_water_spray():
    _build_water_sprite('M_CreatureWaterSpray', WATER_DROP, surface_lit=True)


def _build_water_sprite(asset_name, code, web=None, grid_size=None, surface_lit=False):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/' + asset_name)
    if material is None:
        material = tools.create_asset(asset_name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        quiet(material, 'two_sided', True)
        quiet(material, 'used_with_niagara_sprites', True)
        if surface_lit:
            quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
            quiet(material, 'screen_space_reflections', False)
            quiet(material, 'refraction_method', unreal.RefractionMode.RM_NONE)
            quiet(material, 'output_translucent_velocity', True)
            quiet(material, 'tangent_space_normal', False)
        else:
            quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
            quiet(material, 'refraction_method', unreal.RefractionMode.RM_NONE)
            quiet(material, 'tangent_space_normal', True)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -640, -160)
        pcol = node(material, unreal.MaterialExpressionParticleColor, -640, 40)
        inputs = {'UV': uv, 'PColor': (pcol, 'RGB'), 'PAlpha': (pcol, 'A')}
        if surface_lit:
            inputs['CamVec'] = node(material, unreal.MaterialExpressionCameraVectorWS, -640, 220)
            inputs['PixelDepth'] = node(material, unreal.MaterialExpressionPixelDepth, -640, 300)
            inputs['Exposure'] = node(material, unreal.MaterialExpressionEyeAdaptationInverse, -640, 380)
        if web:
            texture = node(material, unreal.MaterialExpressionTextureObject, -640, -40)
            texture.set_editor_property('texture', web)
            texture.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            inputs['WebMap'] = texture
        if grid_size is not None:
            grid_const = node(material, unreal.MaterialExpressionConstant, -640, 140)
            grid_const.set_editor_property('r', float(grid_size))
            inputs['GridSize'] = grid_const
        surf = custom(material, asset_name, code, unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, -240, 20)
        outputs = []
        out_specs = [('OpacityOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1)]
        if surface_lit:
            out_specs.extend([
                ('RoughOut', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                ('EmissiveOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                ('NormalOut', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ])
        for out_name, out_type in out_specs:
            pin = unreal.CustomOutput()
            pin.set_editor_property('output_name', out_name)
            pin.set_editor_property('output_type', out_type)
            outputs.append(pin)
        surf.set_editor_property('additional_outputs', outputs)
        connections = [
            (surf, '', unreal.MaterialProperty.MP_BASE_COLOR),
            (surf, 'OpacityOut', unreal.MaterialProperty.MP_OPACITY),
        ]
        if surface_lit:
            spec = node(material, unreal.MaterialExpressionConstant, -40, 260)
            spec.set_editor_property('r', 0.44)
            connections.extend([
                (surf, 'RoughOut', unreal.MaterialProperty.MP_ROUGHNESS),
                (surf, 'EmissiveOut', unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                (surf, 'NormalOut', unreal.MaterialProperty.MP_NORMAL),
                (spec, '', unreal.MaterialProperty.MP_SPECULAR),
            ])
        for src, pin, prop in connections:
            if not edit.connect_material_property(src, pin, prop):
                raise RuntimeError('Failed ' + asset_name + ' connection: ' + str(prop))
    if graph.errors:
        raise RuntimeError(asset_name + ' compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/' + asset_name)
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_WATER_SPRITE_READY ' + material.get_path_name())


def build_binding():
    """M_CreatureBinding: recessed volumetric amber-gold core glow tucked inside fractured floating-construct
    joints (fx-7 bindings, AcCreaturePilotBindings). Camera-independent soft volumetric sphere falloff with
    depth fade and slow churning turbulence so warm light shines through the irregular cracks between the
    floating granite chunks without forming ropes, rings, or outer smoke."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureBinding')
    if material is None:
        material = tools.create_asset('M_CreatureBinding', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    glow_code = r'''
struct CoreNoise
{
    float Hash(float2 p)
    {
        return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
    }
    float Noise(float2 p)
    {
        float2 i = floor(p);
        float2 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x),
                    lerp(Hash(i + float2(0, 1)), Hash(i + float2(1, 1)), f.x), f.y);
    }
};
CoreNoise n;
float NdotV = saturate(dot(normalize(NormalWS), normalize(ToEye)));
float3 L = normalize(LocalNormal);
float S = Seed * 41.0;
float2 Coord = float2(atan2(L.y, L.x) * 1.1 + Clock * 0.22 + S, L.z * 2.4 - Clock * 0.35 + S * 0.7);
float N1 = n.Noise(Coord * 1.8);
float N2 = n.Noise(Coord * 4.1 - Clock * 0.4 + N1 * 1.2);
float Turb = 0.62 + 0.56 * (N1 * 0.6 + N2 * 0.4);
float Contact = saturate((SceneDepth - PixelDepth) / 14.0);
float Pulse = 0.90 + 0.10 * sin(Clock * 2.6 + PulsePhase);
float HotCore = pow(NdotV, 5.2) * CoreHeat * 0.62;
float WarmBody = pow(NdotV, 2.8) * lerp(0.18, 0.30, CoreHeat) * Turb;
float3 HotGold = saturate(Color.rgb * 1.25 + float3(0.42, 0.38, 0.28));
float3 SoftGold = float3(Color.r * 0.72, Color.g * 0.58, Color.b * 0.24);
float3 Rgb = lerp(SoftGold, Color.rgb, saturate(NdotV * 1.15 + Turb * 0.15));
Rgb = lerp(Rgb, HotGold, saturate(HotCore * 1.15));
return Rgb * (HotCore + WarmBody) * Contact * Pulse * Alpha * Strength;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'two_sided', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -700, -180)
        colour.set_editor_property('parameter_name', 'BindingColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.96, 0.60, 0.12, 1.0))
        strength = scalar(material, 'BindingStrength', 1.05, -700, -20)
        clock = node(material, unreal.MaterialExpressionTime, -700, 80)
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -860, 160)
        local_nrm = node(material, unreal.MaterialExpressionTransform, -640, 160)
        local_nrm.set_editor_property('transform_source_type',
                                      unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        local_nrm.set_editor_property('transform_type',
                                      unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        wire(normal_ws, '', local_nrm, '')
        to_eye = node(material, unreal.MaterialExpressionCameraVectorWS, -700, 260)
        def inst(index, y):
            expr = node(material, unreal.MaterialExpressionPerInstanceCustomData, -700, y)
            expr.set_editor_property('data_index', index)
            return expr
        alpha = inst(0, 340)
        seed = inst(1, 400)
        core_heat = inst(2, 460)
        pulse_phase = inst(3, 520)
        scene_depth = node(material, unreal.MaterialExpressionSceneDepth, -700, 580)
        pixel_depth = node(material, unreal.MaterialExpressionPixelDepth, -700, 640)
        glow = custom(material, 'Binding recessed core glow', glow_code,
                      unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                      {'NormalWS': normal_ws, 'LocalNormal': local_nrm, 'ToEye': to_eye, 'Clock': clock,
                       'Color': (colour, ''), 'Strength': strength, 'Alpha': alpha, 'Seed': seed,
                       'CoreHeat': core_heat, 'PulsePhase': pulse_phase,
                       'SceneDepth': scene_depth, 'PixelDepth': pixel_depth}, -220, 180)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 80, 180)
        wire(glow, '', exposure, 'LightValueInput')
        if not edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed binding emissive connection')
    if graph.errors:
        raise RuntimeError('Binding material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureBinding')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_BINDING_READY ' + material.get_path_name())


def build_magic_mote():
    """M_CreatureMagicMote: tiny twinkling incandescent starlight motes spiraling inward around floating
    construct joint gaps (fx-7 bindings, AcCreaturePilotBindings). Pinpoint white-gold core + soft amber
    halo so it reads cleanly as swirling arcane sparks from every angle."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureMagicMote')
    if material is None:
        material = tools.create_asset('M_CreatureMagicMote', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    mote_code = r'''
float NdotV = saturate(dot(normalize(NormalWS), normalize(ToEye)));
float Core = pow(NdotV, 6.5);
float Halo = pow(NdotV, 2.0) * 0.34;
float Shimmer = 0.78 + 0.22 * sin(Clock * 13.0 + Seed * 57.0);
float3 HotCore = saturate(Color.rgb * 1.45 + float3(0.55, 0.48, 0.30));
float3 Rgb = lerp(Color.rgb, HotCore, saturate(Core * 1.6));
return Rgb * (Core * 2.8 + Halo) * Shimmer * Alpha * Strength;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'two_sided', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -680, -140)
        colour.set_editor_property('parameter_name', 'MoteColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.95, 0.62, 0.16, 1.0))
        strength = scalar(material, 'MoteStrength', 1.15, -680, 20)
        clock = node(material, unreal.MaterialExpressionTime, -680, 120)
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -680, 200)
        to_eye = node(material, unreal.MaterialExpressionCameraVectorWS, -680, 280)
        alpha = node(material, unreal.MaterialExpressionPerInstanceCustomData, -680, 360)
        alpha.set_editor_property('data_index', 0)
        seed = node(material, unreal.MaterialExpressionPerInstanceCustomData, -680, 420)
        seed.set_editor_property('data_index', 1)
        glow = custom(material, 'Binding magic mote starlight', mote_code,
                      unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                      {'NormalWS': normal_ws, 'ToEye': to_eye, 'Clock': clock,
                       'Color': (colour, ''), 'Strength': strength, 'Alpha': alpha, 'Seed': seed}, -220, 140)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 80, 140)
        wire(glow, '', exposure, 'LightValueInput')
        if not edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed magic mote emissive connection')
    if graph.errors:
        raise RuntimeError('Magic mote material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureMagicMote')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_MAGIC_MOTE_READY ' + material.get_path_name())


def build_prism_ray():
    """M_CreaturePrismRay: whisper-thin optical light-ray diffraction ribbons bridging floating crystal joints
    and radiating softly from the Diamond Golem's pelvis core (fx-7 bindings.style='crystal'). Pure white
    diffraction core with Cauchy RGB rainbow spectral fringes, smooth end fade, and exposure compensation."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreaturePrismRay')
    if material is None:
        material = tools.create_asset('M_CreaturePrismRay', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    ray_code = r'''
float u = UV.x;
float dy = (UV.y - 0.5) * 2.0;
float intensity = VCol.r;
float seed = VCol.g;
float rayClass = VCol.b;

// Joint light-shafts dissolve invisibly into both crystal tips; pelvis radial rays needle cleanly outward.
float alongLink = pow(saturate(sin(u * 3.14159265)), 1.55);
float alongRadial = saturate(u / 0.12) * pow(saturate(1.0 - u), 1.85);
float along = lerp(alongRadial, alongLink, step(0.5, rayClass));

// Ultra-soft edge falloff so rays read as pure refracted light in air, never solid wires.
float edge = pow(saturate(1.0 - abs(dy)), 2.2);

// Delicate white diffraction spine flanked by silky Cauchy RGB rainbow wings.
float spread = lerp(0.18, 0.36, u);
float flip = (frac(seed * 7.31) > 0.5) ? 1.0 : -1.0;
float core = exp(-dy * dy * 28.0);
float rBand = exp(-pow(dy - spread * flip, 2.0) * 10.5);
float gBand = exp(-dy * dy * 8.5);
float bBand = exp(-pow(dy + spread * flip, 2.0) * 10.5);

float shimmer = 0.78 + 0.22 * sin(u * 7.5 - Clock * 2.2 + seed * 6.283185);
float breath = 0.86 + 0.14 * sin(Clock * 1.7 + seed * 11.3);

float3 whiteCore = float3(0.98, 0.99, 1.00) * core * 0.44;
float3 prismFringe = float3(1.12 * rBand, 0.86 * gBand, 1.24 * bBand) * 0.52;
float3 tint = lerp(float3(1.0, 1.0, 1.0), saturate(Color.rgb * 1.15), 0.18);
return (whiteCore + prismFringe) * tint * along * edge * shimmer * breath * intensity * Strength * 0.62;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'two_sided', True)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -680, -140)
        colour.set_editor_property('parameter_name', 'RayColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.84, 0.95, 1.0, 1.0))
        strength = scalar(material, 'RayStrength', 1.0, -680, 20)
        clock = node(material, unreal.MaterialExpressionTime, -680, 120)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -680, 200)
        vcol = node(material, unreal.MaterialExpressionVertexColor, -680, 280)
        glow = custom(material, 'Crystal prism diffraction ray', ray_code,
                      unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                      {'UV': uv, 'VCol': vcol, 'Clock': clock,
                       'Color': (colour, ''), 'Strength': strength}, -220, 140)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 80, 140)
        wire(glow, '', exposure, 'LightValueInput')
        if not edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed prism ray emissive connection')
    if graph.errors:
        raise RuntimeError('Prism ray material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreaturePrismRay')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_PRISM_RAY_READY ' + material.get_path_name())


def build_prism_caustics():
    """M_CreaturePrismCaustics: deferred emissive decal projecting faceted diamond rainbow caustics onto the
    ground around a Crystal-style construct (Diamond Golem light-splitting). Uses 3-wavelength RGB Cauchy
    dispersion over faceted caustic shards so light splits cleanly into crisp spectral wedges and sparkling
    white diamond hot spots without painting over ground albedo or normals."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreaturePrismCaustics')
    if material is None:
        material = tools.create_asset('M_CreaturePrismCaustics', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    caustic_code = r'''
OpacityOut = 0.0;
float2 p = (UV - 0.5) * 2.0;
float r = length(p);
if (r > 0.98) { return float3(0.0, 0.0, 0.0); }

// Smoothly dissolve near the decal border; keep most of the floor untouched between real refracted slivers.
float outerFade = pow(saturate(1.0 - smoothstep(0.68, 0.96, r)), 1.35);
if (outerFade <= 0.001) { return float3(0.0, 0.0, 0.0); }

// Live projected crystal sources in decal space ([-1, 1]):
// Legs = (LegL.xy, LegR.zw), Arms = (ArmL.xy, ArmR.zw), ArmMeta = (AngL, EnergyL, AngR, EnergyR),
// Torso = (Torso.xy, TorsoRelYaw, TorsoEnergy).
float2 legL = Legs.xy;
float2 legR = Legs.zw;
float2 armL = Arms.xy;
float2 armR = Arms.zw;
float angL = ArmMeta.x;
float enL = saturate(ArmMeta.y);
float angR = ArmMeta.z;
float enR = saturate(ArmMeta.w);
float2 torsoPos = Torso.xy;
float torsoYaw = Torso.z;
float enT = saturate(Torso.w);

// Build 9 live bone-projected prism slivers:
// 0-1: left & right obelisk feet (hugging and stepping with the actual crystal shins)
// 2-5: left & right forearm crystal arcs (2 per arm; sweep, stretch, and flare vividly when punching/attacking!)
// 6-8: torso crown facet fans (rotate live with chest twists and bloom outward on heavy swings)
float2 cPos[9];
float cAng[9];
float cLen[9];
float cWid[9];
float cAmp[9];
float cDisp[9];

float legLAng = atan2(legL.y, legL.x) + sin(Phase * 0.9 + Seed * 9.0) * 0.14;
float legRAng = atan2(legR.y, legR.x) + cos(Phase * 0.85 + Seed * 13.0) * 0.14;
cPos[0] = legL + float2(cos(legLAng), sin(legLAng)) * 0.06;
cAng[0] = legLAng;
cLen[0] = 0.22;
cWid[0] = 0.068;
cAmp[0] = 0.82;
cDisp[0] = 1.0;

cPos[1] = legR + float2(cos(legRAng), sin(legRAng)) * 0.06;
cAng[1] = legRAng;
cLen[1] = 0.22;
cWid[1] = 0.068;
cAmp[1] = 0.82;
cDisp[1] = 1.0;

// Left arm primary + secondary fanned refraction slivers (elongate and blaze along swing vector during attacks).
float2 dirL = float2(cos(angL), sin(angL));
float2 perpL = float2(-dirL.y, dirL.x);
cPos[2] = armL + dirL * (0.04 + 0.10 * enL);
cAng[2] = angL + sin(Phase * 1.2 + 0.7) * (0.12 + 0.08 * enL);
cLen[2] = 0.22 + 0.22 * enL;
cWid[2] = 0.065 + 0.028 * enL;
cAmp[2] = 0.72 + 1.45 * enL;
cDisp[2] = 1.05 + 0.55 * enL;

cPos[3] = armL + dirL * (0.14 + 0.16 * enL) + perpL * (0.09 + 0.05 * enL);
cAng[3] = angL + 0.42;
cLen[3] = 0.16 + 0.19 * enL;
cWid[3] = 0.052 + 0.025 * enL;
cAmp[3] = 0.42 + 1.25 * enL;
cDisp[3] = 1.20 + 0.60 * enL;

// Right arm primary + secondary fanned refraction slivers.
float2 dirR = float2(cos(angR), sin(angR));
float2 perpR = float2(-dirR.y, dirR.x);
cPos[4] = armR + dirR * (0.04 + 0.10 * enR);
cAng[4] = angR + cos(Phase * 1.15 + 1.9) * (0.12 + 0.08 * enR);
cLen[4] = 0.22 + 0.22 * enR;
cWid[4] = 0.065 + 0.028 * enR;
cAmp[4] = 0.72 + 1.45 * enR;
cDisp[4] = 1.05 + 0.55 * enR;

cPos[5] = armR + dirR * (0.14 + 0.16 * enR) - perpR * (0.09 + 0.05 * enR);
cAng[5] = angR - 0.42;
cLen[5] = 0.16 + 0.19 * enR;
cWid[5] = 0.052 + 0.025 * enR;
cAmp[5] = 0.42 + 1.25 * enR;
cDisp[5] = 1.20 + 0.60 * enR;

// 3 Torso crown-facet beams sweeping cleanly as the giant chest twists, leans, and attacks.
float baseTorso = torsoYaw - Yaw * 0.35 + sin(Phase * 0.65 + Seed * 6.283185) * 0.16;
for (int t = 0; t < 3; ++t)
{
    float ft = (float)t;
    float ta = baseTorso + ft * 2.0944 + 0.38;
    float reach = 0.30 + 0.14 * enT + 0.05 * sin(Phase * 1.1 + ft * 2.3);
    cPos[6 + t] = torsoPos + float2(cos(ta), sin(ta)) * reach;
    cAng[6 + t] = ta + 0.24 * sin(Phase * 0.9 + ft * 1.7);
    cLen[6 + t] = 0.20 + 0.18 * enT;
    cWid[6 + t] = 0.058 + 0.024 * enT;
    cAmp[6 + t] = 0.56 + 1.10 * enT;
    cDisp[6 + t] = 1.10 + 0.45 * enT;
}

float3 spec = float3(0.0, 0.0, 0.0);
for (int i = 0; i < 9; ++i)
{
    float fi = (float)i;
    float ca = cos(cAng[i]);
    float sa = sin(cAng[i]);
    float2 d0 = p - cPos[i];
    float2 loc = float2(d0.x * ca + d0.y * sa, -d0.x * sa + d0.y * ca);
    float len = cLen[i];
    float wid = cWid[i];
    float disp = cDisp[i];

    // 3-wavelength Cauchy RGB dispersion across each projected sliver.
    for (int ch = 0; ch < 3; ++ch)
    {
        float w = (float)ch - 1.0; // -1 = Red, 0 = Green, +1 = Blue
        float2 lc = loc + float2(w * len * 0.14 * disp, w * wid * 0.42 * disp);
        float uNorm = abs(lc.x) / len;
        float vNorm = abs(lc.y) / wid;
        float diamondDist = uNorm * 0.80 + pow(vNorm, 1.25) * 0.95 + 0.20 * uNorm * vNorm;
        float shard = pow(saturate(1.0 - diamondDist), 1.85);
        float spine = exp(-vNorm * vNorm * 6.0) * saturate(1.0 - uNorm * 0.94);
        float glint = 0.78 + 0.22 * sin(lc.x * 18.0 - Phase * 3.0 + fi * 2.7);
        float val = (shard * 0.64 + spine * 0.56) * glint * cAmp[i];
        if (ch == 0) { spec.r = max(spec.r, val); }
        else if (ch == 1) { spec.g = max(spec.g, val); }
        else { spec.b = max(spec.b, val); }
    }
}

// Rich translucent jewel spectrum that flares vividly on attacks without ever blowing out into a solid disc.
float whiteCore = min(spec.r, min(spec.g, spec.b));
float3 chroma = max(spec - whiteCore * 0.70, 0.0);
float3 prismRgb = chroma * float3(1.58, 1.28, 1.68) + float3(0.98, 0.99, 1.00) * pow(whiteCore, 1.12) * 0.62;
float3 tint = lerp(float3(1.0, 1.0, 1.0), saturate(Color.rgb * 1.1), 0.14);

float shimmer = 0.88 + 0.12 * sin(Phase * 2.6 + Seed * 17.0);
float3 finalRgb = prismRgb * tint * outerFade * shimmer * Strength * 0.44;
float peak = max(finalRgb.r, max(finalRgb.g, finalRgb.b));
OpacityOut = saturate(peak * 0.76);
return finalRgb;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'material_domain', unreal.MaterialDomain.MD_DEFERRED_DECAL)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        uv = node(material, unreal.MaterialExpressionTextureCoordinate, -680, -240)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -680, -140)
        colour.set_editor_property('parameter_name', 'PrismColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.84, 0.95, 1.0, 1.0))
        strength = scalar(material, 'PrismStrength', 1.0, -680, 0)
        phase = scalar(material, 'PrismPhase', 0.0, -680, 70)
        seed = scalar(material, 'PrismSeed', 0.0, -680, 140)
        yaw = scalar(material, 'PrismYaw', 0.0, -680, 210)
        legs = node(material, unreal.MaterialExpressionVectorParameter, -680, 290)
        legs.set_editor_property('parameter_name', 'PrismLegs')
        legs.set_editor_property('default_value', unreal.LinearColor(0.18, 0.14, -0.18, -0.14))
        arms = node(material, unreal.MaterialExpressionVectorParameter, -680, 420)
        arms.set_editor_property('parameter_name', 'PrismArms')
        arms.set_editor_property('default_value', unreal.LinearColor(0.38, 0.24, -0.38, 0.24))
        arm_meta = node(material, unreal.MaterialExpressionVectorParameter, -680, 550)
        arm_meta.set_editor_property('parameter_name', 'PrismArmMeta')
        arm_meta.set_editor_property('default_value', unreal.LinearColor(0.6, 0.0, -0.6, 0.0))
        torso = node(material, unreal.MaterialExpressionVectorParameter, -680, 680)
        torso.set_editor_property('parameter_name', 'PrismTorso')
        torso.set_editor_property('default_value', unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        caustics = node(material, unreal.MaterialExpressionCustom, -220, 140)
        quiet(caustics, 'description', 'Diamond prism ground caustics')
        quiet(caustics, 'code', caustic_code)
        quiet(caustics, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        extra = unreal.CustomOutput()
        extra.set_editor_property('output_name', 'OpacityOut')
        extra.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        caustics.set_editor_property('additional_outputs', [extra])
        in_map = [('UV', uv, ''), ('Color', colour, ''), ('Strength', strength, ''),
                  ('Phase', phase, ''), ('Seed', seed, ''), ('Yaw', yaw, ''),
                  ('Legs', legs, 'RGBA'), ('Arms', arms, 'RGBA'),
                  ('ArmMeta', arm_meta, 'RGBA'), ('Torso', torso, 'RGBA')]
        pins = []
        for name, _, _ in in_map:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        caustics.set_editor_property('inputs', pins)
        for name, src, out_pin in in_map:
            wire(src, out_pin, caustics, name)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 80, 100)
        wire(caustics, '', exposure, 'LightValueInput')
        if not edit.connect_material_property(caustics, '', unreal.MaterialProperty.MP_BASE_COLOR):
            raise RuntimeError('Failed prism caustics base color connection')
        if not edit.connect_material_property(exposure, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed prism caustics emissive connection')
        if not edit.connect_material_property(caustics, 'OpacityOut', unreal.MaterialProperty.MP_OPACITY):
            raise RuntimeError('Failed prism caustics opacity connection')
    if graph.errors:
        raise RuntimeError('Prism caustics material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreaturePrismCaustics')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_PRISM_CAUSTICS_READY ' + material.get_path_name())


def build_stone_dust():
    """M_CreatureStoneDust: feathery dry granite-flour wisps shedding off floating construct undersides
    (fx-7 bindings, AcCreaturePilotBindings). Samples Unreal's 3D Perlin-Worley volumetric cloud textures
    with wide soft ramps so dust breaks into organic billows with neither circular-billboard edges nor
    grid-noise camo patches; falling mineral grit is rendered as real 3D cleaved rock crumbs."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureStoneDust')
    if material is None:
        material = tools.create_asset('M_CreatureStoneDust', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    shape_vol = unreal.load_asset('/Engine/EngineSky/VolumetricClouds/T_VolumeNoiseShape64')
    erode_vol = unreal.load_asset('/Engine/EngineSky/VolumetricClouds/T_VolumeNoiseErosion32')
    if shape_vol is None or erode_vol is None:
        raise RuntimeError('Missing Engine volumetric cloud noise textures for M_CreatureStoneDust')
    opacity_code = r'''
float NdotV = saturate(dot(normalize(NormalWS), normalize(ToEye)));
float d = 1.0 - NdotV;
float Contact = saturate((SceneDepth - PixelDepth) / 14.0);
float3 SeedOff = float3(Seed * 3.71, Seed * 2.13, Seed * 5.29);
float3 WNorm = AnchoredPos / 512.0;
float3 Drift = float3(0.0, 0.0, Clock * 0.08 + Life * 0.22);
float4 Shape = ShapeVol.SampleLevel(ShapeVolSampler, WNorm * 9.0 + Drift + SeedOff, 0.0);
float3 Warp = (Shape.rgb - 0.5) * 0.34;
float4 Erode = ErodeVol.SampleLevel(ErodeVolSampler, WNorm * 27.0 + Warp + Drift * 1.35 + SeedOff * 1.7, 0.0);
float Cloud = Shape.r * 0.52 + Shape.g * 0.28 + Erode.r * 0.20;
float Fine = Erode.r * 0.50 + Erode.g * 0.32 + Erode.b * 0.18;
// Wide feathery transitions (never steep thresholds, never a flat solid center disc).
float Edge = 1.0 - smoothstep(0.06, 0.94, d + (Cloud - 0.5) * 0.72);
float Wisps = smoothstep(0.18 + Life * 0.34, 0.84 + Life * 0.12, Cloud * 0.62 + Fine * 0.38);
float Thick = Edge * Wisps;
return saturate(Thick * Opacity * Contact);
'''
    color_code = r'''
float Tone = 0.80 + 0.20 * frac(Seed * 19.73);
float TopShade = 0.76 + 0.32 * saturate(normalize(NormalWS).z * 0.5 + 0.5);
return Color.rgb * Tone * TopShade;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
        quiet(material, 'two_sided', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -640, -160)
        colour.set_editor_property('parameter_name', 'DustColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.48, 0.44, 0.38, 1.0))
        import precision_field
        normal_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -820, -20)
        anchored_pos = precision_field.add_tile_anchored_position_cm(
            lambda cls, x, y: node(material, cls, x, y), WORLD_MPC, 512.0, -640, -80)
        shape_tex = node(material, unreal.MaterialExpressionTextureObject, -820, 500)
        shape_tex.set_editor_property('texture', shape_vol)
        shape_tex.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        erode_tex = node(material, unreal.MaterialExpressionTextureObject, -820, 620)
        erode_tex.set_editor_property('texture', erode_vol)
        erode_tex.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        def inst(index, y):
            expr = node(material, unreal.MaterialExpressionPerInstanceCustomData, -640, y)
            expr.set_editor_property('data_index', index)
            return expr
        life = inst(0, 140)
        seed = inst(1, 200)
        opacity_in = inst(2, 260)
        base_col = custom(material, 'Stone dust tint', color_code, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                          {'Color': (colour, ''), 'NormalWS': normal_ws, 'Seed': seed},
                          -240, -120)
        alpha_out = custom(material, 'Stone dust cloud', opacity_code, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                           {'NormalWS': normal_ws, 'AnchoredPos': anchored_pos,
                            'ToEye': node(material, unreal.MaterialExpressionCameraVectorWS, -640, 60),
                            'Clock': node(material, unreal.MaterialExpressionTime, -640, 100),
                            'Life': life, 'Seed': seed, 'Opacity': opacity_in,
                            'SceneDepth': node(material, unreal.MaterialExpressionSceneDepth, -640, 390),
                            'PixelDepth': node(material, unreal.MaterialExpressionPixelDepth, -640, 450),
                            'ShapeVol': shape_tex, 'ErodeVol': erode_tex},
                           -240, 180)
        roughness = node(material, unreal.MaterialExpressionConstant, -240, 360)
        roughness.set_editor_property('r', 0.96)
        specular = node(material, unreal.MaterialExpressionConstant, -240, 430)
        specular.set_editor_property('r', 0.14)
        for source, prop in ((base_col, unreal.MaterialProperty.MP_BASE_COLOR),
                             (alpha_out, unreal.MaterialProperty.MP_OPACITY),
                             (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed stone dust connection')
    if graph.errors:
        raise RuntimeError('Stone dust material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureStoneDust')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_STONE_DUST_READY ' + material.get_path_name())


def build_stone_chip():
    """M_CreatureStoneChip: high-contrast fractured granite mineral grain and 3D procedural bump relief on the
    craggy cleaved rock shard mesh (fx-7 bindings, AcCreaturePilotBindings). Local 3D coordinates are packed into
    VertexColor.rgb so grain and micro-bump stay seamless and rigid as each shard tumbles."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    material = unreal.load_asset(ROOT + '/M_CreatureStoneChip')
    if material is None:
        material = tools.create_asset('M_CreatureStoneChip', ROOT, unreal.Material, unreal.MaterialFactoryNew())
    granite_code = r'''
struct RockNoise
{
    float Hash(float3 p)
    {
        return frac(sin(dot(p, float3(127.1, 311.7, 74.7))) * 43758.5453);
    }
    float Noise(float3 p)
    {
        float3 i = floor(p);
        float3 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = Hash(i + float3(0, 0, 0));
        float n100 = Hash(i + float3(1, 0, 0));
        float n010 = Hash(i + float3(0, 1, 0));
        float n110 = Hash(i + float3(1, 1, 0));
        float n001 = Hash(i + float3(0, 0, 1));
        float n101 = Hash(i + float3(1, 0, 1));
        float n011 = Hash(i + float3(0, 1, 1));
        float n111 = Hash(i + float3(1, 1, 1));
        float nx00 = lerp(n000, n100, f.x);
        float nx10 = lerp(n010, n110, f.x);
        float nx01 = lerp(n001, n101, f.x);
        float nx11 = lerp(n011, n111, f.x);
        return lerp(lerp(nx00, nx10, f.y), lerp(nx01, nx11, f.y), f.z);
    }
};
RockNoise n;
float3 P = (LocalPos * 2.0 - 1.0) * 14.0 + float3(Seed * 23.0, Seed * 41.0, Seed * 17.0);
float Macro = n.Noise(P * 0.55);
float Mid = n.Noise(P * 1.8 + 5.1);
float Fine = n.Noise(P * 4.8 + 11.7);
float Grit = n.Noise(P * 12.0 + 2.3);
float Fbm = Macro * 0.34 + Mid * 0.30 + Fine * 0.24 + Grit * 0.12;
// High-contrast dark charcoal-obsidian granite + crisp pale quartz/feldspar mineral flecks matching the main boulders.
float Crack = smoothstep(0.20, 0.03, abs(Macro - 0.5) * 1.45 + abs(Mid - 0.5) * 0.65);
float Biotite = smoothstep(0.44, 0.12, Fine * 0.60 + Grit * 0.40);
float QuartzSpeck = smoothstep(0.70, 0.86, Grit * 0.56 + Fine * 0.44);
float MicroVein = smoothstep(0.06, 0.01, abs(Mid - 0.52 + (Fine - 0.5) * 0.25)) * smoothstep(0.45, 0.75, Macro);
float Shade = lerp(0.14, 0.96, pow(Fbm, 1.35)) * (1.0 - Biotite * 0.68) * (1.0 - Crack * 0.76);
float3 Base = Color.rgb * Shade;
float3 Mineral = float3(0.42, 0.40, 0.37);
float3 Rgb = lerp(Base, Mineral, saturate(QuartzSpeck * 0.62 + MicroVein * 0.55));
float Rough = lerp(0.92, 0.30, saturate(QuartzSpeck * 0.85 + MicroVein * 0.75 + smoothstep(0.64, 0.88, Fine) * 0.28));
Rough = lerp(Rough, 0.96, Crack);
return float4(Rgb, Rough);
'''
    bounce_code = r'''
float3 CoreVec = float3(CoreX, CoreY, CoreZ);
float Intensity = length(CoreVec);
if (Intensity < 0.001) { return float3(0.0, 0.0, 0.0); }
float3 CoreDir = CoreVec / Intensity;
// Strictly illuminate ONLY the inner/core-facing fractured planes in pure arcane gold (never molten red-orange).
float Facing = saturate(dot(normalize(LocalNormal), CoreDir));
float Rim = pow(1.0 - saturate(dot(normalize(NormalWS), normalize(ToEye))), 2.2);
float Bounce = (pow(Facing, 2.8) * 0.78 + pow(Facing, 1.8) * Rim * 0.45) * Intensity;
float3 HotEdge = saturate(GlowColor.rgb * 1.25 + float3(0.40, 0.36, 0.26));
float3 SoftGold = float3(GlowColor.r * 0.72, GlowColor.g * 0.58, GlowColor.b * 0.24);
float3 Rgb = lerp(SoftGold, GlowColor.rgb, saturate(Facing * 1.15));
Rgb = lerp(Rgb, HotEdge, saturate(pow(Facing, 3.0) * 0.65 + Rim * Facing * 0.40));
return Rgb * Bounce;
'''
    bump_code = r'''
struct BumpNoise
{
    float Hash(float3 p)
    {
        return frac(sin(dot(p, float3(127.1, 311.7, 74.7))) * 43758.5453);
    }
    float Noise(float3 p)
    {
        float3 i = floor(p);
        float3 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = Hash(i + float3(0, 0, 0));
        float n100 = Hash(i + float3(1, 0, 0));
        float n010 = Hash(i + float3(0, 1, 0));
        float n110 = Hash(i + float3(1, 1, 0));
        float n001 = Hash(i + float3(0, 0, 1));
        float n101 = Hash(i + float3(1, 0, 1));
        float n011 = Hash(i + float3(0, 1, 1));
        float n111 = Hash(i + float3(1, 1, 1));
        float nx00 = lerp(n000, n100, f.x);
        float nx10 = lerp(n010, n110, f.x);
        float nx01 = lerp(n001, n101, f.x);
        float nx11 = lerp(n011, n111, f.x);
        return lerp(lerp(nx00, nx10, f.y), lerp(nx01, nx11, f.y), f.z);
    }
    float H(float3 p)
    {
        return Noise(p) * 0.55 + Noise(p * 2.5 + 4.3) * 0.30 + Noise(p * 6.0 + 9.1) * 0.15;
    }
};
BumpNoise n;
float3 P = (LocalPos * 2.0 - 1.0) * 13.0 + float3(Seed * 23.0, Seed * 41.0, Seed * 17.0);
float E = 0.08;
float H0 = n.H(P);
float3 Grad = float3(n.H(P + float3(E, 0, 0)) - H0, n.H(P + float3(0, E, 0)) - H0, n.H(P + float3(0, 0, E)) - H0) / E;
return Grad * 0.48;
'''
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_OPAQUE)
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        colour = node(material, unreal.MaterialExpressionVectorParameter, -640, -140)
        colour.set_editor_property('parameter_name', 'PebbleColour')
        colour.set_editor_property('default_value', unreal.LinearColor(0.12, 0.11, 0.10, 1.0))
        glow_col = node(material, unreal.MaterialExpressionVectorParameter, -640, -320)
        glow_col.set_editor_property('parameter_name', 'CoreGlowColour')
        glow_col.set_editor_property('default_value', unreal.LinearColor(0.96, 0.60, 0.12, 1.0))
        vcol = node(material, unreal.MaterialExpressionVertexColor, -640, 40)
        def inst(index, y):
            expr = node(material, unreal.MaterialExpressionPerInstanceCustomData, -640, y)
            expr.set_editor_property('data_index', index)
            return expr
        seed = inst(0, 160)
        core_x = inst(1, 220)
        core_y = inst(2, 280)
        core_z = inst(3, 340)
        rock = custom(material, 'Granite chip 3D grain', granite_code, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                      {'Color': (colour, ''), 'LocalPos': (vcol, ''), 'Seed': seed}, -280, -40)
        rgb = node(material, unreal.MaterialExpressionComponentMask, -40, -80)
        for ch in 'rgba':
            rgb.set_editor_property(ch, ch != 'a')
        wire(rock, '', rgb, '')
        rough = node(material, unreal.MaterialExpressionComponentMask, -40, 40)
        for ch in 'rgba':
            rough.set_editor_property(ch, ch == 'a')
        wire(rock, '', rough, '')
        bump_local = custom(material, 'Granite chip 3D bump', bump_code, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                            {'LocalPos': (vcol, ''), 'Seed': seed}, -340, 420)
        bump_ws = node(material, unreal.MaterialExpressionTransform, -140, 420)
        bump_ws.set_editor_property('transform_source_type',
                                    unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        bump_ws.set_editor_property('transform_type',
                                    unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        wire(bump_local, '', bump_ws, '')
        nrm_ws = node(material, unreal.MaterialExpressionVertexNormalWS, -340, 540)
        nrm_add = node(material, unreal.MaterialExpressionAdd, 40, 460)
        wire(nrm_ws, '', nrm_add, 'A')
        wire(bump_ws, '', nrm_add, 'B')
        nrm_out = node(material, unreal.MaterialExpressionNormalize, 180, 460)
        wire(nrm_add, '', nrm_out, '')
        nrm_local = node(material, unreal.MaterialExpressionTransform, 320, 460)
        nrm_local.set_editor_property('transform_source_type',
                                      unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        nrm_local.set_editor_property('transform_type',
                                      unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        wire(nrm_out, '', nrm_local, '')
        to_eye = node(material, unreal.MaterialExpressionCameraVectorWS, -340, 620)
        bounce = custom(material, 'Granite chip core bounce', bounce_code, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                        {'GlowColor': (glow_col, ''), 'LocalNormal': nrm_local, 'NormalWS': nrm_out, 'ToEye': to_eye,
                         'CoreX': core_x, 'CoreY': core_y, 'CoreZ': core_z}, 480, 260)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 680, 260)
        wire(bounce, '', exposure, 'LightValueInput')
        specular = node(material, unreal.MaterialExpressionConstant, -40, 160)
        specular.set_editor_property('r', 0.54)
        for source, prop in ((rgb, unreal.MaterialProperty.MP_BASE_COLOR),
                             (rough, unreal.MaterialProperty.MP_ROUGHNESS),
                             (specular, unreal.MaterialProperty.MP_SPECULAR),
                             (nrm_out, unreal.MaterialProperty.MP_NORMAL),
                             (exposure, unreal.MaterialProperty.MP_EMISSIVE_COLOR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed stone chip connection')
    if graph.errors:
        raise RuntimeError('Stone chip material compile failed: ' + str(graph.errors))
    import material_weather_intent
    material_weather_intent.exempt(material, 'character')
    material_weather_intent.require(material, ROOT + '/M_CreatureStoneChip')
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_STONE_CHIP_READY ' + material.get_path_name())


# Optional dead-corpse eye-socket darkening (for static creature corpses that share M_CreaturePilotPbr and the
# living creature's textures verbatim without shipping a second texture set). Off (DeadEyeDarken 0) everywhere else.
DEAD_EYE_BASE = """[branch] if (Darken <= 0.001) return Base;
float2 d1 = (Uv - Rect1.xy) / max(Rect1.zw, 1e-4);
float2 d2 = (Uv - Rect2.xy) / max(Rect2.zw, 1e-4);
float m = max(1.0 - smoothstep(0.45, 1.0, dot(d1, d1)), 1.0 - smoothstep(0.45, 1.0, dot(d2, d2)));
return lerp(Base, float3(0.012, 0.010, 0.008), m * saturate(Darken));"""

DEAD_EYE_ROUGH = """[branch] if (Darken <= 0.001) return Rough;
float2 d1 = (Uv - Rect1.xy) / max(Rect1.zw, 1e-4);
float2 d2 = (Uv - Rect2.xy) / max(Rect2.zw, 1e-4);
float m = max(1.0 - smoothstep(0.45, 1.0, dot(d1, d1)), 1.0 - smoothstep(0.45, 1.0, dot(d2, d2)));
return lerp(Rough, 0.96, m * saturate(Darken));"""


def dead_eye_sockets(material, base, roughness, coordinates):
    """Darken painted glowing eyes into hollow matte sockets when DeadEyeDarken > 0; zero cost when 0."""
    darken = scalar(material, 'DeadEyeDarken', 0.0, 260, 2800)
    rect1 = node(material, unreal.MaterialExpressionVectorParameter, 260, 2880)
    rect1.set_editor_property('parameter_name', 'DeadEyeRect1')
    rect1.set_editor_property('default_value', unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    rect2 = node(material, unreal.MaterialExpressionVectorParameter, 260, 2980)
    rect2.set_editor_property('parameter_name', 'DeadEyeRect2')
    rect2.set_editor_property('default_value', unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    eye_base = custom(material, 'DeadEyeBase', DEAD_EYE_BASE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                      {'Base': base, 'Uv': coordinates, 'Darken': darken, 'Rect1': (rect1, 'RGBA'),
                       'Rect2': (rect2, 'RGBA')}, 520, 2840)
    eye_rough = custom(material, 'DeadEyeRough', DEAD_EYE_ROUGH, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                       {'Rough': roughness, 'Uv': coordinates, 'Darken': darken, 'Rect1': (rect1, 'RGBA'),
                        'Rect2': (rect2, 'RGBA')}, 520, 2960)
    return eye_base, eye_rough


def build():
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    neutral = neutral_data_texture()
    name = 'M_CreaturePilotPbr'
    material = unreal.load_asset(ROOT + '/' + name)
    if material is None:
        material = tools.create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    # One batch: the graph compiles once, complete, when it ends (#2547).
    with batch(material) as graph:
        clear_expressions(material)
        # Retain the approved runtime master's two-sided coverage. This payload's
        # winding cannot support a switch to back-face culling during material polish.
        quiet(material, 'two_sided', True)
        quiet(material, 'tangent_space_normal', False)
        samples, facing, coordinates, colour = authored_pbr_graph(material, neutral)
        pre_pos = interpolated(material, unreal.MaterialExpressionPreSkinnedPosition, -420, 2000)
        pre_nrm = interpolated(material, unreal.MaterialExpressionPreSkinnedNormal, -420, 2060)
        colour, face_inputs = face(material, colour, coordinates)
        mail_base, mail_normal, mail_roughness, mail_metallic = mail(material, samples, facing, colour, pre_pos, pre_nrm)
        mask = region_mask(material, coordinates)
        tinted, marks_glow = markings(material, region_tints(material, mail_base, mask, base_output=''), colour, mask,
                                      coordinates)
        final_base, final_normal, final_roughness, final_specular = predator_surface(
            material, tinted, mail_normal, mail_roughness, coordinates, pre_pos)
        final_base, final_roughness = dead_eye_sockets(material, final_base, final_roughness, coordinates)
        reflecting = metal_reflection(material, final_base, mail_metallic, final_roughness, final_normal)
        if not edit.connect_material_property(reflecting, '', unreal.MaterialProperty.MP_BASE_COLOR):
            raise RuntimeError('Failed base colour connection')
        for source, prop in ((final_roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (mail_metallic, unreal.MaterialProperty.MP_METALLIC),
                             (final_specular, unreal.MaterialProperty.MP_SPECULAR)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed material property: ' + str(prop))
        if not edit.connect_material_property(final_normal, '', unreal.MaterialProperty.MP_NORMAL):
            raise RuntimeError('Failed tangent normal connection')
        if not edit.connect_material_property(ambient_occlusion(material, samples['Occlusion']), '',
                                              unreal.MaterialProperty.MP_AMBIENT_OCCLUSION):
            raise RuntimeError('Failed ambient occlusion connection')
        glow = node(material, unreal.MaterialExpressionAdd, 440, 1000)
        wire(emissive(material, colour, face_inputs, pre_pos), '', glow, 'A')
        wire(occupant_ambient(material, final_base), '', glow, 'B')
        lit = node(material, unreal.MaterialExpressionAdd, 600, 1060)
        wire(glow, '', lit, 'A')
        wire(marks_glow, '', lit, 'B')
        if not edit.connect_material_property(lit, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed emissive connection')
        wpo_total = node(material, unreal.MaterialExpressionAdd, 440, 1750)
        wire(fur_wind(material), '', wpo_total, 'A')
        wire(magma_heave(material, coordinates), '', wpo_total, 'B')
        if not edit.connect_material_property(wpo_total, '',
                                              unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Failed world position offset connection')
        quiet(material, 'used_with_skeletal_mesh', True)
    if graph.errors:
        raise RuntimeError('Creature material compile failed: ' + str(graph.errors))
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_PBR_MASTER_READY ' + material.get_path_name())


def build_dissolve():
    """M_CreaturePilotPbrDissolve: the shipped M_CreaturePilotPbr duplicated, made masked, with coverage =
    1 - AcDissolve driving the shared temporal dither (surface_weather_graph.build_dissolve_dither). The mirror's
    fades (a translucent weapon's steady translucency, the camera and portal fades) swap a Remastered item's or
    creature's slots to it and keep its textures and weather (issue #3462). It copies the saved master rather
    than rebuilding its graph, so it carries the master exactly as it ships; rebuild it after the master changes."""
    edit = unreal.MaterialEditingLibrary
    source = ROOT + '/M_CreaturePilotPbr'
    target = ROOT + '/M_CreaturePilotPbrDissolve'
    if unreal.EditorAssetLibrary.does_asset_exist(target):
        unreal.EditorAssetLibrary.delete_asset(target)
    material = unreal.EditorAssetLibrary.duplicate_asset(source, target)
    if material is None:
        raise RuntimeError('Could not duplicate ' + source)
    with batch(material) as graph:
        fade = scalar(material, 'AcDissolve', 0.0, 200, 1400)
        keep = node(material, unreal.MaterialExpressionOneMinus, 360, 1400)
        wire(fade, '', keep, '')
        mask = surface_weather_graph.build_dissolve_dither(material, keep, x=560, y=1400)
        if not edit.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK):
            raise RuntimeError('Failed dissolve mask connection')
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(material, 'opacity_mask_clip_value', 0.333)
        quiet(material, 'used_with_static_mesh', True)
        quiet(material, 'used_with_skeletal_mesh', True)
    if graph.errors:
        raise RuntimeError('Creature dissolve material compile failed: ' + str(graph.errors))
    # The weather intent is package metadata, which a duplicate does not carry: take the master's (character).
    import material_weather_intent
    declared = material_weather_intent.exemption(unreal.load_asset(source))
    if declared.startswith('Exempt:'):
        material_weather_intent.exempt(material, declared[len('Exempt:'):])
    material_weather_intent.require(material, target)
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_PBR_DISSOLVE_READY ' + material.get_path_name())
    # Its front-surface translucent twin, for steady translucency and the close-camera fade (#4750).
    import front_surface_twin
    front_surface_twin.build(target)


# The see-through body's coverage: 1 - Translucency where this pixel is the body's nearest surface. The body writes
# its own nearest depth to custom depth (the pilot sets bRenderCustomDepth while it draws; the twin allows translucent
# custom depth writes), so a farther layer of it (the back of a robe, the far sleeve) draws nothing rather than
# showing through and sorting wrongly. Custom depth is shared by every see-through body: where the nearest custom depth
# lies in front of this body's bounding sphere it is another creature's, and this body draws there (two whose bounds
# overlap can still clip each other at the overlap). The bias scales with distance for depth precision.
# Shared 2-bounce analytical brilliant-cut diamond optical ray-tracer (inline per Custom node):
# Intersects 4 non-orthogonal oblique crystal plane families across the Snell-refracted interior point
# (PrePos + T * ParallaxDepth) to carve each flat outer shard into crisp, straight-edged polygonal sub-facets
# (triangles, kites, trapezoids). ZERO facets are statically painted dark, bright, or colored: every cell
# simply assigns a Tolkowsky-angled internal pavilion mirror pair (Back1, Back2) transformed rigidly into world
# space with the shard's own skinned tangent frame (TAxis, BAxis, N). The double-TIR bounced ray R2 then samples
# a live world-space sky/sun/horizon/ground/viewer-obstruction environment independently for R, G, and B
# (IOR 2.24 / 2.42 / 2.62). Every dark facet, white flash, and spectral prism glint therefore reacts live to
# camera orbit, limb rotation, and lighting direction just like a real cut diamond.
_DIAMOND_CELL_FN = """struct DiamondOptics {
    // Evaluates the live world-space optical environment seen along a doubly-reflected internal ray R2.
    // Returns scalar radiance: low (~0.10-0.22) when R2 points at dark ground or viewer head-obstruction,
    // crisp silver (~0.45-0.75) for open sky, and bright white/sparkle (1.0-3.5+) for sun & bright sky lobes.
    float SampleEnv(float3 Dir, float3 Sun, float3 V) {
        float SkyMask = smoothstep(-0.07, 0.07, Dir.z);
        // Ground reflection below horizon (cool translucent crystal shadow, never dead black paint).
        float Ground = 0.14 + 0.10 * saturate(Dir.z + 1.0);
        // Open sky dome: luminous bright horizon stepping into deeper zenith blue.
        float SkyGrad = 0.44 + 0.28 * pow(saturate(1.0 - max(Dir.z, 0.0)), 1.6);

        // Structured upper-sky light patches anchored to Sun azimuth so bright/mid facets dance as view moves.
        float3 SunH = Sun + V;
        SunH = SunH * rsqrt(max(dot(SunH, SunH), 1e-6));
        float3 SkyPatchA = normalize(float3(-Sun.y,  Sun.x, 0.68));
        float3 SkyPatchB = normalize(float3( Sun.y, -Sun.x, 0.50));
        float3 SkyBack   = normalize(float3(-Sun.x, -Sun.y, 0.42));

        float dSun  = saturate(dot(Dir, Sun));
        float dHalf = saturate(dot(Dir, SunH));
        float dA    = saturate(dot(Dir, SkyPatchA));
        float dB    = saturate(dot(Dir, SkyPatchB));
        float dBack = saturate(dot(Dir, SkyBack));

        float SunLobe =
            ((dSun  > 1e-4) ? pow(dSun,  14.0) * 1.15 : 0.0) +
            ((dSun  > 1e-4) ? pow(dSun,  42.0) * 2.45 : 0.0) +
            ((dHalf > 1e-4) ? pow(dHalf, 14.0) * 0.88 : 0.0);
        float SkyLobes =
            ((dA    > 1e-4) ? pow(dA,    10.0) * 0.64 : 0.0) +
            ((dB    > 1e-4) ? pow(dB,    12.0) * 0.48 : 0.0) +
            ((dBack > 1e-4) ? pow(dBack, 10.0) * 0.42 : 0.0);

        float Env = lerp(Ground, SkyGrad + SkyLobes, SkyMask) + SunLobe;
        // Real gemological head-obstruction contrast: rays bouncing straight back toward the viewer silhouette
        // drop crisply into dark contrast, then snap bright white the instant the camera or limb turns!
        float Obstruction = smoothstep(0.75, 0.92, saturate(dot(Dir, V)));
        Env *= (1.0 - Obstruction * 0.76);
        return Env;
    }

    // Traces one Snell-refracted wavelength through the live shard-anchored pavilion mosaic.
    // Returns (OpticalRadiance, DarkContrastMask, SkyReturn, SeamAA).
    float4 TraceWave(float3 PrePos, float3 T, float3 N, float3 TAxis, float3 BAxis, float3 Sun, float3 V) {
        // 4 oblique non-orthogonal diamond slicing planes with real 3D refractive parallax (24 cm depth).
        float3 Q = PrePos + T * 24.0;
        float u0 = dot(Q, float3( 0.57735,  0.57735,  0.57735)) * (1.0 / 23.0);
        float u1 = dot(Q, float3(-0.57735,  0.57735,  0.57735)) * (1.0 / 20.0);
        float u2 = dot(Q, float3( 0.52573, -0.85065,  0.00000)) * (1.0 / 18.5);
        float u3 = dot(Q, float3( 0.00000,  0.52573, -0.85065)) * (1.0 / 25.5);

        float4 Cell = floor(float4(u0, u1, u2, u3));
        float4 Frc = frac(float4(u0, u1, u2, u3));
        float4 EdgeD = min(Frc, 1.0 - Frc);
        float MinEdge = min(min(EdgeD.x, EdgeD.y), min(EdgeD.z, EdgeD.w));
        float SeamAA = smoothstep(0.0, 0.022, MinEdge);

        // Cell hashes ONLY select internal crystal facet geometry (pavilion angles) -- NEVER static dark/bright paint!
        float H1 = frac(sin(dot(Cell, float4(127.1, 311.7, 74.7, 191.3))) * 43758.5453);
        float H2 = frac(sin(dot(Cell, float4(269.5, 183.3, 246.1, 113.7))) * 43758.5453);

        // 12 Tolkowsky brilliant-cut pavilion normals in shard tangent space (inward normals tilted ~38-50 deg
        // around +N across 8 main + 4 lower-girdle azimuths, rotating rigidly with every skeletal limb!).
        const float3 LocalPavilion[12] = {
            float3( 0.656,  0.000, 0.755),
            float3( 0.464,  0.464, 0.755),
            float3( 0.000,  0.656, 0.755),
            float3(-0.464,  0.464, 0.755),
            float3(-0.656,  0.000, 0.755),
            float3(-0.464, -0.464, 0.755),
            float3( 0.000, -0.656, 0.755),
            float3( 0.464, -0.464, 0.755),
            float3( 0.707,  0.293, 0.643),
            float3(-0.293,  0.707, 0.643),
            float3(-0.707, -0.293, 0.643),
            float3( 0.293, -0.707, 0.643)
        };
        int Idx1 = (int)min(floor(H1 * 12.0), 11.0);
        // Pair each first pavilion bounce with an opposing-side pavilion plane for realistic double-TIR return!
        int Idx2 = (Idx1 + 4 + (int)min(floor(H2 * 5.0), 4.0)) % 12;

        float3 P1 = LocalPavilion[Idx1];
        float3 P2 = LocalPavilion[Idx2];
        float3 Back1 = normalize(P1.x * TAxis + P1.y * BAxis + P1.z * N);
        float3 Back2 = normalize(P2.x * TAxis + P2.y * BAxis + P2.z * N);

        // Two internal bounces off real shard-aligned pavilion planes: R2 moves continuously with N, V, and Sun!
        float3 R1 = reflect(T, Back1);
        float3 R2 = reflect(R1, Back2);

        float Env2 = SampleEnv(R2, Sun, V);
        float Env1 = SampleEnv(R1, Sun, V);
        // Primary double-TIR return plus subtle single-bounce depth cue.
        float Radiance = Env2 * 0.78 + Env1 * 0.22;
        float DarkContrast = smoothstep(0.38, 0.14, Radiance);
        float SkyReturn = saturate(R2.z * 0.5 + 0.5);
        return float4(Radiance, DarkContrast, SkyReturn, SeamAA);
    }
};"""

# Note on FaceSign for inner heart-prism / water-vein back-face culling below:
# tools/creature_pilot/export_authored.py reflects X (-x, y, z) from Blender's right-handed CCW meshes AND reverses
# triangle loop order (reversed(triangle.loops)). Under UE5's left-handed coordinate system with
# FrontCounterClockwise = true (D3D12State.cpp), every outward-facing creature-pilot triangle therefore has CW screen
# winding (dot((v1-v0) x (v2-v0), OutwardNormal) > 0, positive signed volume), so Unreal's TwoSidedSign evaluates to
# -1.0 on outward camera-facing surfaces and +1.0 on inward back faces (the same inverted winding noted in
# surface_weather_graph.visible_side_normal). Checking FaceSign > 0.0 therefore culls the inward back faces while
# keeping camera-facing inner shells cleanly shaded.
_WATER_ENV_FN = """struct WaterOptics {
    // Realistic cold overcast/stormy sky & dark wet-earth reflection for grounded physical water (IOR 1.333):
    // muted steel-slate sky above horizon, dark wet stone/soil below, softened across horizon so
    // curved limbs never catch bright horizontal stripes or fake tropical swimming-pool cyan.
    float3 SampleWaterEnv(float3 Dir, float3 Sun, float DayLift) {
        float SkyMask = smoothstep(-0.14, 0.18, Dir.z);
        float Horizon = exp(-abs(Dir.z) * 2.2) * 0.58;
        float3 Zenith = lerp(float3(0.008, 0.013, 0.022), float3(0.12, 0.25, 0.38), DayLift);
        float3 HorCol = lerp(float3(0.024, 0.032, 0.044), float3(0.36, 0.45, 0.52), DayLift);
        float3 LobeA = normalize(float3(-Sun.y, Sun.x, 0.54));
        float3 LobeB = normalize(float3( Sun.y, -Sun.x, 0.38));
        float Cloud = pow(saturate(dot(Dir, LobeA)), 7.0) * 0.22 + pow(saturate(dot(Dir, LobeB)), 9.0) * 0.15;
        float3 Sky = lerp(Zenith, HorCol, Horizon) + float3(0.56, 0.61, 0.65) * Cloud * DayLift;
        float GroundLift = saturate(Dir.z + 1.0);
        float3 Ground = lerp(
            lerp(float3(0.010, 0.018, 0.026), float3(0.036, 0.048, 0.052), DayLift),
            lerp(float3(0.022, 0.034, 0.046), float3(0.082, 0.098, 0.104), DayLift),
            pow(GroundLift, 1.5)
        );
        return lerp(Ground, Sky, SkyMask);
    }

    // True 3D parallax internal water volume traced along the refracted ray T = refract(-V, N, 1/1.333):
    // strictly constant scales & speeds (NEVER vary scale/speed with PrePos.z, which creates horizontal banding!).
    float2 SampleWaterVolume(float3 PrePos, float3 T, float Time) {
        float3 Q1 = PrePos + T * 12.0;
        float3 Q2 = PrePos + T * 24.0;
        float3 Scale1 = float3(0.095, 0.095, 0.024);
        float3 Scale2 = float3(0.075, 0.075, 0.018);
        float3 C1 = Q1 * Scale1 + float3(sin(Q1.z * 0.036 + Time * 0.72) * 0.46, cos(Q1.z * 0.034 - Time * 0.64) * 0.46, Time * 3.80);
        float Ca1 = abs(sin(C1.x * 2.1 + C1.z * 1.8) + cos(C1.y * 2.3 - C1.z * 1.6)) * 0.5;
        float Web1 = pow(saturate(1.0 - Ca1), 5.0);
        float3 C2 = Q2 * Scale2 + float3(cos(Q2.y * 0.040 - Time * 0.56) * 0.50, sin(Q2.x * 0.038 + Time * 0.58) * 0.50, Time * 2.85);
        float Ca2 = abs(sin(C2.y * 2.4 + C2.z * 1.9) + cos(C2.x * 2.0 + C2.y * 1.7)) * 0.5;
        float Web2 = pow(saturate(1.0 - Ca2), 4.6);
        float CausticWeb = saturate(Web1 * 0.72 + Web2 * 0.46);

        float3 B1 = Q1 * float3(0.20, 0.20, 0.026) + float3(sin(Q1.z * 0.040 + Time * 0.85) * 0.52, cos(Q1.z * 0.040 - Time * 0.78) * 0.52, Time * 5.20);
        float Bub1 = pow(saturate(0.5 + 0.5 * sin(B1.x * 3.2 + sin(B1.y * 2.8 + B1.z * 2.1) * 1.4) * cos(B1.y * 3.5 - B1.z * 2.6)), 2.8);
        float3 B2 = Q2 * float3(0.15, 0.15, 0.020) + float3(-Time * 0.34, Time * 0.28, Time * 3.90);
        float Bub2 = pow(saturate(0.5 + 0.5 * cos(B2.x * 2.9 - B2.z * 2.3) * sin(B2.y * 3.1 + B2.z * 1.9)), 2.5);
        float BubbleStreams = saturate(Bub1 * 0.70 + Bub2 * 0.52);
        return float2(CausticWeb, BubbleStreams);
    }
};"""

# Bind the breaking lip to the inclined sockets. Below them the two
# moving troughs part the central pour from the smaller flanking falls.
_WATER_FRONT = """
float FaceX = PrePos.x - 1.5;
float Arch = abs(FaceX);
float FrontBank = smoothstep(16.0, 32.0, PrePos.y) * (1.0 - smoothstep(23.0, 36.0, Arch));
float CrestZ = 256.0 + 0.43 * Arch - 0.015 * pow(max(Arch - 17.0, 0.0), 2.0)
    + 0.95 * sin(0.32 * FaceX + 1.8 * Time) + 0.58 * sin(0.73 * FaceX - 2.2 * Time);
float BrowLip = FrontBank * (1.0 - smoothstep(0.35, 3.8, abs(PrePos.z - CrestZ)));
float Down = 242.0 - PrePos.z;
float Pour = smoothstep(3.0, 22.0, PrePos.y) * smoothstep(-4.0, 9.0, Down)
    * (1.0 - smoothstep(58.0, 73.0, Down)) * (1.0 - smoothstep(23.0, 35.0, Arch));
float Wash = sin(0.115 * Down - Time * 2.7 + FaceX * 0.15);
float FoldX = abs(FaceX + 2.2 * Wash + 1.2 * sin(0.14 * Down - Time * 1.9));
float Fork = 13.0 - 4.0 * smoothstep(25.0, 65.0, Down);
float Furrow = Pour * (1.0 - smoothstep(1.4, 7.8, abs(FoldX - Fork)));
float Falls = Pour * max(1.0 - smoothstep(1.0, 7.0, FoldX),
    (0.68 + 0.22 * Wash) * (1.0 - smoothstep(0.8, 5.6, abs(FoldX - 1.92 * Fork))));
"""

# The same moving ridges lift the surface, carry its foam and steer the
# finer eddies. Work in bind space so the paths stay put during a swing.
_WATER_CURRENTS = _WATER_FRONT + """
float Run = 268.0 - PrePos.z;
float Side = clamp((PrePos.x - 1.5) / 13.0, -1.0, 1.0);
float Across = abs(PrePos.x - 1.5);
float Back = (1.0 - smoothstep(-10.0, 10.0, PrePos.y)) * (1.0 - smoothstep(39.0, 62.0, Across))
    * smoothstep(177.0, 207.0, PrePos.z) * (1.0 - smoothstep(264.0, 284.0, PrePos.z));
float Shoulder = smoothstep(32.0, 53.0, Across) * (1.0 - smoothstep(87.0, 102.0, Across))
    * smoothstep(171.0, 207.0, PrePos.z) * (1.0 - smoothstep(250.0, 275.0, PrePos.z));
// Split over the back and gather inward again above the waist. The
// outer current rolls across the shoulder and down the upper arm.
float Surge = sin(Run * 0.105 - Time * 2.65 + 1.65 * Side + PrePos.y * 0.068);
float Roll = sin(Run * 0.084 - Time * 2.15 - 2.21 * Side + PrePos.y * 0.103);
float Divide = 8.0 + 20.0 * smoothstep(-6.0, 38.0, Run) - 16.0 * smoothstep(37.0, 86.0, Run);
float BackLine = (Across - Divide - 5.5 * Surge - 3.5 * Roll) / 7.2;
float Over = (Across - 47.0 - 37.0 * smoothstep(-3.0, 72.0, Run) + 6.5 * Roll) / 8.0;
float BackFlow = Back * exp2(-BackLine * BackLine) * (0.72 + 0.28 * Roll);
float ShoulderFlow = Shoulder * exp2(-Over * Over) * (0.67 + 0.33 * Surge);
// A crest travels over the crown, then forks into the two back currents.
// Its leading edge lifts and aerates together. The water behind it clears.
float Cap = smoothstep(255.0, 275.0, PrePos.z) * (1.0 - smoothstep(29.0, 50.0, Across));
float Spill = sin(0.128 * (Run - 0.84 * PrePos.y + 0.56 * Across) - 2.6 * Time + 0.87 * Surge);
float Roller = smoothstep(0.24, 1.0, Spill);
float RollingCrest = max(Cap, BackFlow) * Roller;
float Ridge = saturate(max(BackFlow * 0.66, RollingCrest) + ShoulderFlow);
float Trough = max(Cap, max(Back, Shoulder)) * (1.0 - Ridge);
"""

# Carry one broad swell down each stretch of uninterrupted water. Use its
# phase for both the silhouette and the clear surface between breakers.
_WATER_SWELLS = """
float LimbX = abs(PrePos.x - 1.5);
float Outside = smoothstep(53.0, 68.0, LimbX);
float BankHeight = PrePos.z + 6.5 * sin(PrePos.x * 0.107 - PrePos.y * 0.082 + Time * 1.32);
float UpperArm = Outside * smoothstep(153.0, 179.0, BankHeight) * (1.0 - smoothstep(204.0, 229.0, BankHeight));
float Palm = Outside * smoothstep(86.0, 102.0, PrePos.z) * (1.0 - smoothstep(112.0, 129.0, PrePos.z));
float Thigh = (1.0 - Outside) * smoothstep(73.0, 90.0, BankHeight) * (1.0 - smoothstep(104.0, 116.0, BankHeight));
float Reservoir = max(UpperArm, max(Palm, Thigh));
float SurgePhase = PrePos.z * 0.102 + Time * 3.0 + PrePos.x * 0.033 + PrePos.y * 0.028;
float Swell = sin(SurgePhase + 0.45 * sin(0.074 * PrePos.x - 0.06 * PrePos.y + Time * 1.6));
float Quiet = Reservoir * (0.48 + 0.52 * smoothstep(-0.88, 0.46, Swell));
"""

# Use the same moving edge for displacement, opacity and refraction.
_WATER_RUNOFF = """
float LegAxis = 39.0 - 0.126 * PrePos.z + 1.6 * sin(0.0235 * PrePos.z);
float LegOffset = abs(PrePos.x - 0.6) - LegAxis;
float Knee = smoothstep(35.0, 57.0, BankHeight) * (1.0 - smoothstep(77.0, 99.0, BankHeight))
    * (1.0 - smoothstep(18.0, 24.0, abs(LegOffset)));
// A crest travels down one flank, drawing a narrow wake behind it.
float Flank = Knee * smoothstep(3.0, 12.0, abs(LegOffset));
float Drain = Flank * smoothstep(-0.55, 0.72, -sin(SurgePhase + 0.083 * LegOffset));
// A passing swell fills the palm. In its wake the gaps between
// wandering streams reach back up into the hand, then close again.
float Outlet = Outside * (1.0 - smoothstep(91.0, 119.0, PrePos.z));
float Meander = sin(PrePos.z * 0.079 + Time * 2.2 + PrePos.x * 0.089);
float Runnel = sin((LimbX - 89.0) * 0.49 + PrePos.y * 0.13 + 1.08 * Meander);
float Release = Outlet * (1.0 - smoothstep(-0.86, 0.72, Swell));
float Split = Release * (1.0 - smoothstep(-0.72, 0.21, Runnel));
"""

# Dual-phase curl-advected surface-tension liquid turbulence (ZERO conveyor-belt linear texture scrolling!).
# Eddies boil, crest into crisp lacy whitewater on moving surface-tension swells, shear and reform organically.
WATER_WEB = """
Slope = float3(0, 0, 0);
[branch] if (WaterOptical <= 0.001 || Mask.b > 0.5) {
    return float4(0, 0, 0, 0);
}

// Bind-space triplanar projection stays continuous over UV seams.
float3 Plane = abs(cross(ddx(PrePos), ddy(PrePos)));
float3 W = Plane * Plane;
W /= max(W.x + W.y + W.z, 1e-12);

// Dual-phase flow-advected curl turbulence: each half-cycle advects water locally (~26 cm) with swirling
// eddies and gravity pull, then blends cleanly out at zero weight so the surface CHURNS instead of scrolling!
float CycleRate = 0.31;
float Ph0 = frac(Time * CycleRate);
float Ph1 = frac(Time * CycleRate + 0.5);
float PhBlend = abs(2.0 * Ph0 - 1.0);
float3 Curl = float3(
    sin(PrePos.y * 0.075 + PrePos.z * 0.058 + Time * 0.92) * cos(PrePos.x * 0.068 - Time * 0.74),
    cos(PrePos.x * 0.075 - PrePos.z * 0.056 + Time * 0.84) * sin(PrePos.y * 0.066 + Time * 0.68),
    sin(PrePos.x * 0.064 - PrePos.y * 0.068 + Time * 0.78) * 0.48
);
""" + _WATER_CURRENTS + """
float3 Advect = float3(Curl.x * 16.0, Curl.y * 16.0, 26.0 + Curl.z * 14.0);
Advect.yz += float2(22.0, -19.0) * Cap;
Advect.x -= Side * (BackFlow * (14.0 - 24.0 * smoothstep(24.0, 58.0, Run)) + ShoulderFlow * 15.0);
float3 CrossFlow = float3(sin(0.18 * PrePos.z + Curl.x + Time), cos(0.16 * PrePos.z - Curl.y + Time), 0.0);
float3 P0 = PrePos + Advect * Ph0 + CrossFlow * 1.45;
float3 P1 = PrePos + Advect * Ph1 + CrossFlow * 1.45 + float3(17.3, -11.7, 23.1);

float XSpanA = 24.0;
float ZSpanA = 76.0;
float XSpanB = 13.5;
float ZSpanB = 30.0;
float2 A0x = P0.yz / float2(XSpanA, ZSpanA);
float2 A0y = P0.zx / float2(ZSpanA, XSpanA);
float2 A0z = P0.xy / float2(24.0, 24.0);
float2 A1x = P1.yz / float2(XSpanA, ZSpanA);
float2 A1y = P1.zx / float2(ZSpanA, XSpanA);
float2 A1z = P1.xy / float2(24.0, 24.0);

float4 X0 = WebMap.SampleGrad(WebMapSampler, A0x, ddx(A0x), ddy(A0x));
float4 Y0 = WebMap.SampleGrad(WebMapSampler, A0y, ddx(A0y), ddy(A0y));
float4 Z0 = WebMap.SampleGrad(WebMapSampler, A0z, ddx(A0z), ddy(A0z));
float4 X1 = WebMap.SampleGrad(WebMapSampler, A1x, ddx(A1x), ddy(A1x));
float4 Y1 = WebMap.SampleGrad(WebMapSampler, A1y, ddx(A1y), ddy(A1y));
float4 Z1 = WebMap.SampleGrad(WebMapSampler, A1z, ddx(A1z), ddy(A1z));

float4 X = lerp(X0, X1, PhBlend);
float4 Y = lerp(Y0, Y1, PhBlend);
float4 Z = lerp(Z0, Z1, PhBlend);
float2 A = X.rg * W.x + Y.rg * W.y + Z.rg * W.z;

float3 Q0 = PrePos + Advect * (Ph0 * 1.35) + float3(7.1, 13.4, -5.2);
float3 Q1 = PrePos + Advect * (Ph1 * 1.35) + float3(-19.2, 8.7, 14.9);
float2 B0x = Q0.zy / float2(ZSpanB, XSpanB);
float2 B0y = Q0.xz / float2(XSpanB, ZSpanB);
float2 B0z = Q0.yx / float2(15.0, 15.0);
float2 B1x = Q1.zy / float2(ZSpanB, XSpanB);
float2 B1y = Q1.xz / float2(XSpanB, ZSpanB);
float2 B1z = Q1.yx / float2(15.0, 15.0);
float2 B0 = WebMap.SampleGrad(WebMapSampler, B0x, ddx(B0x), ddy(B0x)).rg * W.x
          + WebMap.SampleGrad(WebMapSampler, B0y, ddx(B0y), ddy(B0y)).rg * W.y
          + WebMap.SampleGrad(WebMapSampler, B0z, ddx(B0z), ddy(B0z)).rg * W.z;
float2 B1 = WebMap.SampleGrad(WebMapSampler, B1x, ddx(B1x), ddy(B1x)).rg * W.x
          + WebMap.SampleGrad(WebMapSampler, B1y, ddx(B1y), ddy(B1y)).rg * W.y
          + WebMap.SampleGrad(WebMapSampler, B1z, ddx(B1z), ddy(B1z)).rg * W.z;
float2 B = lerp(B0, B1, PhBlend);

// Live cresting-wave swell (synced with WATER_WPO!) so foam naturally erupts white on bulging crests
// and relaxes back to glossy dark liquid water in the troughs!
float SwellA = sin(PrePos.z * 0.048 + Time * 2.15 + PrePos.x * 0.044) * cos(PrePos.y * 0.046 - Time * 1.65 + PrePos.z * 0.028);
float SwellB = sin(PrePos.z * 0.092 + Time * 3.40 - PrePos.x * 0.062 + PrePos.y * 0.058);
float CrestPulse = smoothstep(0.24, 0.86, saturate(0.50 + 0.36 * SwellA + 0.24 * SwellB));

float Clump = smoothstep(0.18, 0.74, A.r * 0.70 + A.g * 0.30);
float FineWeb = smoothstep(0.24, 0.80, B.r * 0.62 + B.g * 0.38);
float Grain = smoothstep(0.26, 0.84, B.g);
float Lace = saturate(Clump * 0.56 + FineWeb * 0.34 + Grain * 0.18);

float3 Dx = float3(0, X.b - 0.5, X.a - 0.5);
float3 Dy = float3(Y.a - 0.5, 0, Y.b - 0.5);
float3 Dz = float3(Z.b - 0.5, Z.a - 0.5, 0);

// Sculpted aeration mask (Mask.g) + live breaking wave-crest bursts (zero foam inside recessed dark eye-hollows!).
float BaseAer = saturate(Mask.g);
float DynamicCrest = CrestPulse * 0.19 * smoothstep(0.06, 0.28, BaseAer);
// On the forehead, let the crest roll through the sculpted ridge.
// Clear water shows between its breaking tips and the next wave.
float Brow = FrontBank * smoothstep(-6.0, -1.5, PrePos.z - CrestZ);
float Breaking = smoothstep(0.32, 0.79, FineWeb * 0.54 + Clump * 0.27 + CrestPulse * 0.19);
float Aeration = saturate(BaseAer + DynamicCrest + Ridge * 0.64 - Trough * 0.13);
Aeration *= 1.0 - Brow * (0.68 - 0.28 * Breaking);
Aeration = saturate(Aeration + BrowLip * (0.31 + 0.39 * Breaking) + Falls * (0.32 + 0.13 * Wash) - 0.26 * Furrow);
""" + _WATER_SWELLS + """
Aeration *= 1.0 - 0.82 * Quiet;
Lace = lerp(Lace, 0.31 + 0.19 * Clump, Quiet);
float Density = smoothstep(0.14, 0.98, Aeration);
// Crisp high-contrast lacy whitewater webs over clean glossy dark stormy North-Atlantic ocean troughs!
float Foam = saturate(Density * saturate(pow(Density, 2.0) * 0.12 + 0.91 * pow(Lace, 1.40)));
float Glints = saturate(Density * smoothstep(0.54, 0.84, B.g) * (0.30 + 0.70 * Clump) + CrestPulse * 0.24 * Density);
Slope = (Dx * W.x + Dy * W.y + Dz * W.z) * (0.65 + Density * 1.90);
float Pocket = saturate(smoothstep(0.08, 0.45, BaseAer) * 0.30
    + (1.0 - smoothstep(10.0, 56.0, PrePos.z)) * 0.40);
return float4(Lace, Glints, Foam, Pocket);
"""


WATER_WPO = """[branch] if (WaterOptical <= 0.001) {
    return OrigWpo;
}
float4 M = Mask;
float ScaleLen = max(length(ScaleAxis), 0.05);
float WOpt = saturate(WaterOptical);
if (M.b > 0.5) {
    return OrigWpo;
}
float3 P = PrePos;
float Pin = smoothstep(1.0, 10.0, P.z);
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));

// Living surface-tension liquid breathing & travelling wave swells (heavy contained water held by magic!):
// Synced to WATER_WEB CrestPulse so bulging wave crests visibly break into whitewater foam as they heave!
float BrowHold = 1.0 - 0.72 * smoothstep(226.0, 258.0, P.z) * (1.0 - smoothstep(18.0, 38.0, abs(P.x)))
    * smoothstep(3.0, 18.0, P.y) * (1.0 - smoothstep(265.0, 277.0, P.z));
float SwellA = sin(P.z * 0.048 + Time * 2.15 + P.x * 0.044) * cos(P.y * 0.046 - Time * 1.65 + P.z * 0.028);
float SwellB = sin(P.z * 0.092 + Time * 3.40 - P.x * 0.062 + P.y * 0.058);
float RidgeRipple = sin(P.z * 0.145 + Time * 5.20 + P.x * 0.095 - P.y * 0.085) * (0.28 + 0.72 * saturate(M.g));
// Lower hanging forearm tendrils & chest tongues sway more freely under surface tension!
float TipFree = 1.0 + 0.55 * (1.0 - smoothstep(66.0, 118.0, P.z)) * smoothstep(45.0, 65.0, abs(P.x));
float NormalSurge = (SwellA * 2.10 + SwellB * 1.15 + RidgeRipple * 0.85) * BrowHold * TipFree;
""" + _WATER_CURRENTS + """
NormalSurge += (3.8 - 1.7 * Cap) * Ridge - (0.85 + 0.85 * Back) * Trough;
NormalSurge += BrowLip * (2.4 + 0.7 * SwellB) + 2.1 * Falls - 1.7 * Furrow;
float3 SloshSway = float3(
    sin(P.z * 0.042 + Time * 1.85 + P.y * 0.038) * 1.15,
    cos(P.z * 0.045 + Time * 1.95 - P.x * 0.038) * 1.15,
    sin(P.x * 0.055 + P.y * 0.055 + Time * 2.25) * 0.55
) * BrowHold * TipFree;
// The thinner mantle loses support between pulses. Let it sag in world
// gravity and draw back into the next bulge instead of keeping a rigid seam.
float Mantle = smoothstep(146.0, 194.0, P.z) * saturate(M.r * 2.2);
float Pull = 0.5 + 0.5 * sin(Time * 2.25 + P.x * 0.098 - P.z * 0.074 + SwellB);
float3 WaterMove = N * (NormalSurge + Mantle * (SwellB * 3.8 + 2.4 * RidgeRipple)) + SloshSway;
WaterMove.z -= 8.0 * Mantle * Pull;
// The limbs carry traveling bulges and narrow necks. The outer film can
// come off the column while the denser, load-bearing flow stays intact.
float Arm = smoothstep(55.0, 81.0, abs(P.x)) * (1.0 - smoothstep(180.0, 224.0, P.z));
float Leg = (1.0 - smoothstep(100.0, 132.0, P.z)) * smoothstep(12.0, 35.0, abs(P.x));
float Stream = max(Arm, Leg);
float Fold = sin(P.z * 0.105 + Time * 3.0 + P.x * 0.11 + SwellA);
float Curl = cos(P.z * 0.188 + P.y * 0.14 + Time * 4.7 - P.x * 0.053);
WaterMove += N * Stream * (Fold * 2.35 + Curl * 1.45 + RidgeRipple * 1.6);
WaterMove.z -= Stream * (0.5 + 0.5 * Curl) * (1.0 - Fold) * 2.3;
""" + _WATER_SWELLS + _WATER_RUNOFF + """
// Trade short, competing ripples for a single moving bulge with a
// constriction above it. The last bulge hangs lower before it drains.
float3 Gathered = SloshSway + N * (Swell * (2.7 + 0.8 * Palm) + 0.74 * SwellA);
Gathered.z -= Palm * (1.0 + Swell) * 1.9;
float Elbow = Outside * smoothstep(128.0, 145.0, P.z) * (1.0 - smoothstep(164.0, 183.0, P.z));
WaterMove = lerp(WaterMove, Gathered, max(Reservoir * 0.91, Elbow * 0.72));
WaterMove += N * (Elbow * 1.05 + Flank * (Swell * 2.4 - 0.85));
WaterMove.z -= Flank * (1.0 + Swell) * 2.6;
WaterMove -= N * (Split * 3.6);
WaterMove.z -= (Outlet * 2.5 + Release * 7.5) * smoothstep(-0.35, 0.88, Runnel);
return OrigWpo + WaterMove * (Pin * ScaleLen * WOpt);"""


WATER_RIPPLE_LOCAL = """[branch] if (WaterOptical <= 0.001 || Mask.b > 0.5) {
    return float3(0.0, 0.0, 0.0);
}
// Dual-phase curl-advected liquid surface ripples (zero linear conveyor-belt normal scrolling!):
// glossy turbulent water folds & crisp moving capillary wavelets!
float CycleRate = 0.31;
float Ph0 = frac(Time * CycleRate);
float Ph1 = frac(Time * CycleRate + 0.5);
float PhBlend = abs(2.0 * Ph0 - 1.0);
float3 Adv = float3(
    sin(PrePos.y * 0.07 + Time * 0.8) * 10.0,
    cos(PrePos.x * 0.07 - Time * 0.75) * 10.0,
    18.0
);
float3 q0 = (PrePos + Adv * Ph0) * float3(0.095, 0.095, 0.048);
float3 q1 = (PrePos + Adv * Ph1 + float3(11.3, -7.9, 19.7)) * float3(0.095, 0.095, 0.048);
float3 g0 = float3(
    cos(q0.x * 2.1 + q0.z * 1.7 + sin(q0.y * 1.9)) * 0.58,
    cos(q0.y * 2.0 - q0.z * 1.6 + cos(q0.x * 1.8)) * 0.58,
    cos(q0.z * 2.2 + q0.x * 1.4 - q0.y * 1.3) * 0.42
);
float3 g1 = float3(
    cos(q1.x * 2.1 + q1.z * 1.7 + sin(q1.y * 1.9)) * 0.58,
    cos(q1.y * 2.0 - q1.z * 1.6 + cos(q1.x * 1.8)) * 0.58,
    cos(q1.z * 2.2 + q1.x * 1.4 - q1.y * 1.3) * 0.42
);
float3 c0 = (PrePos + Adv * (Ph0 * 1.3)) * float3(0.19, 0.19, 0.095);
float3 c1 = (PrePos + Adv * (Ph1 * 1.3) + float3(-14.1, 9.2, 7.3)) * float3(0.19, 0.19, 0.095);
float3 f0 = float3(sin(c0.x * 2.3 + c0.y * 1.8) * 0.28, cos(c0.y * 2.2 - c0.x * 1.9) * 0.28, sin(c0.z * 2.4 + c0.x * 1.5) * 0.20);
float3 f1 = float3(sin(c1.x * 2.3 + c1.y * 1.8) * 0.28, cos(c1.y * 2.2 - c1.x * 1.9) * 0.28, sin(c1.z * 2.4 + c1.x * 1.5) * 0.20);
""" + _WATER_SWELLS + """
float3 Ripples = lerp(g0, g1, PhBlend) * (1.0 - 0.57 * Quiet);
Ripples += (lerp(f0, f1, PhBlend) + Slope * 1.15) * (1.0 - 0.91 * Quiet);
return Ripples * saturate(WaterOptical);"""


WATER_NORMAL = """[branch] if (WaterOptical <= 0.001 || Mask.b > 0.5) {
    return NormalWS;
}
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
float3 Tang = RippleWS - N * dot(RippleWS, N);
float Amount = lerp(0.28, 0.40, saturate(Mask.g));
return normalize(N + Tang * Amount);"""

# On the spherical waist volume the outward normal is the radius vector.
# Project it onto the plane perpendicular to the view ray to shade the
# point of closest approach to the light, in units of the sphere radius.
_WATER_MIST = """
        float Pull = 0.5 + 0.5 * sin(PulseTime * 1.57079633);
        float3 Q = N - V * NdotV;
        // Draw the light up from the basin on the same four-second pulse
        // as the return streams. Keep the hottest point near their bend.
        float Lift = Q.z - 0.54 * PulseTime;
        float2 Bend = float2(sin(5.2 * Lift), cos(3.9 * Lift + 1.7 * Q.z));
        float2 FlowAxis = Q.xy - Bend * (0.038 + 0.13 * abs(Q.z));
        float Swell = sin(11.0 * Q.x + 8.0 * Q.y + 7.4 * Lift + 1.5 * Bend.y);
        float Curl = cos(15.0 * Q.y - 6.0 * Q.x + 8.6 * Lift + 1.9 * Swell);
        float Veil = saturate(0.56 + 0.26 * Swell + 0.26 * Curl + 0.17 * sin(19.0 * Lift + 3.2 * Curl));
        float Height = Q.z + 0.08 - 0.13 * Pull;
        float Width2 = dot(FlowAxis, FlowAxis);
        float Heart = exp(-(Width2 + 0.86 * Height * Height) * (27.0 - 6.0 * Pull)) * (0.77 + 0.41 * Veil);
        float Plume = Height > 0.0 ? 4.8 - 3.6 * Pull : 1.45;
        float Mist = exp(-Width2 * (7.8 - 2.4 * Veil) - Plume * Height * Height) * (0.26 + 0.92 * Veil);
"""

# In bind space the luminous pockets stay inside each deformed column.
# The delays in radians match the springs in FAcCreatureWaterBasinSim.
# Compute opacity and scattered light from the same moving water.
_WATER_SPIRIT = """
    float Tide = PulseTime * 1.57079633;
    float CrossWave = sin(PrePos.x * 0.084 + PrePos.y * 0.062 + PrePos.z * 0.047 - 1.37 * Time);
    float Upwell = cos(PrePos.z * 0.094 - Time * 2.08 + 1.13 * CrossWave + PrePos.x * 0.043);
    float2 Place = float2(abs(PrePos.x - 1.5), PrePos.z) + float2(2.7 * Upwell, 5.1 * CrossWave);
    float2 Feet = (Place - float2(39.0, 19.0)) / float2(23.0, 26.0);
    float2 Hands = (Place - float2(90.0, 106.0)) / float2(24.0, 33.0);
    float2 Shoulders = (Place - float2(64.0, 235.0)) / float2(39.0, 27.0);
    float2 Basin = (Place - float2(0.0, 134.0)) / float2(37.0, 21.0);
    float2 Brow = (Place - float2(0.0, 266.0)) / float2(27.0, 18.0);
    float4 Zones = exp2(-float4(dot(Feet, Feet), dot(Hands, Hands), dot(Shoulders, Shoulders), dot(Basin, Basin)));
    float Crown = exp2(-dot(Brow, Brow));
    float4 Breath = 0.695 + 0.305 * sin(Tide - float4(1.55, 2.15, 1.05, 0.0));
    float Spring = dot(Zones, Breath) + Crown * (0.695 + 0.305 * sin(Tide - 0.72));
    float Anchor = saturate(dot(Zones, float4(1.0, 1.0, 1.0, 1.0)) + Crown);
    float Gather = 0.5 + 0.5 * sin(Tide - abs(PrePos.z - 145.0) * 0.018 + 1.75 * CrossWave + 0.78 * Upwell);
    float Current = saturate(0.54 * Web.x + 0.26 * Vol.x + 0.25 + 0.19 * Upwell);
    float FaceHold = (1.0 - smoothstep(21.0, 46.0, Place.x)) * smoothstep(215.0, 247.0, PrePos.z);
"""

# Approximate the path through the dome, arms and legs.
# Absorption and distortion must agree on where the water thins out.
_WATER_COLUMN = _WATER_FRONT + _WATER_SWELLS + _WATER_RUNOFF + """
    float Lateral = abs(PrePos.x - 1.5);
    float Span = 38.0 + 29.0 * smoothstep(176.0, 217.0, PrePos.z)
        - 34.0 * smoothstep(238.0, 282.0, PrePos.z);
    float Dome = (1.0 - smoothstep(0.64, 1.08, Lateral / Span))
        * smoothstep(169.0, 193.0, PrePos.z) * (1.0 - smoothstep(261.0, 284.0, PrePos.z));
    float ArmCenter = 89.0 - 29.0 * smoothstep(171.0, 249.0, PrePos.z);
    float Bank = 1.0 - smoothstep(8.0, 27.0, abs(Lateral - ArmCenter));
    Bank *= smoothstep(94.0, 149.0, PrePos.z) * (1.0 - smoothstep(237.0, 269.0, PrePos.z));
    Bank = max(Bank, 0.64 * Palm);
    float Socket = smoothstep(17.0, 31.0, PrePos.y) * (1.0 - smoothstep(22.0, 35.0, Lateral))
        * (1.0 - smoothstep(6.0, 14.0, abs(PrePos.z - 245.0 - 0.31 * Lateral)));
    // Track the curved fall from the basin to the ankle. Thin out at the
    // sides and leave the foamy tips and the air between strands clear.
    float LegStream = 1.0 - smoothstep(6.0, 18.0, abs(LegOffset));
    LegStream *= smoothstep(5.0, 33.0, PrePos.z) * (1.0 - smoothstep(111.0, 132.0, PrePos.z));
    float Pool = (1.0 - smoothstep(14.0, 34.0, Lateral)) * smoothstep(110.0, 124.0, PrePos.z)
        * (1.0 - smoothstep(132.0, 144.0, PrePos.z));
    float Column = max(max(Dome, 0.72 * Bank), max(0.46 * LegStream, 0.42 * Pool))
        * (1.0 - smoothstep(0.14, 0.54, Mask.r)) * (1.0 - Socket);

    // A gap between strands neither absorbs nor refracts the background.
    // Apply coverage after absorption so the column cannot fill the gap.
    float TipDissolve = saturate(Mask.r);
    float Mantle = smoothstep(146.0, 194.0, PrePos.z) * smoothstep(0.02, 0.28, TipDissolve);
    float Pulse = 0.5 + 0.5 * sin(Time * 2.25 + PrePos.x * 0.098 - PrePos.z * 0.074);
    TipDissolve *= 1.0 + Mantle * (Pulse * 0.90 - 0.18);
    float SprayField = saturate(Web.x * 0.62 + Web.z * 0.52);
    float SprayCut = smoothstep(TipDissolve * 0.86, TipDissolve * 0.86 + 0.28, SprayField) * (1.0 - TipDissolve * 0.82);
    float Coverage = lerp(1.0, SprayCut, smoothstep(0.0, 0.14, TipDissolve));
    Coverage *= 1.0 - Drain * (1.0 - smoothstep(0.50, 0.82, SprayField));
    // Break up the wrist above the last rigid ring. Leave the moving
    // filaments long enough to meet the water already in free fall.
    float Wrist = smoothstep(59.0, 74.0, Arch) * (1.0 - smoothstep(90.0, 124.0, PrePos.z));
    Coverage *= 1.0 - Wrist * (1.0 - Palm) * (1.0 - smoothstep(0.32, 0.81, SprayField + 0.11 * Wash));
    Coverage *= 1.0 - smoothstep(0.12, 0.70, Split);
    // The channels widen downstream as the strands stretch apart.
    float Parting = smoothstep(5.0, 41.0, Down) * Furrow;
    Coverage *= 1.0 - Parting * (1.0 - smoothstep(0.27, 0.76, Web.x + 0.21 * Wash));
"""

FRONT_SURFACE = _DIAMOND_CELL_FN + _WATER_ENV_FN + """
float Bias = max(2.0, 0.004 * Pixel);
float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
bool Foreign = Custom.r < OwnNearest - Bias;
float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return saturate(1.0 - Translucency) * Front;
}
float CoreMask = saturate(Mask.b);
[branch] if (WaterOptical > 0.001) {
    // TRUE hardware CustomDepth front-surface occlusion (exact same rule as Diamond Golem!):
    // EVERY hidden back wall, inside shell face, and occluded far limb is 100% culled (Opacity = 0.0),
    // making inverted-winding / backface bleed mathematically IMPOSSIBLE from any camera angle!
    if (Front <= 0.5) {
        return 0.0;
    }
    float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
    float3 V = CameraWS * rsqrt(max(dot(CameraWS, CameraWS), 1e-8));
    float NdotV = saturate(dot(N, V));
    if (CoreMask > 0.5) {
        float LiveGate = saturate(max(Emissive.r, max(Emissive.g, Emissive.b)) * 12.0);
""" + _WATER_MIST + """
        return saturate(0.87 * Heart + 0.78 * Mist) * smoothstep(0.18, 0.73, NdotV) * LiveGate;
    }
    WaterOptics WOpt;
    float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
    float Fresnel = 0.04 + 0.96 * pow(OneMinusNdotV, 2.85);
    float3 R = reflect(-V, N);
    float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
    float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
    float RSun = saturate(dot(R, Sun));
    float SunAbove = smoothstep(0.04, 0.28, Sun.z);
    float Glint = (((RSun > 1e-4) ? pow(RSun, 120.0) * 0.78 : 0.0) + ((RSun > 1e-4) ? pow(RSun, 36.0) * 0.22 : 0.0)) * SunAbove;
    float3 T = refract(-V, N, 1.0 / 1.333);
    T = (dot(T, T) < 1e-4) ? R : (T * rsqrt(dot(T, T)));
    float2 Vol = WOpt.SampleWaterVolume(PrePos, T, Time);
    // High-contrast translucent stormy ocean body: clear glassy dark-teal pockets (0.56..0.84 opacity)
    // climbing to dense crisp whitewater (0.94..0.98) on breaking crests, while Mask.r softly shreds ragged
    // waterfall tails, lower chest hems, and ankle spray crests into lacy breaking mist (ZERO pointed icicles!).
    float CavityOcc = saturate(1.0 - Base.r);
    float Clear = 0.56 + 0.23 * NdotV + Vol.x * 0.12 + Vol.y * 0.10 + Web.w * 0.10 + CavityOcc * 0.32;
    float Reflect = Fresnel * 0.40 * (1.0 - CavityOcc * 0.80) + Glint * 0.72 * (1.0 - CavityOcc * 0.85);
    float Scatter = 0.08 + 0.92 * Web.z;
""" + _WATER_SPIRIT + """
    // Leave translucent gaps between denser pockets. A little foam still
    // crosses the gap, so fading water never cuts a rigid limb in half.
    float Density = smoothstep(0.22, 0.94, Gather * 0.61 + Current * 0.39);
    float Cohesion = lerp(0.12, 0.72, Density);
    Cohesion = lerp(Cohesion, 0.81, Anchor * 0.80);
    Cohesion = lerp(Cohesion, 0.96, FaceHold);
    float Lace = saturate(Web.z * 0.80 + Web.y * 0.18 + Fresnel * 0.24);
    float BodyAlpha = saturate(max(Clear + Reflect, Scatter)) * lerp(Cohesion, 0.94, Lace);
""" + _WATER_COLUMN + """
    // Open little windows through the thinnest, grazing edges. Use the
    // advected water field to carry the holes along with the breaking line.
    float Limb = max(smoothstep(54.0, 80.0, abs(PrePos.x)), 1.0 - smoothstep(104.0, 134.0, PrePos.z));
    float Ragged = Limb * smoothstep(0.47, 0.91, OneMinusNdotV) * (1.0 - CavityOcc) * smoothstep(6.0, 24.0, PrePos.z);
    BodyAlpha *= 1.0 - Ragged * (1.0 - smoothstep(0.19, 0.60, Web.x + 0.30 * Web.z));
    // Let grazing rays and the torn hem see through to the world. Long
    // paths absorb the background even in the trough of a passing wave.
    float Path = Column * (2.55 + 1.65 * Current + 0.75 * Vol.x);
    Path *= 0.42 + 0.58 * smoothstep(0.04, 0.61, NdotV);
    // Clear water still catches the sky at grazing angles. Keep the
    // curved lens while letting the background show through its middle.
    float ClearPatch = Quiet * (1.0 - 0.64 * smoothstep(0.39, 0.94, NdotV));
    BodyAlpha = lerp(BodyAlpha, 0.36 + 0.52 * Fresnel, ClearPatch);
    Path *= 1.0 - 0.60 * ClearPatch;
    BodyAlpha = 1.0 - (1.0 - BodyAlpha) * exp2(-Path);
    return BodyAlpha * Coverage;
}
if (CoreMask > 0.5) {
    // Closed outward-wound heart-prism shells have FaceSign < 0 on front faces in UE's left-handed frame;
    // cull the inner back faces completely so the heart-prism never double-blends into flat milky mush.
    if (FaceSign > 0.0) {
        return 0.0;
    }
    return 0.98;
}
if (Front <= 0.5) {
    // Keep back walls ultra-subtle dark optical depth only -- zero bright wireframe double-lines.
    return 0.05;
}
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
float3 V = CameraWS * rsqrt(max(dot(CameraWS, CameraWS), 1e-8));
float NdotV = saturate(dot(N, V));
float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
float Fresnel = 0.17 + 0.83 * pow(OneMinusNdotV, 3.2);
float3 TBase = Parameters.TangentToWorld[0];
float3 TProj = TBase - N * dot(TBase, N);
float3 TAxis = (dot(TProj, TProj) > 1e-4) ? normalize(TProj)
             : normalize(cross(N, (abs(N.z) < 0.92) ? float3(0, 0, 1) : float3(1, 0, 0)));
float3 BAxis = cross(N, TAxis);
float3 R = reflect(-V, N);
float3 T = refract(-V, N, 1.0 / 2.417);
T = (dot(T, T) < 1e-4) ? R : (T * rsqrt(dot(T, T)));
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
DiamondOptics Opt;
float4 W = Opt.TraceWave(PrePos, T, N, TAxis, BAxis, Sun, V);
float RSun = saturate(dot(R, Sun));
float SurfaceGlint = (RSun > 1e-4) ? pow(RSun, 28.0) : 0.0;
// Keep dark optical facets glossy and translucent (~0.46-0.56, NEVER opaque flat cardboard!) while bright
// internal mirror flashes & grazing Fresnel rims climb cleanly to ~0.88-0.93.
float BrightMirror = smoothstep(0.55, 1.15, W.x);
float OpticalDensity = saturate(BrightMirror * 0.72 + W.y * 0.22 + Fresnel * 0.58 + SurfaceGlint * 0.90);
return saturate(lerp(0.36, 0.91, OpticalDensity));"""

CRYSTAL_ROUGHNESS = """[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return Rough;
}
if (WaterOptical > 0.001) {
    if (Mask.b > 0.5) {
        return 0.55;
    }
    float BaseRough = lerp(0.16, 0.42, Web.z);
    float Socket = 1.0 - smoothstep(0.12, 0.76, Base.r);
    return lerp(Rough, lerp(BaseRough, 0.62, Socket), saturate(WaterOptical));
}
// Hard mirror-polished diamond surface (SSR is off so it only catches razor-sharp direct solar/sky glints).
return lerp(Rough, 0.04, saturate(CrystalOptical));"""

CRYSTAL_SPECULAR = _WATER_ENV_FN + """
[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return Spec;
}
if (WaterOptical > 0.001) {
    if (Mask.b > 0.5) {
        return 0.0;
    }
    float Bias = max(2.0, 0.004 * Pixel);
    float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
    bool Foreign = Custom.r < OwnNearest - Bias;
    float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
    if (Front <= 0.5) {
        return 0.0;
    }
    // Crisp wet liquid dielectric highlight on glassy dark troughs, softening into matte aerated foam on crests.
    float WaterSpec = lerp(0.23, 0.10, Web.z) + Web.y * 0.12;
    return lerp(Spec, WaterSpec * smoothstep(0.16, 0.78, Base.r), saturate(WaterOptical));
}
// High dielectric F0 (diamond IOR 2.42 -> F0 = 17%, far higher than glass).
return lerp(Spec, 1.0, saturate(CrystalOptical));"""

CRYSTAL_BASE = _DIAMOND_CELL_FN + _WATER_ENV_FN + """
[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return Base;
}
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
float3 V = CameraWS * rsqrt(max(dot(CameraWS, CameraWS), 1e-8));
float NdotV = saturate(dot(N, V));
float CoreMask = saturate(Mask.b);
[branch] if (WaterOptical > 0.001) {
    if (CoreMask > 0.5) {
        return float3(0.015, 0.047, 0.052);
    }
    float Bias = max(2.0, 0.004 * Pixel);
    float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
    bool Foreign = Custom.r < OwnNearest - Bias;
    float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
    if (Front <= 0.5) {
        return float3(0.010, 0.046, 0.070);
    }
    float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
    float Fresnel = 0.04 + 0.96 * pow(OneMinusNdotV, 2.75);
    float RimDark = smoothstep(0.36, 0.78, OneMinusNdotV) * (1.0 - smoothstep(0.84, 0.98, OneMinusNdotV));
    float3 R = reflect(-V, N);
    float3 T = refract(-V, N, 1.0 / 1.333);
    T = (dot(T, T) < 1e-4) ? R : (T * rsqrt(dot(T, T)));
    float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
    float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
    float DayLift = saturate(Sun.z * 2.5 + 0.24);
    WaterOptics WOpt;
    float3 EnvRefl = WOpt.SampleWaterEnv(R, Sun, DayLift);
    float3 White = lerp(float3(0.56, 0.74, 0.82), float3(0.98, 0.995, 1.0), smoothstep(0.10, 0.80, DayLift));
    float2 Vol = WOpt.SampleWaterVolume(PrePos, T, Time);
    // Direction 2B sculpted liquid water body: moody, gritty North-Atlantic slate-teal ocean folds
    // (ZERO tropical swimming-pool gelatin cyan!) contrasting vividly against crisp lacy silver-white breaking foam!
    float CavityOcc = saturate(1.0 - Base.r);
    float3 DeepOcean = float3(0.002, 0.015, 0.035);
    float3 LitOcean  = float3(0.006, 0.063, 0.109);
    float3 WaterCol = lerp(DeepOcean, LitOcean, saturate(0.20 + 0.50 * NdotV * (0.45 + 0.55 * DayLift)));
    WaterCol = lerp(WaterCol, float3(0.002, 0.023, 0.061), RimDark * 0.36);
    WaterCol = lerp(WaterCol, float3(0.018, 0.136, 0.185), saturate(Vol.x * 0.36 + Web.w * 0.28));
    WaterCol = lerp(WaterCol, float3(0.43, 0.69, 0.77), saturate(Vol.y * 0.26 * (0.45 + 0.55 * DayLift)));
    WaterCol = lerp(WaterCol, EnvRefl * 0.78 + float3(0.04, 0.07, 0.08) * DayLift, Fresnel * 0.24 * (1.0 - CavityOcc * 0.92));
    WaterCol *= lerp(1.0, 0.052, CavityOcc);
    WaterCol = lerp(WaterCol, White, saturate(smoothstep(0.21, 0.78, Web.z) * 0.92 + Web.y * 0.28) * (1.0 - CavityOcc * 0.98));
    return lerp(Base, saturate(WaterCol), saturate(WaterOptical));
}
float3 NQuant = floor(N * 12.0 + 0.5);
float FacetHash = frac(sin(dot(NQuant, float3(12.9898, 78.233, 37.719))) * 43758.5453);
if (CoreMask > 0.5) {
    // High-contrast deep royal-sapphire / midnight-indigo cut arcane gem base:
    // dark sculpted facets give unmistakable 3D form behind the clear outer diamond shell.
    float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
    float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
    float3 R = reflect(-V, N);
    float FacetLit = saturate(dot(N, Sun) * 0.60 + 0.20) * (0.20 + 0.80 * FacetHash);
    float Spec = (saturate(dot(R, Sun)) > 1e-4) ? pow(saturate(dot(R, Sun)), 24.0) : 0.0;
    float3 DeepObsidianBlue = float3(0.006, 0.018, 0.095);
    float3 VividSapphire = float3(0.03, 0.22, 0.78);
    float3 Col = lerp(DeepObsidianBlue, VividSapphire, saturate(FacetLit * (0.45 + 0.55 * NdotV)));
    Col = lerp(Col, float3(0.92, 0.98, 1.0), saturate(Spec * 0.95));
    return Col;
}
float Bias = max(2.0, 0.004 * Pixel);
float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
bool Foreign = Custom.r < OwnNearest - Bias;
float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
if (Front <= 0.5) {
    return float3(0.018, 0.028, 0.060);
}
float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
float Fresnel = 0.17 + 0.83 * pow(OneMinusNdotV, 3.2);
float3 TBase = Parameters.TangentToWorld[0];
float3 TProj = TBase - N * dot(TBase, N);
float3 TAxis = (dot(TProj, TProj) > 1e-4) ? normalize(TProj)
             : normalize(cross(N, (abs(N.z) < 0.92) ? float3(0, 0, 1) : float3(1, 0, 0)));
float3 BAxis = cross(N, TAxis);
float3 R = reflect(-V, N);
// Realistic diamond dispersion IOR spread (2.24 / 2.42 / 2.62): pure optical refraction & live spectral edges.
float3 TR = refract(-V, N, 1.0 / 2.24);
float3 TG = refract(-V, N, 1.0 / 2.42);
float3 TB = refract(-V, N, 1.0 / 2.62);
TR = (dot(TR, TR) < 1e-4) ? R : (TR * rsqrt(dot(TR, TR)));
TG = (dot(TG, TG) < 1e-4) ? R : (TG * rsqrt(dot(TG, TG)));
TB = (dot(TB, TB) < 1e-4) ? R : (TB * rsqrt(dot(TB, TB)));
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
DiamondOptics Opt;
float4 WR = Opt.TraceWave(PrePos, TR, N, TAxis, BAxis, Sun, V);
float4 WG = Opt.TraceWave(PrePos, TG, N, TAxis, BAxis, Sun, V);
float4 WB = Opt.TraceWave(PrePos, TB, N, TAxis, BAxis, Sun, V);

// Live optical radiance mapped smoothly from glossy deep sapphire-slate -> cool ice-silver -> crisp mirror white.
float3 Rad = float3(WR.x, WG.x, WB.x);
float MeanRad = (Rad.r + Rad.g + Rad.b) * 0.333;
float3 DeepCrystal = float3(0.032, 0.052, 0.105);
float3 IceSilver   = float3(0.56, 0.63, 0.72);
float3 CrispWhite  = float3(0.94, 0.97, 1.00);
float3 CrystalCol = lerp(DeepCrystal, IceSilver, smoothstep(0.10, 0.64, MeanRad));
CrystalCol = lerp(CrystalCol, CrispWhite, smoothstep(0.62, 1.12, MeanRad));

// Live outer-face polished Fresnel reflection of the real sky & sun so EVERY outer plane (even where internal
// rays dip dark) reads as crisp, 3D mirror-polished diamond catching live light!
float OuterEnv = Opt.SampleEnv(R, Sun, V);
float3 OuterRefl = lerp(float3(0.14, 0.20, 0.30), float3(0.95, 0.98, 1.00), saturate(OuterEnv * 0.85));
CrystalCol = lerp(CrystalCol, OuterRefl, saturate(Fresnel * 0.56));
return lerp(Base, saturate(CrystalCol), saturate(CrystalOptical));"""

CRYSTAL_EMISSIVE = _DIAMOND_CELL_FN + _WATER_ENV_FN + """
[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return Emissive;
}
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
float3 V = CameraWS * rsqrt(max(dot(CameraWS, CameraWS), 1e-8));
float NdotV = saturate(dot(N, V));
float OneMinusNdotV = max(1.0 - NdotV, 1e-4);
float3 SunRaw = View.AtmosphereLightDirection[0].xyz + float3(0.0, 0.0, 0.001);
float3 Sun = SunRaw * rsqrt(max(dot(SunRaw, SunRaw), 1e-8));
float DayLift = saturate(Sun.z * 2.8 + 0.14);
float CoreMask = saturate(Mask.b);

[branch] if (WaterOptical > 0.001) {
    // Use View.OneOverPreExposure alongside EyeAdaptationInverse so SceneCapture2D (ac_object_shot &
    // review sheets, where EyeAdaptationInverse defaults to 1.0) matches live PIE exposure 1:1!
    float EffExp = max(Exposure, View.OneOverPreExposure);
    float Bias = max(2.0, 0.004 * Pixel);
    float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
    bool Foreign = Custom.r < OwnNearest - Bias;
    float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
    if (Front <= 0.5) {
        return float3(0.0, 0.0, 0.0);
    }
    if (CoreMask > 0.5) {
        float EmPeak = max(Emissive.r, max(Emissive.g, Emissive.b));
        float LiveGate = saturate((EmPeak / max(Exposure, 1e-4)) * 2.2);
        float Breath = 0.80 + 0.20 * saturate(EmPeak / max(Exposure, 1e-4));
""" + _WATER_MIST + """
        float3 Glow = float3(0.60, 1.18, 1.36) * Heart + float3(0.075, 0.52, 0.87) * Mist;
        return Glow * (0.72 + 0.56 * Pull) * Breath * LiveGate * WaterOptical * EffExp;
    }
    float Fresnel = 0.04 + 0.96 * pow(OneMinusNdotV, 2.65);
    float3 R = reflect(-V, N);
    float3 T = refract(-V, N, 1.0 / 1.333);
    T = (dot(T, T) < 1e-4) ? R : (T * rsqrt(dot(T, T)));
    WaterOptics WOpt;
    float3 EnvRefl = WOpt.SampleWaterEnv(R, Sun, DayLift);
    float2 Vol = WOpt.SampleWaterVolume(PrePos, T, Time);
    float RSun = saturate(dot(R, Sun));
    float SunAbove = smoothstep(0.04, 0.28, Sun.z);
    float SunSpark = (((RSun > 1e-4) ? pow(RSun, 160.0) * 5.6 : 0.0) + ((RSun > 1e-4) ? pow(RSun, 44.0) * 0.34 : 0.0)) * SunAbove;
    // Crisp wet sky sheen on glossy liquid folds + restrained whitewater foam scatter.
    float Sky = smoothstep(0.38, 0.92, R.z);
    float Breaker = pow(saturate(Web.z), 1.30) * (0.44 + 0.56 * Web.x) + Web.y * 0.95;
    float3 Silver = lerp(float3(0.52, 0.70, 0.80), float3(1, 1, 1), DayLift);
    float3 SpecularGlint = Silver * (SunSpark * 0.42 + Sky * Fresnel * lerp(0.08, 0.48, DayLift));
    float3 SkySheen = EnvRefl * (Fresnel * 0.18 * DayLift);
    float3 CausticGlint = float3(0.035, 0.21, 0.29) * saturate(Web.w * 0.70 + Vol.x * 0.60) * lerp(0.025, 0.28, DayLift);
    float3 BubbleSpark = float3(0.58, 0.80, 0.84) * pow(Vol.y, 1.8) * lerp(0.012, 0.09, DayLift);
    float3 RapidsGlint = Silver * Breaker * (0.68 + Sky * 0.36) * lerp(0.045, 0.40, smoothstep(0.12, 0.87, DayLift));
    float Pulse = 0.5 + 0.5 * sin(PulseTime * 1.57079633);
    float OrbDist = length(PrePos - float3(0.0, 2.5, 157.0));
    float OrbProximity = exp(-max(OrbDist - 8.0, 0.0) * 0.036) * smoothstep(100.0, 134.0, PrePos.z);
    float3 OrbBounce = float3(0.065, 0.34, 0.92) * OrbProximity * (0.28 + 0.58 * Fresnel) * (0.40 + 0.68 * Pulse);
    OrbBounce += float3(0.11, 0.48, 0.72) * OrbProximity * (0.15 + 0.41 * Pulse) * (0.44 + Web.x);
    // A faint trace of the core's light catches stretched edges before they part.
    float Thin = smoothstep(0.06, 0.36, Mask.r) * smoothstep(146.0, 194.0, PrePos.z);
    float Holding = 0.5 + 0.5 * sin(Time * 2.25 + PrePos.x * 0.098 - PrePos.z * 0.074);
    OrbBounce += float3(0.04, 0.24, 0.63) * Thin * (1.0 - Holding) * (0.08 + 0.4 * Fresnel + Web.y * 0.16);
    float CavityQuiet = lerp(1.0, 0.08, saturate(1.0 - Base.r));
    // Fine silver strands follow the moving foam at glancing angles, even
    // in the shadow of the brow or on the underside of a breaking wave.
    float Line = smoothstep(0.36, 0.81, Web.x + 0.16 * Vol.y);
    float Rake = smoothstep(0.13, 0.86, OneMinusNdotV);
    float3 Film = float3(0.68, 0.86, 0.91) * (0.34 + 0.66 * DayLift) *
        (Rake * (0.036 + Line * 0.24) + Line * (0.012 + 0.075 * Mask.g));
""" + _WATER_SWELLS + """
    // A broad sky reflection runs around the clear bulge. The fine
    // white threads stay on the breaking water at either end.
    Film = lerp(Film, Silver * (0.036 + 0.41 * Fresnel) * (0.31 + 0.69 * Sky), Quiet);
    float3 Reflection = SpecularGlint + SkySheen + CausticGlint + BubbleSpark + RapidsGlint + Film;
    // Longer paths absorb red light. Keep aerated water and the sky
    // reflection neutral to separate the white crests from the blue light.
    float Depth = (0.18 + 0.82 * NdotV) * (1.0 - saturate(Breaker + Mask.r * 0.72));
    float Channel = smoothstep(0.20, 0.81, Web.x + 0.28 * Vol.x);
    float3 Ocean = lerp(float3(0.001, 0.010, 0.028), float3(0.001, 0.036, 0.064), Channel)
        * Depth * lerp(0.08, 1.0, DayLift);
""" + _WATER_SPIRIT + """
    // Deep cobalt light scattered by small bubbles. Only the crests of
    // the internal current turn cyan. Retain dark sockets and white foam.
    float ScatterLight = (0.095 + 0.19 * Gather) * (0.31 + 0.69 * Current) * (1.0 - 0.51 * FaceHold);
    float Fire = Spring * (0.37 + 0.75 * Current);
    float GlowingFoam = smoothstep(0.45, 0.99, Current + 0.20 * Web.y) * Spring * Spring;
    float3 Spirit = float3(0.018, 0.102, 0.91) * (ScatterLight + Fire);
    Spirit += float3(0.11, 0.63, 1.09) * GlowingFoam;
    float3 WaterLight = (Reflection + Ocean + OrbBounce + Spirit * (1.0 - 0.50 * Web.z)) * CavityQuiet;
""" + _WATER_FRONT + """
    // Foam catches on the lip, then breaks into separate silver threads.
    WaterLight += Silver * (BrowLip * 0.19 + Falls * 0.18) * (0.15 + Line + 0.48 * Web.y)
        * lerp(0.14, 1.0, DayLift);
    if (PrePos.z > 232.0 && FrontBank > 0.0) {
        float Dx = Arch - 17.0;
        float2 Eye = float2(Dx / 11.0, (PrePos.z - 250.2 - 0.31 * Dx) / 6.0);
        Eye += 0.29 * float2(Web.x - 0.5, Vol.x - 0.4);
        float Dist = length(Eye);
        float Spin = 2.0 * atan2(Eye.y, Eye.x + 0.00001) - Dist * 17.0 - Time * 2.1;
        float Eddy = smoothstep(0.15, 0.99, sin(Spin + Web.x * 2.8 + Vol.x * 4.6));
        Eddy *= smoothstep(0.19, 0.81, Web.x + Vol.y * 0.32);
        float Rim = smoothstep(0.09, 0.52, Dist) * (1.0 - smoothstep(0.79, 1.65, Dist));
        // Keep the vortex blue even when the brow casts a shadow.
        float Hollow = FrontBank * (1.0 - smoothstep(0.36, 1.26, Dist));
        WaterLight = lerp(WaterLight, float3(0.005, 0.025, 0.079), 0.56 * Hollow);
        WaterLight += float3(0.035, 0.092, 0.134) * Rim * Eddy * FrontBank * (0.45 + 0.55 * DayLift);
    }
    // Translucent blending already weights the light by the strand coverage.
    return WaterLight * WaterOptical * EffExp;
}

float EdgeMask = saturate(Mask.g);
float3 NQuant = floor(N * 12.0 + 0.5);
float FacetHash = frac(sin(dot(NQuant, float3(12.9898, 78.233, 37.719))) * 43758.5453);

float3 TBase = Parameters.TangentToWorld[0];
float3 TProj = TBase - N * dot(TBase, N);
float3 TAxis = (dot(TProj, TProj) > 1e-4) ? normalize(TProj)
             : normalize(cross(N, (abs(N.z) < 0.92) ? float3(0, 0, 1) : float3(1, 0, 0)));
float3 BAxis = cross(N, TAxis);

if (CoreMask > 0.5) {
    // Dramatic 3D-faceted arcane star-diamond heart:
    // Deep midnight-sapphire & royal-violet shadowed cuts next to electric cyan-blue lit facets,
    // razor-sharp Cauchy prism sparks, and one blazing white-hot incandescent star-core dead center.
    float3 R = reflect(-V, N);
    float3 TR = refract(-V, N, 1.0 / 2.24);
    float3 TG = refract(-V, N, 1.0 / 2.42);
    float3 TB = refract(-V, N, 1.0 / 2.62);
    TR = (dot(TR, TR) < 1e-4) ? R : (TR * rsqrt(dot(TR, TR)));
    TG = (dot(TG, TG) < 1e-4) ? R : (TG * rsqrt(dot(TG, TG)));
    TB = (dot(TB, TB) < 1e-4) ? R : (TB * rsqrt(dot(TB, TB)));
    float3 KeyA = normalize(float3(0.62, -0.45, 0.64));
    DiamondOptics Opt;
    float4 HR = Opt.TraceWave(PrePos * 3.0, TR, N, TAxis, BAxis, Sun, V);
    float4 HG = Opt.TraceWave(PrePos * 3.0, TG, N, TAxis, BAxis, Sun, V);
    float4 HB = Opt.TraceWave(PrePos * 3.0, TB, N, TAxis, BAxis, Sun, V);
    float3 GemWave = max(float3(HR.x, HG.x, HB.x) - 0.35, 0.0);
    float GemMin = min(GemWave.r, min(GemWave.g, GemWave.b));
    float3 GemFire = max(GemWave - float3(GemMin, GemMin, GemMin), float3(0.0, 0.0, 0.0));
    float GemDark = saturate((HR.y + HG.y + HB.y) * 0.333);

    float CorePulse = 0.84 + 0.16 * saturate(Emissive.b / max(Exposure, 1e-4));
    float DeepCenter = pow(max(NdotV, 1e-4), 5.8);
    float MidGlow = pow(max(NdotV, 1e-4), 2.1);
    float FacetContrast = lerp(0.08, 1.0, smoothstep(0.22, 0.82, FacetHash));
    float RSun = saturate(dot(R, Sun));
    float RKeyA = saturate(dot(R, KeyA));
    float FacetSpec = ((RSun > 1e-4) ? pow(RSun, 34.0) * 5.2 : 0.0) + ((RKeyA > 1e-4) ? pow(RKeyA, 22.0) * 1.9 : 0.0);

    float3 ShadowJewel = lerp(float3(0.02, 0.09, 0.42), float3(0.14, 0.06, 0.52), FacetHash) * (0.35 + 0.65 * pow(OneMinusNdotV, 1.2)) * (1.0 - GemDark * 0.45);
    float3 LitJewel = lerp(float3(0.04, 0.42, 1.0), float3(0.28, 0.88, 1.0), FacetContrast) * MidGlow * FacetContrast * 1.35;
    float3 WhiteStar = float3(0.96, 0.995, 1.0) * (DeepCenter * (3.2 + 2.4 * FacetContrast) + GemMin * 0.95 + FacetSpec);
    float3 PrismSparks = GemFire * 3.0 + EdgeMask * float3(0.35, 0.88, 1.0) * (MidGlow * 1.15 + FacetSpec * 0.4);

    float CoreScale = lerp(0.75, 1.15, DayLift) * CorePulse;
    return (ShadowJewel + LitJewel + WhiteStar + PrismSparks) * CoreScale * Exposure * 0.88;
}

float Bias = max(2.0, 0.004 * Pixel);
float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
bool Foreign = Custom.r < OwnNearest - Bias;
float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
if (Front <= 0.5) {
    return float3(0.0, 0.0, 0.0);
}

float Fresnel = 0.17 + 0.83 * pow(OneMinusNdotV, 3.2);
float3 R = reflect(-V, N);
// 100% live optical 3-wavelength Cauchy dispersion (IOR 2.24 / 2.42 / 2.62):
// Red, Green, and Blue emerge at different angles from the double-TIR bounce, so spectral fire flashes
// and shifts organically whenever a facet sweeps across the sun, horizon, bright sky lobes, or cut seams!
float3 TR = refract(-V, N, 1.0 / 2.24);
float3 TG = refract(-V, N, 1.0 / 2.42);
float3 TB = refract(-V, N, 1.0 / 2.62);
TR = (dot(TR, TR) < 1e-4) ? R : (TR * rsqrt(dot(TR, TR)));
TG = (dot(TG, TG) < 1e-4) ? R : (TG * rsqrt(dot(TG, TG)));
TB = (dot(TB, TB) < 1e-4) ? R : (TB * rsqrt(dot(TB, TB)));
DiamondOptics Opt;
float4 WR = Opt.TraceWave(PrePos, TR, N, TAxis, BAxis, Sun, V);
float4 WG = Opt.TraceWave(PrePos, TG, N, TAxis, BAxis, Sun, V);
float4 WB = Opt.TraceWave(PrePos, TB, N, TAxis, BAxis, Sun, V);

float3 Wave = float3(WR.x, WG.x, WB.x);
float MinW = min(Wave.r, min(Wave.g, Wave.b));
// Clean achromatic diamond internal light: cool silver mid-tones stay restrained while real mirror peaks & sun glints pop.
float SilverInternal = smoothstep(0.18, 0.72, MinW) * 0.22;
float MirrorPeak     = smoothstep(0.68, 1.30, MinW) * 0.42 + max(MinW - 1.20, 0.0) * 0.78;
float3 WhiteBrilliance = float3(0.92, 0.96, 1.00) * SilverInternal + float3(0.98, 0.99, 1.00) * MirrorPeak;
// Pure optical Cauchy dispersion fire (zero static color paint -- 100% driven by live R/G/B angular & seam divergence!).
float3 CauchyFire = max(Wave - float3(MinW, MinW, MinW), float3(0.0, 0.0, 0.0)) * 2.55;

// Live outer-face glossy sky/sun reflection so every outer crystal face responds continuously to orientation & lighting!
float OuterEnv = Opt.SampleEnv(R, Sun, V);
float3 OuterGloss = float3(0.88, 0.94, 1.00) * saturate(OuterEnv - 0.16) * Fresnel * 0.34;

// Crisp directional surface sun glints + restrained icy bevel catch.
float RSun = saturate(dot(R, Sun));
float3 HalfV = Sun + V;
HalfV = HalfV * rsqrt(max(dot(HalfV, HalfV), 1e-8));
float RHalf = saturate(dot(R, HalfV));
float GlintSun = (RSun > 1e-4) ? pow(RSun, 64.0) * 4.2 : 0.0;
float BevelCatch = ((RHalf > 1e-4) ? pow(RHalf, 16.0) * 1.45 : 0.0) + pow(OneMinusNdotV, 4.0) * 0.30 * saturate(OuterEnv * 0.9);
float BevelPhase = dot(R, Sun) * 8.0 + dot(PrePos, float3(0.05, 0.04, 0.07));
float3 BevelPrism = pow(max(saturate(0.5 + 0.5 * float3(cos(BevelPhase), cos(BevelPhase - 2.094), cos(BevelPhase - 4.188))), float3(1e-4, 1e-4, 1e-4)), 2.6);
float3 BevelGlint = EdgeMask * BevelCatch * lerp(float3(0.95, 0.98, 1.0), BevelPrism * 1.25, 0.28);

float3 SurfaceFlash = float3(0.96, 0.99, 1.0) * GlintSun + BevelGlint + OuterGloss;

// Day / Dusk / Night balance: living sun-and-sky driven diamond contrast by day; icy sapphire glint at night.
float3 NightTint = lerp(float3(0.65, 0.85, 1.0), float3(1.0, 1.0, 1.0), DayLift);
float TimeScale = lerp(0.20, 0.72, DayLift);
float3 CrystalGlow = (WhiteBrilliance + CauchyFire + SurfaceFlash * 0.85) * NightTint * TimeScale * CrystalOptical;
return CrystalGlow * Exposure;"""


CRYSTAL_REFRACTION = """[branch] if (CrystalOptical <= 0.001 && WaterOptical <= 0.001) {
    return float2(0.0, 0.0);
}
float CoreMask = saturate(Mask.b);
if (CoreMask > 0.5) {
    return float2(0.0, 0.0);
}
float3 N = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-8));
[branch] if (WaterOptical > 0.001) {
""" + _WATER_COLUMN + """
    // Refraction is applied separately from translucency. Keep it away
    // from displaced silhouettes and reject overlapping back surfaces.
    float Facing = saturate(dot(N, normalize(CameraWS)));
    float Lens = Column * Coverage * smoothstep(0.22, 0.73, Facing) * (1.0 - 0.85 * Web.z);
    if (Lens < 0.01 || abs(Pixel - Custom.r) > max(2.0, 0.004 * Pixel)) {
        return float2(0.0, 0.0);
    }
    float2 NormalView = float2(dot(N, ResolvedView.ViewRight), dot(N, ResolvedView.ViewUp));
    float Roll = PrePos.z * 0.092 + Time * 3.40 - PrePos.x * 0.062 + PrePos.y * 0.058;
    float2 Bend = NormalView + (0.44 - 0.34 * Quiet) * float2(sin(Roll), cos(Roll + PrePos.x * 0.19));
    // Cancel the view-width factor in DistortionCommon.ush. Limit the
    // apparent displacement even at close range.
    float Projection = 0.5 * ResolvedView.ViewSizeAndInvSize.z / 0.00023;
    return clamp(Bend, -1.0, 1.0) * Lens * Projection * (13.0 / max(Pixel, 250.0));
}
if (FaceSign > 0.0) {
    return float2(0.0, 0.0);
}
float3 V = CameraWS * rsqrt(max(dot(CameraWS, CameraWS), 1e-8));
float3 TBase = Parameters.TangentToWorld[0];
float3 TProj = TBase - N * dot(TBase, N);
float3 TAxis = (dot(TProj, TProj) > 1e-4) ? normalize(TProj)
             : normalize(cross(N, (abs(N.z) < 0.92) ? float3(0, 0, 1) : float3(1, 0, 0)));
float3 BAxis = cross(N, TAxis);
float3 R = reflect(-V, N);
float3 T = refract(-V, N, 1.0 / 2.417);
T = (dot(T, T) < 1e-4) ? R : (T * rsqrt(dot(T, T)));

// Match the exact 4-plane oblique crystal facet slicer used by TraceWave so every internal polygonal sub-facet
// shatters and offsets the real scene (trees, sky, horizon, ground) right along its visible cut lines!
float3 Q = PrePos + T * 24.0;
float u0 = dot(Q, float3( 0.57735,  0.57735,  0.57735)) * (1.0 / 23.0);
float u1 = dot(Q, float3(-0.57735,  0.57735,  0.57735)) * (1.0 / 20.0);
float u2 = dot(Q, float3( 0.52573, -0.85065,  0.00000)) * (1.0 / 18.5);
float u3 = dot(Q, float3( 0.00000,  0.52573, -0.85065)) * (1.0 / 25.5);
float4 Cell = floor(float4(u0, u1, u2, u3));
float H1 = frac(sin(dot(Cell, float4(127.1, 311.7, 74.7, 191.3))) * 43758.5453);
float H2 = frac(sin(dot(Cell, float4(269.5, 183.3, 246.1, 113.7))) * 43758.5453);

const float3 LocalPavilion[12] = {
    float3( 0.656,  0.000, 0.755),
    float3( 0.464,  0.464, 0.755),
    float3( 0.000,  0.656, 0.755),
    float3(-0.464,  0.464, 0.755),
    float3(-0.656,  0.000, 0.755),
    float3(-0.464, -0.464, 0.755),
    float3( 0.000, -0.656, 0.755),
    float3( 0.464, -0.464, 0.755),
    float3( 0.707,  0.293, 0.643),
    float3(-0.293,  0.707, 0.643),
    float3(-0.707, -0.293, 0.643),
    float3( 0.293, -0.707, 0.643)
};
int Idx1 = (int)min(floor(H1 * 12.0), 11.0);
int Idx2 = (Idx1 + 4 + (int)min(floor(H2 * 5.0), 4.0)) % 12;
float3 P1 = LocalPavilion[Idx1];
float3 P2 = LocalPavilion[Idx2];
float3 Back1 = normalize(P1.x * TAxis + P1.y * BAxis + P1.z * N);
float3 Back2 = normalize(P2.x * TAxis + P2.y * BAxis + P2.z * N);
float3 R2 = reflect(reflect(T, Back1), Back2);

// Project both the macro outer crystal normal and the per-polygon internal ray deflection into view space.
float2 OuterView = float2(dot(N, ResolvedView.ViewRight), dot(N, ResolvedView.ViewUp));
float2 FacetView = float2(dot(Back1, ResolvedView.ViewRight), dot(Back1, ResolvedView.ViewUp));
float2 BounceView = float2(dot(R2, ResolvedView.ViewRight), dot(R2, ResolvedView.ViewUp));
// Scale gently with camera distance so close-ups shatter the horizon cleanly without oversized far-distance grabs.
float DistScale = clamp(320.0 / max(Pixel, 90.0), 0.32, 1.25);
return (OuterView * 0.68 + FacetView * 0.92 + BounceView * 0.36) * 1.15 * DistScale * saturate(CrystalOptical);"""


def build_water_web_texture():
    """Build the shared linear data map in the project, including its mip chain."""
    import water_web_texture
    importlib.reload(water_web_texture)
    texture = import_linear_map('T_CreatureWaterWeb', water_web_texture.water_web_png())
    print('CREATURE_WATER_WEB_READY ' + texture.get_path_name())
    return texture


def build_translucent():
    """M_CreaturePilotPbrTranslucent: the shipped M_CreaturePilotPbr duplicated and made translucent (lit per pixel,
    writing velocity), its opacity FRONT_SURFACE. A payload's fx.json translucency (fx-3) draws its body on it
    (the shadow Virindi at 0.4, CrystalOptical=0, WaterOptical=0). Setting crystal_optical above 0 enables diamond
    optics (the Diamond Golem); setting water_optical above 0 enables animated 3D water-ripple normals, curved
    IOR 1.333 lens refraction, sky/ground Fresnel reflections and spatially localized
    aeration on the swept volume (the Water Golem)."""
    edit = unreal.MaterialEditingLibrary
    source = ROOT + '/M_CreaturePilotPbr'
    target = ROOT + '/M_CreaturePilotPbrTranslucent'
    web_texture = build_water_web_texture()
    if unreal.EditorAssetLibrary.does_asset_exist(target):
        unreal.EditorAssetLibrary.delete_asset(target)
    material = unreal.EditorAssetLibrary.duplicate_asset(source, target)
    if material is None:
        raise RuntimeError('Could not duplicate ' + source)
    with batch(material) as graph:
        orig_base_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
        orig_base_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_BASE_COLOR)
        orig_rough_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_ROUGHNESS)
        orig_rough_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_ROUGHNESS)
        orig_spec_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_SPECULAR)
        orig_spec_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_SPECULAR)
        orig_normal_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_NORMAL)
        orig_normal_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_NORMAL)
        orig_emissive_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        orig_emissive_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        orig_wpo_node = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        orig_wpo_pin = edit.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        if orig_normal_node is None or orig_rough_node is None or orig_spec_node is None or orig_wpo_node is None:
            raise RuntimeError('Expected M_CreaturePilotPbr inputs (normal/roughness/specular/wpo) to be connected')

        translucency = scalar(material, 'Translucency', 0.4, 200, 1400)
        crystal_optical = scalar(material, 'CrystalOptical', 0.0, 200, 1340)
        water_optical = scalar(material, 'WaterOptical', 0.0, 200, 1280)
        game_time = node(material, unreal.MaterialExpressionTime, -200, 1340)
        time_node = water_flow_time(material, game_time, 0, 1340)
        pixel = node(material, unreal.MaterialExpressionPixelDepth, 200, 1500)
        custom_depth = node(material, unreal.MaterialExpressionSceneTexture, 200, 1600)
        custom_depth.set_editor_property('scene_texture_id', unreal.SceneTextureId.PPI_CUSTOM_DEPTH)
        # The body's centre from the camera and its bounding radius: how near its own surface can be.
        offset = node(material, unreal.MaterialExpressionSubtract, 200, 1800)
        wire(node(material, unreal.MaterialExpressionObjectPositionWS, 0, 1760), '', offset, 'A')
        wire(node(material, unreal.MaterialExpressionCameraPositionWS, 0, 1840), '', offset, 'B')
        radius = node(material, unreal.MaterialExpressionObjectRadius, 200, 1900)
        face_sign = node(material, unreal.MaterialExpressionTwoSidedSign, 0, 2020)
        camera_ws = node(material, unreal.MaterialExpressionCameraVectorWS, 200, 2060)
        coords = node(material, unreal.MaterialExpressionTextureCoordinate, 0, 2140)
        mask = node(material, unreal.MaterialExpressionTextureSampleParameter2D, 200, 2140)
        mask.set_editor_property('parameter_name', 'RegionMask')
        mask.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
        mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        wire(coords, '', mask, 'UVs')
        pre_pos = interpolated(material, unreal.MaterialExpressionPreSkinnedPosition, 200, 2260)
        exposure = node(material, unreal.MaterialExpressionEyeAdaptationInverse, 200, 2340)

        mask_vs = node(material, unreal.MaterialExpressionTextureSampleParameter2D, 0, 2420)
        mask_vs.set_editor_property('parameter_name', 'RegionMask')
        mask_vs.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
        mask_vs.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        mask_vs.set_editor_property('mip_value_mode', unreal.TextureMipValueMode.TMVM_MIP_LEVEL)
        mask_vs.set_editor_property('const_mip_value', 0.0)
        wire(coords, '', mask_vs, 'UVs')
        web_map = node(material, unreal.MaterialExpressionTextureObject, 0, 2740)
        web_map.set_editor_property('texture', web_texture)
        web_map.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        web = custom(material, 'Water aeration and depth', WATER_WEB, unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                     {'Mask': (mask, 'RGBA'), 'WebMap': web_map,
                      'PrePos': pre_pos, 'Time': time_node, 'WaterOptical': water_optical}, 340, 2700)
        slope = unreal.CustomOutput()
        slope.set_editor_property('output_name', 'Slope')
        slope.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        web.set_editor_property('additional_outputs', [slope])
        water_wpo = custom(material, 'Water slosh WPO', WATER_WPO, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                           {'OrigWpo': (orig_wpo_node, orig_wpo_pin),
                            'Mask': (mask_vs, 'RGBA'),
                            'PrePos': node(material, unreal.MaterialExpressionPreSkinnedPosition, 0, 2500),
                            'NormalWS': node(material, unreal.MaterialExpressionVertexNormalWS, 0, 2560),
                            'ScaleAxis': object_scale(material, 200, 2620),
                            'WaterOptical': water_optical,
                            'Time': time_node}, 520, 2420)

        normal_in = (orig_normal_node, orig_normal_pin)
        ripple_local = custom(material, 'Water ripple local', WATER_RIPPLE_LOCAL,
                              unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                              {'PrePos': pre_pos, 'Time': time_node, 'WaterOptical': water_optical,
                               'Slope': (web, 'Slope'), 'Mask': (mask, 'RGBA')}, 360, 1280)
        ripple_ws = node(material, unreal.MaterialExpressionTransform, 440, 1280)
        ripple_ws.set_editor_property('transform_source_type',
                                      unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        ripple_ws.set_editor_property('transform_type',
                                      unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        wire(ripple_local, '', ripple_ws, '')
        water_normal = custom(material, 'Water optical normal', WATER_NORMAL,
                              unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                              {'NormalWS': normal_in, 'RippleWS': ripple_ws,
                               'FaceSign': face_sign, 'CameraWS': camera_ws,
                               'WaterOptical': water_optical, 'Mask': (mask, 'RGBA')}, 520, 1280)

        opacity = custom(material, 'Front surface opacity', FRONT_SURFACE, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                         {'Web': web, 'Base': (orig_base_node, orig_base_pin),
                          'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset, 'Radius': radius,
                          'Translucency': translucency, 'CrystalOptical': crystal_optical,
                          'WaterOptical': water_optical, 'NormalWS': water_normal,
                          'FaceSign': face_sign, 'CameraWS': camera_ws, 'Mask': (mask, 'RGBA'),
                          'PrePos': pre_pos, 'Time': time_node, 'PulseTime': game_time,
                          'Emissive': (orig_emissive_node, orig_emissive_pin)}, 520, 1450)
        crystal_rough = custom(material, 'Crystal roughness', CRYSTAL_ROUGHNESS, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                               {'Web': web,
                                'Base': (orig_base_node, orig_base_pin),
                                'Rough': (orig_rough_node, orig_rough_pin), 'CrystalOptical': crystal_optical,
                                'WaterOptical': water_optical, 'Mask': (mask, 'RGBA')}, 520, 1700)
        crystal_spec = custom(material, 'Crystal specular', CRYSTAL_SPECULAR, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                              {'Web': web, 'FaceSign': face_sign,
                               'Base': (orig_base_node, orig_base_pin),
                               'Spec': (orig_spec_node, orig_spec_pin), 'CrystalOptical': crystal_optical,
                               'WaterOptical': water_optical, 'Mask': (mask, 'RGBA'),
                               'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset,
                               'Radius': radius, 'PrePos': pre_pos, 'Time': time_node}, 520, 1760)
        crystal_base = custom(material, 'Crystal optical base', CRYSTAL_BASE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                              {'Web': web, 'FaceSign': face_sign,
                               'Base': (orig_base_node, orig_base_pin), 'CrystalOptical': crystal_optical,
                               'WaterOptical': water_optical,
                               'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset, 'Radius': radius,
                               'NormalWS': water_normal, 'CameraWS': camera_ws, 'Mask': (mask, 'RGBA'),
                               'PrePos': pre_pos, 'Time': time_node}, 520, 1840)
        crystal_emissive = custom(material, 'Crystal optical fire', CRYSTAL_EMISSIVE,
                                  unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                                  {'Web': web, 'Base': (orig_base_node, orig_base_pin), 'FaceSign': face_sign,
                                   'Emissive': (orig_emissive_node, orig_emissive_pin),
                                   'CrystalOptical': crystal_optical, 'WaterOptical': water_optical,
                                   'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset, 'Radius': radius,
                                   'NormalWS': water_normal, 'CameraWS': camera_ws, 'Mask': (mask, 'RGBA'),
                                   'PrePos': pre_pos, 'Time': time_node, 'PulseTime': game_time,
                                   'Exposure': exposure}, 520, 2020)
        crystal_refract = custom(material, 'Crystal facet refraction', CRYSTAL_REFRACTION,
                                 unreal.CustomMaterialOutputType.CMOT_FLOAT2,
                                 {'Web': web,
                                  'CrystalOptical': crystal_optical, 'WaterOptical': water_optical,
                                  'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset, 'Radius': radius,
                                  'NormalWS': water_normal, 'BaseNormalWS': normal_in,
                                  'FaceSign': face_sign, 'CameraWS': camera_ws, 'Mask': (mask, 'RGBA'),
                                  'PrePos': pre_pos, 'Time': time_node}, 520, 2200)

        for source_expr, prop in ((opacity, unreal.MaterialProperty.MP_OPACITY),
                                  (water_normal, unreal.MaterialProperty.MP_NORMAL),
                                  (crystal_rough, unreal.MaterialProperty.MP_ROUGHNESS),
                                  (crystal_spec, unreal.MaterialProperty.MP_SPECULAR),
                                  (crystal_base, unreal.MaterialProperty.MP_BASE_COLOR),
                                  (crystal_emissive, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                                  (crystal_refract, unreal.MaterialProperty.MP_REFRACTION),
                                  (water_wpo, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
            if not edit.connect_material_property(source_expr, '', prop):
                raise RuntimeError('Failed translucent crystal connection: ' + str(prop))
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'screen_space_reflections', False)
        quiet(material, 'refraction_method', unreal.RefractionMode.RM_2D_OFFSET)
        quiet(material, 'output_translucent_velocity', True)
        quiet(material, 'allow_translucent_custom_depth_writes', True)
        quiet(material, 'used_with_skeletal_mesh', True)
    if graph.errors:
        raise RuntimeError('Creature translucent material compile failed: ' + str(graph.errors))
    # The weather intent is package metadata, which a duplicate does not carry: take the master's (character).
    import material_weather_intent
    declared = material_weather_intent.exemption(unreal.load_asset(source))
    if declared.startswith('Exempt:'):
        material_weather_intent.exempt(material, declared[len('Exempt:'):])
    material_weather_intent.require(material, target)
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('CREATURE_PBR_TRANSLUCENT_READY ' + material.get_path_name())


if __name__ == '__main__':
    build()
    build_dissolve()
    build_translucent()
    build_saliva()
    build_acid_drool()
    build_blood_drool()
    build_magma_bridge()
    build_magma_spatter()
    build_water_crest()
    build_water_puddle()
    build_water_spray()
    build_water_breakup()
    build_binding()
    build_magic_mote()
    build_prism_ray()
    build_prism_caustics()
    build_stone_dust()
    build_stone_chip()
