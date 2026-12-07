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
WEATHER_MPC = ROOT + '/MPC_AcWeather'
WORLD_MPC = ROOT + '/MPC_AcWorld'

# The variant tint (#3192): one tint per region-mask channel, each reaching as far as its
# palette.json region says (TintRegions; 0 leaves the authored colour). The mask's alpha is how much of that tint
# a texel takes: 1 (every opaque mask) all of it, 0 none, so paint retail never recolours (the Lugian helm's ivory
# horns) keeps its authored colour on every look.
REGION_TINTS = """float3 M = saturate(Mask.rgb);
float L = saturate(1.0 - M.r - M.g - M.b);
float3 One = float3(1.0, 1.0, 1.0);
float3 T = M.r * lerp(One, Skin, Regions.r) + M.g * lerp(One, Cloth, Regions.g) + M.b * lerp(One, Metal, Regions.b) + L * lerp(One, Leather, Regions.a);
return Base * lerp(One, T / max(M.r + M.g + M.b + L, 0.0001), saturate(Mask.a));"""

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
float Breath = 0.5 - 0.5 * cos(6.2831853 * (Time / max(Period, 0.001) + Phase));
float3 Glow = Map.rgb * (1.0 - saturate(Depth) * saturate(1.0 - Map.a) * Breath);
float2 F = (Uv - Rect.xy) / max(Rect.zw - Rect.xy, 1e-6);
float Count = max(Tiles.y, 1);
float2 Footprint = float2(F.x, (F.y + Tiles.x) / Count);
float2 Dx = ddx(Footprint);
float2 Dy = ddy(Footprint);
[branch] if (On <= 0 || any(F < 0) || any(F > 1)) return Glow;
float2 T = float2(F.x, (saturate(F.y) + Tiles.x) / Count);
float4 Face = FaceGlowMap.SampleGrad(FaceGlowMapSampler, T, Dx, Dy);
return lerp(Glow, Face.rgb, saturate(Face.a));"""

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

# Shared mail (#4485): interlocked rings drawn where a payload's mail.png (MailMask) is set, so armour concepts and models
# keep mail as a plain panel. Rings sit on a staggered grid MailPitchCm apart in the mesh's own (pre-skinned)
# centimetres, projected along each local axis and blended by the normal, so they keep one size across UV islands and
# move with the mesh. Returns the local-space normal bend (xyz) and ring cover (w: 1 on a ring's crown, 0 in a gap),
# faded to a flat mid cover where a ring is smaller than a pixel. The base colour (and its palette recolour) shows
# through; the rings only shade it.
MAIL_RINGS = """float Pitch = max(Pitch_, 0.05);
// Derivatives before the branch: how many rings one pixel spans.
float Fade = saturate(1.5 - 6.0 * max(length(fwidth(Position)) / Pitch, 1e-4));
[branch] if (Mask <= 0) return float4(0, 0, 0, 0);
float3 W = pow(abs(Normal), 4);
W /= max(W.x + W.y + W.z, 1e-4);
float3 Bend = 0;
float Cover = 0;
for (int Axis = 0; Axis < 3; ++Axis)
{
    float2 P = (Axis == 0 ? Position.yz : (Axis == 1 ? Position.xz : Position.xy)) / Pitch;
    float Best = 0;
    float2 Slope = 0;
    float Row0 = floor(P.y / 0.5);
    for (int Row = -1; Row <= 1; ++Row)
    {
        float RowIndex = Row0 + Row;
        float Shift = 0.5 * fmod(abs(RowIndex), 2.0);
        float Column0 = floor(P.x - Shift);
        for (int Column = -1; Column <= 2; ++Column)
        {
            float2 Centre = float2(Column0 + Column + Shift, RowIndex * 0.5);
            float2 Offset = P - Centre;
            float Distance = max(length(Offset), 1e-4);
            float T = (Distance - 0.42) / 0.11;
            float Height = sqrt(saturate(1 - T * T));
            if (Height > Best)
            {
                Best = Height;
                Slope = Offset / Distance * (-T / max(Height, 0.2));
            }
        }
    }
    float3 Bend3 = Axis == 0 ? float3(0, Slope.x, Slope.y) : (Axis == 1 ? float3(Slope.x, 0, Slope.y) : float3(Slope.x, Slope.y, 0));
    Bend += W[Axis] * Bend3 * Fade;
    Cover += W[Axis] * lerp(0.55, Best, Fade);
}
return float4(Bend * Mask, Cover);"""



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


def emissive(material, base, face_inputs, base_output=''):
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
    sample = custom(material, 'CreatureGlow', FACE_GLOW, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                    {'EmissiveMap': texture_object(material, 'EmissiveMap', -900, 1020),
                     'FaceGlowMap': texture_object(material, 'FaceGlowMap', -900, 1100), 'Uv': coordinates,
                     'Time': node(material, unreal.MaterialExpressionTime, -900, 1180),
                     'Where': node(material, unreal.MaterialExpressionObjectPositionWS, -900, 1240),
                     'Period': scalar(material, 'GlowPulsePeriod', 4.0, -900, 1300),
                     'Depth': scalar(material, 'GlowPulseDepth', 0.0, -900, 1360),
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
    """The authored payload's four map samples (BaseColor, NormalMap, RoughnessMap, MetallicMap, keyed by parameter
    name), its recoloured base colour (recolour(): use it, not the BaseColor sample) and its world-space normal,
    turned to the side the camera sees: the shared front of the PBR masters. Returns (samples, facing, coordinates,
    colour)."""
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


def interpolated(material, kind, x, y):
    """A vertex-shader-only value (the pre-skinned position or normal) carried to the pixel shader."""
    source = node(material, kind, x - 200, y)
    carried = node(material, unreal.MaterialExpressionVertexInterpolator, x, y)
    wire(source, '', carried, '')
    return carried


def mail(material, samples, facing, colour):
    """The shared mail (MAIL_RINGS) over the authored surface (colour: the recoloured base colour): returns (base
    colour, normal, roughness, metallic) expressions, each the authored one where MailMask is black."""
    coordinates = node(material, unreal.MaterialExpressionTextureCoordinate, -900, 1900)
    mask = node(material, unreal.MaterialExpressionTextureSampleParameter2D, -650, 1900)
    mask.set_editor_property('parameter_name', 'MailMask')
    # No mail unless the payload has a mask: a black linear default (mail.png loads linear, bakes to BC4).
    mask.set_editor_property('texture', data_texture('T_CreaturePilotMailDefault', (0, 0, 0, 255)))
    mask.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(coordinates, '', mask, 'UVs')
    rings = custom(material, 'MailRings', MAIL_RINGS, unreal.CustomMaterialOutputType.CMOT_FLOAT4, {
        'Mask': (mask, 'R'),
        'Position': interpolated(material, unreal.MaterialExpressionPreSkinnedPosition, -420, 2000),
        'Normal': interpolated(material, unreal.MaterialExpressionPreSkinnedNormal, -420, 2060),
        'Pitch_': scalar(material, 'MailPitchCm', 1.1, -420, 2120)}, -40, 1960)
    bend_local = node(material, unreal.MaterialExpressionComponentMask, 160, 1960)
    for channel, keep in zip('rgba', (True, True, True, False)):
        bend_local.set_editor_property(channel, keep)
    wire(rings, '', bend_local, '')
    bend_world = node(material, unreal.MaterialExpressionTransform, 340, 1960)
    bend_world.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    bend_world.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    wire(bend_local, '', bend_world, '')
    inputs = {'Base': colour, 'Facing': facing, 'Bend': bend_world, 'Rings': rings,
              'Mask': (mask, 'R'), 'Rough': (samples['RoughnessMap'], 'R'), 'Metal': (samples['MetallicMap'], 'R'),
              'Strength': scalar(material, 'MailBend', 0.6, 340, 2120),
              'RingRough': scalar(material, 'MailRoughness', 0.38, 340, 2180),
              'Gap': scalar(material, 'MailGapShade', 0.3, 340, 2240)}
    # One Custom node per output keeps the blend in one place: each returns its own channel of the mail.
    blend = """float M = saturate(Mask);
float C = saturate(Rings.w);
%s"""
    base = custom(material, 'MailBase', blend % 'return Base * lerp(1, lerp(Gap, 1, C), M);',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 1900)
    normal = custom(material, 'MailNormal', blend % 'return normalize(Facing + Bend * Strength * M);',
                    unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs, 560, 1980)
    roughness = custom(material, 'MailRoughness', blend % 'return lerp(Rough, lerp(0.8, RingRough, C), M);',
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2060)
    metallic = custom(material, 'MailMetallic', blend % 'return lerp(Metal, 0.9 * C, M);',
                      unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs, 560, 2140)
    return base, normal, roughness, metallic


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
        colour, face_inputs = face(material, colour, coordinates)
        mail_base, mail_normal, mail_roughness, mail_metallic = mail(material, samples, facing, colour)
        mask = region_mask(material, coordinates)
        tinted, marks_glow = markings(material, region_tints(material, mail_base, mask, base_output=''), colour, mask,
                                      coordinates)
        if not edit.connect_material_property(tinted, '', unreal.MaterialProperty.MP_BASE_COLOR):
            raise RuntimeError('Failed base colour connection')
        for source, prop in ((mail_roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                             (mail_metallic, unreal.MaterialProperty.MP_METALLIC)):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed material property: ' + str(prop))
        # Preserve the accepted runtime material's nonmetal specular response. UE's
        # default 0.5 adds a pale sheen absent from the surrounding runtime surfaces.
        # The source metallic map still controls the separate metallic reflection.
        specular = node(material, unreal.MaterialExpressionConstant, -220, 760)
        specular.set_editor_property('r', 0.0)
        if not edit.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR):
            raise RuntimeError('Failed specular connection')
        if not edit.connect_material_property(mail_normal, '', unreal.MaterialProperty.MP_NORMAL):
            raise RuntimeError('Failed tangent normal connection')
        glow = node(material, unreal.MaterialExpressionAdd, 440, 1000)
        wire(emissive(material, colour, face_inputs), '', glow, 'A')
        wire(occupant_ambient(material, tinted), '', glow, 'B')
        lit = node(material, unreal.MaterialExpressionAdd, 600, 1060)
        wire(glow, '', lit, 'A')
        wire(marks_glow, '', lit, 'B')
        if not edit.connect_material_property(lit, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed emissive connection')
        if not edit.connect_material_property(fur_wind(material), '',
                                              unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Failed fur wind connection')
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
FRONT_SURFACE = """float Bias = max(2.0, 0.004 * Pixel);
float OwnNearest = dot(Offset, ResolvedView.ViewForward) - Radius;
bool Foreign = Custom.r < OwnNearest - Bias;
float Front = (Foreign || Pixel <= Custom.r + Bias) ? 1.0 : 0.0;
return saturate(1.0 - Translucency) * Front;"""


def build_translucent():
    """M_CreaturePilotPbrTranslucent: the shipped M_CreaturePilotPbr duplicated and made translucent (lit per pixel,
    writing velocity), its opacity FRONT_SURFACE. A payload's fx.json translucency (fx-3) draws its body on it, as
    retail draws a translucent surface (the shadow Virindi, 0x08001347 at 0.4): smooth and front surface only, where the
    dissolve twin's dither reads grainy. It copies the saved master; rebuild it after the master changes."""
    edit = unreal.MaterialEditingLibrary
    source = ROOT + '/M_CreaturePilotPbr'
    target = ROOT + '/M_CreaturePilotPbrTranslucent'
    if unreal.EditorAssetLibrary.does_asset_exist(target):
        unreal.EditorAssetLibrary.delete_asset(target)
    material = unreal.EditorAssetLibrary.duplicate_asset(source, target)
    if material is None:
        raise RuntimeError('Could not duplicate ' + source)
    with batch(material) as graph:
        translucency = scalar(material, 'Translucency', 0.4, 200, 1400)
        pixel = node(material, unreal.MaterialExpressionPixelDepth, 200, 1500)
        custom_depth = node(material, unreal.MaterialExpressionSceneTexture, 200, 1600)
        custom_depth.set_editor_property('scene_texture_id', unreal.SceneTextureId.PPI_CUSTOM_DEPTH)
        # The body's centre from the camera and its bounding radius: how near its own surface can be.
        offset = node(material, unreal.MaterialExpressionSubtract, 200, 1800)
        wire(node(material, unreal.MaterialExpressionObjectPositionWS, 0, 1760), '', offset, 'A')
        wire(node(material, unreal.MaterialExpressionCameraPositionWS, 0, 1840), '', offset, 'B')
        radius = node(material, unreal.MaterialExpressionObjectRadius, 200, 1900)
        opacity = custom(material, 'Front surface opacity', FRONT_SURFACE, unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                         {'Pixel': pixel, 'Custom': (custom_depth, 'Color'), 'Offset': offset, 'Radius': radius,
                          'Translucency': translucency}, 480, 1450)
        if not edit.connect_material_property(opacity, '', unreal.MaterialProperty.MP_OPACITY):
            raise RuntimeError('Failed translucent opacity connection')
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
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
