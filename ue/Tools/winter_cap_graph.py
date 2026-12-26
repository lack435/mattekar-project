"""Winter's resting snow cap on an authored exterior finish (ADR 0062, #7914).

Composed over the finished material -- after the weather stage and its SurfaceTier switches -- so it
shows at every Surface Detail tier, including Off, and with Weather Effects off: it is the season's
settled baseline, not weather. Live snowfall and fresh accumulation stay with the weather stage.

Its strength is MPC_AcWorld.SeasonWinter (the season domain's eased 0..1 weight, which uncovers the cap patch
by patch so it arrives with the ground) times the placement's
winter affinity, which the streamer writes once per outdoor placement into custom primitive data
slot 12 (Util/AcWinterCap.h): the placement's terrain winter cover times its sky exposure at its own
top. Default (or any placement that sampled nothing) multiplies to exactly zero, and every output
then selects its input unchanged, so Winter Off is the material as it was.

Per pixel the cap needs an upward-facing geometric surface (the triangle's own plane, so a roof's
underside and every wall, gable and vertical board stay bare), tapered by a profile's slope range,
and breaks up through stable world-space patches where the cover is partial.
"""
import unreal

from material_graph_edit import batch, interpolated
from snow_glint_graph import SNOW_SHADING_INCLUDE, apply_surface_glints, is_glint_output
import precision_field
import surface_weather_graph as weather

RUNTIME = '/Game/Mattekar/RuntimeContent'
WORLD_MPC = RUNTIME + '/MPC_AcWorld'
COVERAGE_DEFAULT = RUNTIME + '/T_AcCoverageDefault'
AFFINITY = 'WinterCapAffinity'
AFFINITY_DATA_INDEX = 12  # AcPrimitiveDataSlots::WinterAffinity
STEEP_AFFINITY = 'WinterCapSteepAffinity'  # the placement's, while a snow layer lies on the roof and AFFINITY is 0
STEEP_AFFINITY_DATA_INDEX = 28  # AcPrimitiveDataSlots::WinterSteepAffinity
SKY_FILL = 'WinterCapSkyFill'
SKY_FILL_DATA_INDEX = 22  # AcPrimitiveDataSlots::WinterCapSkyFill
UPRIGHT = 'WinterCapUpright'  # On finishes that cover walls too: UAcWinterRoofSnow never relights a piece that wears one
MARKER = 'Winter resting snow cap'

# slope: geometric N.z where the cap starts and reaches full; amount: the cap's opacity at full
# cover; edge: how far partial cover breaks into patches; coverage: also test the bound ACCV
# exposure per pixel (bound exterior finishes, so rails and ledges under an eave stay bare);
# shade: how dark the finish's own dark texels shade the snow (floor) and how bright a texel must be
# to leave it unshaded (1 / gain); relief: how far the full cap flattens the finish's normal, thin to
# thick.
_MODELLED = dict(shade=(0.97, 5.0), relief=(0.90, 1.0))
PROFILES = {
    # Steep modelled shingle: the tavern's pitch is about 55 degrees (N.z 0.57), which must read white.
    'shingle': dict(slope=(0.20, 0.48), amount=1.0, edge=0.24, coverage=False, **_MODELLED),
    # Finishes that cover walls as well as a roof (the Sho eaves and thatch, a building's baked far model). The meshes
    # share a vertex normal between a roof and the wall under its eave, so an upright face stays bare whatever its
    # normal says.
    'shingle_and_walls': dict(slope=(0.20, 0.48), amount=1.0, edge=0.24, coverage=True, upright=True, **_MODELLED),
    'thatch_and_walls': dict(slope=(0.22, 0.48), amount=0.98, edge=0.32, coverage=True, upright=True, **_MODELLED),
    # Roofs that nothing overhangs, or whose owner binds no landblock coverage (the fort and castle kits, whose parts
    # under a roof wear sheltered finishes of their own).
    'open_roof_and_walls': dict(slope=(0.20, 0.48), amount=1.0, edge=0.24, coverage=False, upright=True, **_MODELLED),
    # The forts' cleft masonry: the tops of walls, merlons and sills. beds: a wall's own stones stay bare, whose level
    # beds would stripe every course of a tower in lines a pixel wide.
    'open_masonry': dict(slope=(0.80, 0.95), amount=0.90, edge=0.55, coverage=False, upright=True, beds=True,
                         shade=(0.85, 5.0), relief=(0.65, 0.95)),
    # Shingles painted on a flat roof plane (the remastered town houses): no modelled courses catch
    # the light, so the courses' dark gaps and normal relief must read through the snow instead.
    'painted_shingle': dict(slope=(0.24, 0.50), amount=0.99, edge=0.28, coverage=False,
                            shade=(0.87, 20.0), relief=(0.75, 0.90)),
    # Thatch is steeper and rougher: a softer cap that keeps more of the reed showing through.
    'thatch': dict(slope=(0.22, 0.48), amount=0.98, edge=0.32, coverage=False, **_MODELLED),
    # Rails, sign tops, the well's cap and ledges: thin and broken, only on near-level tops.
    'ledge': dict(slope=(0.80, 0.95), amount=0.72, edge=0.55, coverage=True,
                  shade=(0.80, 5.0), relief=(0.65, 0.95)),
    # A free-standing fitting (a street lamp's roof, arm and collar) that wears no snow slab. Its placement's sky
    # exposure is enough: nothing on it stands under an eave, and its owner binds no landblock coverage.
    'fixture': dict(slope=(0.40, 0.72), amount=0.94, edge=0.45, coverage=False,
                    shade=(0.90, 5.0), relief=(0.85, 1.0)),
    # Carved figures: level shoulders fill, a hood's slope holds a broken cover, faces stay bare.
    'carving': dict(slope=(0.34, 0.72), amount=0.90, edge=0.45, coverage=True,
                    shade=(0.80, 5.0), relief=(0.65, 0.95)),
    # Hewn points about 70 degrees steep (N.z 0.33) hold broken snow; the beams under them, a full ledge.
    'point': dict(slope=(0.16, 0.62), amount=0.92, edge=0.50, coverage=True,
                  shade=(0.80, 5.0), relief=(0.55, 0.95)),
}

PATCH_HLSL = """\
// Two octaves of world-space value noise on a top-down metre grid, hashed on integer cells so it
// stays stable at any distance from the world origin.
float2 Q = WorldPos.xy * 0.01;
float Patches = 0.0;
float Weight = 0.65;
float Scale = 0.55;
float Footprint = max(length(ddx(Q)), length(ddy(Q)));
[unroll] for (int Octave = 0; Octave < 2; ++Octave)
{
    float2 P = Q * Scale + Octave * 17.31;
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
    float Value = lerp(lerp(Corner[0], Corner[1], F.x), lerp(Corner[2], Corner[3], F.x), F.y);
    // Far away a fine octave would shimmer: fade it to its mean.
    Value = lerp(Value, 0.5, smoothstep(0.25, 0.8, Footprint * Scale));
    Patches += Value * Weight;
    Weight = 0.35;
    Scale = 2.1;
}
"""

REVEAL_HLSL = """\
// The season uncovers the cap patch by patch across the whole ease, as the ground's breakup does (#8097):
// each patch has its own point on the season weight, whatever the placement's affinity, so the roofs whiten
// with the ground instead of all at once. Every patch is whole by 0.98, so a full Winter is the full cap.
float RevealAt = 0.03 + 0.75 * smoothstep(0.2, 0.8, 1.0 - Patches);
float Reveal = smoothstep(RevealAt, RevealAt + 0.2, Winter);
"""

COVER_HLSL = """
float Uniform = saturate(max(Affinity, SteepAffinity)) * saturate(Exposure);
float Winter = saturate(Season);
[branch] if (Winter * Uniform <= 0.0) return float2(0.0, 0.5);
float Slope = smoothstep(SlopeMin, SlopeMax, Geo.z);
// Under a snow layer the paint stays only where the roof is too steep for the layer (#9645), which starts at a normal
// Z of 0.42 (AcWinterRoofSnowMesh::FSettings::BareSlope). The layer reads the pitch over the drops between the courses
// too: shingles that lie at 0.49 (the general stores' cross gable) are already too steep for it.
if (Affinity <= 0.0) Slope *= 1.0 - smoothstep(0.50, 0.56, Geo.z);
if (Slope <= 0.0) return float2(0.0, 0.5);
""" + PATCH_HLSL + """\
float Cover = Uniform * Slope;
float Threshold = Edge * (1.0 - Patches);
// Even a full cover lies thinner in places: a little of the finish reads through there.
// Broad roofs replace a solid slab at range. Keep the same average albedo
// there, leaving the more broken dusting on small exposed ledges.
float Depth = lerp(MinDepth, 1.0, smoothstep(0.30, 0.70, Patches));
""" + REVEAL_HLSL + """\
float Alpha = smoothstep(Threshold, Threshold + 0.35, Cover) * Amount * Depth * Reveal;
return float2(Alpha, Patches);
"""

# The snow itself is the shared settled snow (AcSnowShading.ush, #7939), so a roof reads as the same snow as the
# ground below it in the same light: its albedo, the sky's blue where the roof turns from the sun, its sheen.
COLOR_HLSL = """
if (Alpha <= 0.0) return Base;
float3 Snow = AcSnowAlbedo * lerp(0.90, 1.0, saturate(Patches));
// The finish's own dark gaps between shingles or reeds settle as faint shading in the snow, so a
// roof whose courses are painted rather than modelled still reads as snow on a roof.
Snow *= lerp(ShadeFloor, 1.0, saturate(dot(Base, float3(0.30, 0.59, 0.11)) * ShadeGain));
Snow = AcSnowShadeAlbedo(Snow, Geo, 1.0, Parameters.CameraVector);
return lerp(Base, Snow, Alpha);
"""

# A roof in one mesh with its walls takes their share of the sky light, about a quarter, where the slab, the ground and
# a roof piece of its own take all of it. The snow gives itself the rest (Fill, from UAcWinterRoofSnow), as light the
# mesh's own lighting leaves out: the walls stay as they are. Not into Lumen's cards, which hold the whole of it.
SKY_FILL_HLSL = '''
// Value may be a scalar, so the light needs a colour of its own.
float3 Light = 0.0;
#if !LUMEN_CARD_CAPTURE
[branch] if (Alpha * Fill > 0.0)
{
    // The game's outdoor sky light is a white cube: one colour from every side, SkyLightColor. Lumen's gather gives
    // a surface under it twice that (measured on the slab, at low sun and at night), so the snow adds as much.
    // Occlusion may arrive as the wider node behind the channel (the fort finishes), which reads its first value.
    Light = Alpha * Fill * Occlusion.x * Snow * (2.0 * View.SkyLightColor.rgb);
}
#endif
return Value + Light;
'''

SCALAR_HLSL = 'return Alpha > 0.0 ? lerp(Value, Target, Alpha) : Value;'
# Roughness and specular take the shared snow's (Target is unused there).
SNOW_SCALAR_HLSL = {
    'MP_ROUGHNESS': 'return Alpha > 0.0 ? lerp(Value, AC_SNOW_ROUGHNESS, Alpha) : Value;',
    'MP_SPECULAR': 'return Alpha > 0.0 ? lerp(Value, AC_SNOW_SPECULAR, Alpha) : Value;',
}

# The snow blankets the shingle courses and reed clumps: a trace of their relief stays under the
# full cap, so a texture-only shingle roof still reads as snow on shingles rather than a flat card,
# and more of it reads through where the cap lies thin.
NORMAL_HLSL = """
if (Alpha <= 0.0) return N;
return normalize(lerp(N, Flat, saturate(Alpha * lerp(ReliefThin, ReliefThick, saturate(Patches)))));
"""

# The surface's smoothed direction, turned to the side the camera sees: a vertex normal is
# shared across a thatch clump or a shingle course, so the cap follows the roof plane instead of
# breaking on every small facet, and the triangle's own plane says which side is in view, so a
# two-sided roof's underside still reads downward and stays bare.
GEOMETRY_HLSL = """
float3 G = normalize(cross(ddy(P), ddx(P)));
if (dot(G, Camera) < 0.0) G = -G;
float3 V = normalize(Vertex);
return dot(V, G) < 0.0 ? -V : V;
"""
UPRIGHT_HLSL = GEOMETRY_HLSL.replace('return dot(V, G) < 0.0 ? -V : V;', '''V = dot(V, G) < 0.0 ? -V : V;
return normalize(lerp(G, V, smoothstep(0.10, Upright, G.z)));''')
# The fort kits map every face of a stone: a cleft stone's front to U .05...95, V 0..1, a dressed block's six faces to
# U .21...79, V .18...82 (U's whole part is the finish). A stone in a wall shows no more than its rim upward, a block
# on a wall's top the middle of its upper face. Plain coping and cores, tops all, sit at one point: U .5, V 0.
BEDS_HLSL = """float2 Face = float2(frac(UV.x + 0.0001), UV.y);
float Rim = min(min(Face.x - 0.21, 0.79 - Face.x), min(Face.y - 0.18, 0.82 - Face.y));
return Face.y < 0.002 && abs(Face.x - 0.5) < 0.01 ? 1.0 : smoothstep(0.10, 0.16, Rim);"""
CAP_CHANNELS = ('MP_BASE_COLOR', 'MP_ROUGHNESS', 'MP_SPECULAR', 'MP_NORMAL', 'MP_AMBIENT_OCCLUSION',
                'MP_EMISSIVE_COLOR')
KEPT_CHANNELS = CAP_CHANNELS + ('MP_METALLIC', 'MP_OPACITY', 'MP_OPACITY_MASK',
                                'MP_WORLD_POSITION_OFFSET', 'MP_PIXEL_DEPTH_OFFSET', 'MP_SUBSURFACE_COLOR')


def _custom(mat, description, output_type, inputs, code):
    node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionCustom)
    node.set_editor_property('description', description)
    node.set_editor_property('output_type', output_type)
    entries = []
    for name in inputs:
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        entries.append(entry)
    node.set_editor_property('inputs', entries)
    node.set_editor_property('code', code)
    return node


def _connect(source, node, pin):
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, '', node, pin):
        raise RuntimeError('Winter cap: cannot connect ' + pin)


def _constant(mat, value):
    node = unreal.MaterialEditingLibrary.create_material_expression(mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', value)
    return node


def is_composed(mat):
    return any(isinstance(node, unreal.MaterialExpressionCustom) and
               str(node.get_editor_property('description')) == MARKER
               for node in unreal.MaterialEditingLibrary.get_material_expressions(mat))


def _is_cap_output(node):
    return (isinstance(node, unreal.MaterialExpressionCustom) and
            str(node.get_editor_property('description')).startswith('Winter cap'))


def _reachable(mel, mat, roots):
    seen = set()
    stack = [node for node in roots if node]
    while stack:
        node = stack.pop()
        if node in seen:
            continue
        seen.add(node)
        stack.extend(source for source in mel.get_inputs_for_material_expression(mat, node) if source)
    return seen


def strip_winter_cap(mat):
    """Undo compose_winter_cap: reconnect each channel to the source the cap wrapped and delete the
    nodes only the cap read, so a profile can be retuned and composed again."""
    mel = unreal.MaterialEditingLibrary
    channels = [getattr(unreal.MaterialProperty, name) for name in CAP_CHANNELS]
    with batch(mat):
        for channel in channels:
            node = mel.get_material_property_input_node(mat, channel)
            if is_glint_output(node):
                node = mel.get_inputs_for_material_expression(mat, node)[0]
            if not _is_cap_output(node):
                continue
            # Every cap output's first input is the channel's finished value (pinned to one output).
            source = mel.get_inputs_for_material_expression(mat, node)[0]
            if not source or not mel.connect_material_property(source, '', channel):
                raise RuntimeError('Winter cap: cannot restore ' + str(channel))
        caps = [node for node in mel.get_material_expressions(mat) if _is_cap_output(node) or is_glint_output(node)]
        # Only real material inputs: the editing library dereferences null for the others (MP_MAX ...).
        every = [getattr(unreal.MaterialProperty, name, None) for name in KEPT_CHANNELS]
        kept = _reachable(mel, mat, [mel.get_material_property_input_node(mat, channel)
                                     for channel in every if channel is not None])
        for node in _reachable(mel, mat, caps) - kept:
            mel.delete_material_expression(mat, node)
    return mat


def compose_winter_cap(mat, profile, open_sky=None, grip=None):
    """Compose the resting cap over mat's finished base colour, roughness, specular and normal.

    open_sky: an expression, 0 where the finish knows a surface lies under its own overhang.
    grip: an expression, the finish's own hold on the snow, a factor on the cover."""
    settings = PROFILES[profile]
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    if is_composed(mat):
        raise RuntimeError('Winter cap is already composed')
    channels = (prop.MP_BASE_COLOR, prop.MP_ROUGHNESS, prop.MP_SPECULAR, prop.MP_NORMAL)
    if not all(mel.get_material_property_input_node(mat, channel) for channel in channels):
        raise RuntimeError('Winter cap needs complete finished shading')
    with batch(mat):
        color, roughness, specular, normal = (weather.property_source(mat, channel) for channel in channels)
        occlusion = weather.property_source(mat, prop.MP_AMBIENT_OCCLUSION)
        create = lambda cls, x, y: mel.create_material_expression(mat, cls, x, y)

        geometry = _custom(mat, 'Winter cap surface direction', unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                           ('P', 'Camera', 'Vertex') + (('Upright',) if settings.get('upright') else ()),
                           UPRIGHT_HLSL if settings.get('upright') else GEOMETRY_HLSL)
        if settings.get('upright'):
            # The triangle plane's Z from which a face may take its smooth direction.
            leaning = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
            leaning.set_editor_property('parameter_name', UPRIGHT)
            leaning.set_editor_property('default_value', 0.25)
            _connect(leaning, geometry, 'Upright')
        # Interpolated: derivatives of the depth-rebuilt pixel position are noisy (material_graph_edit).
        _connect(interpolated(mat, mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition)),
                 geometry, 'P')
        _connect(mel.create_material_expression(mat, unreal.MaterialExpressionCameraVectorWS), geometry, 'Camera')
        _connect(mel.create_material_expression(mat, unreal.MaterialExpressionVertexNormalWS), geometry, 'Vertex')

        season = mel.create_material_expression(mat, unreal.MaterialExpressionCollectionParameter)
        season.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
        season.set_editor_property('parameter_name', 'SeasonWinter')
        affinity = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        affinity.set_editor_property('parameter_name', AFFINITY)
        affinity.set_editor_property('default_value', 0.0)
        affinity.set_editor_property('use_custom_primitive_data', True)
        affinity.set_editor_property('primitive_data_index', AFFINITY_DATA_INDEX)
        steep = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        for key, value in dict(parameter_name=STEEP_AFFINITY, default_value=0.0, use_custom_primitive_data=True,
                               primitive_data_index=STEEP_AFFINITY_DATA_INDEX).items():
            steep.set_editor_property(key, value)
        if settings['coverage']:
            # Behind the season: outside Winter, or with no cover, the finish does not read the coverage at all.
            snows = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
            _connect(season, snows, 'A')
            either = mel.create_material_expression(mat, unreal.MaterialExpressionAdd)
            _connect(affinity, either, 'A')
            _connect(steep, either, 'B')
            _connect(either, snows, 'B')
            exposure = weather.build_sky_open(mat, WORLD_MPC, COVERAGE_DEFAULT, x=-5200, y=2600, sample_enable=snows)
            # An unbound exterior finish (the gate's default 0) has no landblock coverage: keep it bare.
            gate = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
            gate.set_editor_property('parameter_name', 'AuthoredExterior')
            gate.set_editor_property('default_value', 0.0)
            bound = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
            _connect(exposure, bound, 'A')
            _connect(gate, bound, 'B')
            exposure = bound
        else:
            exposure = _constant(mat, 1.0)
        if open_sky is not None:
            sheltered = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
            _connect(exposure, sheltered, 'A')
            _connect(open_sky, sheltered, 'B')
            exposure = sheltered
        position = precision_field.add_world_position_cm(create, WORLD_MPC, -4800, 2400)

        cover = _custom(mat, MARKER, unreal.CustomMaterialOutputType.CMOT_FLOAT2,
                        ('Season', 'Affinity', 'SteepAffinity', 'Exposure', 'Geo', 'WorldPos', 'SlopeMin', 'SlopeMax',
                         'Amount', 'Edge', 'MinDepth'),
                        COVER_HLSL)
        if settings.get('beds'):
            if grip:
                raise RuntimeError('Winter cap: a profile with beds takes no grip')
            grip = _custom(mat, 'Winter cap stone beds', unreal.CustomMaterialOutputType.CMOT_FLOAT1, ('UV',), BEDS_HLSL)
            _connect(mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate), grip, 'UV')
        if grip:
            entry = unreal.CustomInput()
            entry.set_editor_property('input_name', 'Grip')
            cover.set_editor_property('inputs', [*cover.get_editor_property('inputs'), entry])
            cover.set_editor_property('code', COVER_HLSL.replace('Uniform * Slope;', 'Uniform * Slope * Grip;'))
            _connect(grip, cover, 'Grip')
        # Only dedicated roof pieces can switch the whole component to the snow's
        # sky fill. AcWinterRoofSnow recognizes those finishes by this parameter.
        roof = profile not in ('ledge', 'fixture', 'carving', 'point')
        if not roof:
            minimum = _constant(mat, 0.76)
        else:
            minimum = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
            minimum.set_editor_property('parameter_name', 'WinterRoofMinDepth')
            minimum.set_editor_property('default_value', 0.96)
        for source, pin in ((season, 'Season'), (affinity, 'Affinity'), (steep, 'SteepAffinity'),
                            (exposure, 'Exposure'), (geometry, 'Geo'),
                            (position, 'WorldPos'), (_constant(mat, settings['slope'][0]), 'SlopeMin'),
                            (_constant(mat, settings['slope'][1]), 'SlopeMax'),
                            (_constant(mat, settings['amount']), 'Amount'), (_constant(mat, settings['edge']), 'Edge'),
                            (minimum, 'MinDepth')):
            _connect(source, cover, pin)
        alpha = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask)
        for channel, enabled in (('r', True), ('g', False), ('b', False), ('a', False)):
            alpha.set_editor_property(channel, enabled)
        _connect(cover, alpha, '')
        patches = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask)
        for channel, enabled in (('r', False), ('g', True), ('b', False), ('a', False)):
            patches.set_editor_property(channel, enabled)
        _connect(cover, patches, '')

        capped_color = _custom(mat, 'Winter cap colour', unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                               ('Base', 'Alpha', 'Patches', 'ShadeFloor', 'ShadeGain', 'Geo'), COLOR_HLSL)
        capped_color.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE])
        for source, pin in ((color, 'Base'), (alpha, 'Alpha'), (patches, 'Patches'),
                            (_constant(mat, settings['shade'][0]), 'ShadeFloor'),
                            (_constant(mat, settings['shade'][1]), 'ShadeGain'), (geometry, 'Geo')):
            _connect(source, capped_color, pin)
        outputs = [(capped_color, prop.MP_BASE_COLOR)]
        if roof:
            fill = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
            for key, value in dict(parameter_name=SKY_FILL, default_value=0.0, use_custom_primitive_data=True,
                                   primitive_data_index=SKY_FILL_DATA_INDEX).items():
                fill.set_editor_property(key, value)
            glow = weather.property_source(mat, prop.MP_EMISSIVE_COLOR) or _constant(mat, 0.0)
            lit = _custom(mat, 'Winter cap sky light', unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                          ('Value', 'Snow', 'Alpha', 'Fill', 'Occlusion'), SKY_FILL_HLSL)
            for source, pin in ((glow, 'Value'), (capped_color, 'Snow'), (alpha, 'Alpha'), (fill, 'Fill'),
                                (occlusion if occlusion is not None else _constant(mat, 1.0), 'Occlusion')):
                _connect(source, lit, pin)
            outputs.append((lit, prop.MP_EMISSIVE_COLOR))
        scalars = [(roughness, 0.84, prop.MP_ROUGHNESS), (specular, 0.30, prop.MP_SPECULAR)]
        if occlusion is not None:
            scalars.append((occlusion, 1.0, prop.MP_AMBIENT_OCCLUSION))
        for source, target, channel in scalars:
            shared = next((code for key, code in SNOW_SCALAR_HLSL.items() if key in str(channel)), None)
            node = _custom(mat, 'Winter cap ' + str(channel), unreal.CustomMaterialOutputType.CMOT_FLOAT1,
                           ('Value', 'Target', 'Alpha'), shared or SCALAR_HLSL)
            if shared:
                node.set_editor_property('include_file_paths', [SNOW_SHADING_INCLUDE])
            for value, pin in ((source, 'Value'), (_constant(mat, target), 'Target'), (alpha, 'Alpha')):
                _connect(value, node, pin)
            outputs.append((node, channel))
        # Under the cap the shingle or reed relief softens toward the surface: world space for the
        # authored masters (tangent_space_normal off), the tangent-space up vector otherwise.
        if mat.get_editor_property('tangent_space_normal'):
            flat = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
            flat.set_editor_property('constant', unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
        else:
            flat = geometry
        capped_normal = _custom(mat, 'Winter cap normal', unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                                ('N', 'Flat', 'Alpha', 'Patches', 'ReliefThin', 'ReliefThick'), NORMAL_HLSL)
        for source, pin in ((normal, 'N'), (flat, 'Flat'), (alpha, 'Alpha'), (patches, 'Patches'),
                            (_constant(mat, settings['relief'][0]), 'ReliefThin'),
                            (_constant(mat, settings['relief'][1]), 'ReliefThick')):
            _connect(source, capped_normal, pin)
        outputs.append((capped_normal, prop.MP_NORMAL))
        for node, channel in outputs:
            if not mel.connect_material_property(node, '', channel):
                raise RuntimeError('Winter cap: cannot connect ' + str(channel))
        apply_surface_glints(mat, lambda: position, 'float W = Alpha;', {'Alpha': alpha})
    return mat
