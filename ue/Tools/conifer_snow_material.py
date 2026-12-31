"""Resting snow on authored conifers, driven by a per-vertex weight baked in UV3.y."""
import unreal

SNOW_SHADING_INCLUDE = '/Plugin/AcBridge/Private/AcSnowShading.ush'
PRECISION_INCLUDE = '/Plugin/AcBridge/Private/AcPrecisionField.ush'

# Snow-laden conifers that reuse the approved 0x020003A4 world-space soft snow foot drift
# on their procedural-bark trunk base (matching ground snow and neighbouring 0x020003A4).
FOOT_DRIFT_CONIFERS = ('snow-laden-blue-fir', 'snow-laden-green-fir')
# Match the engine's settled ground snow albedo (AcSnowAlbedo in AcSnowShading.ush)
# so the drift meets the tundra snow with no warm/cool tonal seam in sun or shade.
FOOT_SNOW_COLOR = (0.66, 0.70, 0.76)
FOOT_HOLLOW_COLOR = (0.52, 0.58, 0.68)


def _wood_foot_snow_hlsl(cone_z_min=0.24, foot_only=False, contact_up=0.0):
    """Shared world-space 3D granular snow drift HLSL for conifer wood bases.

    Expects inputs in scope: Surface, Subsurface, Roughness, Specular, Nws, VertN,
    PixelDepth, LocalPos, WorldRelCm, SnowCol, HollowCol, bakedW, and writes
    outBC, outSSS, outRgh, outSpec, outN.
    """
    is_foot_expr = '1.0' if foot_only else '1.0 - smoothstep(100.0, 180.0, LocalPos.z)'
    if contact_up > 0.0:
        cone_z_expr = (
            f'clamp(vn.z + {contact_up:.4g} * (1.0 - smoothstep(-5.0, 26.0, WorldRelCm.z)), '
            f'{cone_z_min:.4g}, 0.68)'
        )
    else:
        cone_z_expr = f'clamp(vn.z, {cone_z_min:.4g}, 0.48)'
    return f"""    // Wood foot & dead-limb snow: bold world-space 3D granular snow matching the tundra ground
    // beside the trunk (36 cm drift hollows + 11 cm crusty clumps + 3.2 cm coarse snow grains +
    // 1.3 cm near grit, zero UV/flare stretch), smooth cylindrical drift base normal (zero sharp
    // vertical flute streaks on grazing edges), matte snow roughness/specular, and thick soft
    // snow pads along the upper bark border without pinholes or dark-rimmed lace holes.
    float pixelDepthCm = max(1.0, PixelDepth);
    float nearDetail = 1.0 - smoothstep(180.0, 700.0, pixelDepthCm);

    // 3D world-space value noise + analytical gradients using Hoskins AcHash13 (zero sine banding)
    float3 w36 = WorldRelCm / 36.0;
    float3 cw0 = floor(w36); float3 fw0 = frac(w36);
    float3 dfw0 = 6.0 * fw0 * (1.0 - fw0); fw0 = fw0 * fw0 * (3.0 - 2.0 * fw0);
    float p000 = AcHash13(cw0 + float3(0,0,0) + 7.0);  float p100 = AcHash13(cw0 + float3(1,0,0) + 7.0);
    float p010 = AcHash13(cw0 + float3(0,1,0) + 7.0);  float p110 = AcHash13(cw0 + float3(1,1,0) + 7.0);
    float p001 = AcHash13(cw0 + float3(0,0,1) + 7.0);  float p101 = AcHash13(cw0 + float3(1,0,1) + 7.0);
    float p011 = AcHash13(cw0 + float3(0,1,1) + 7.0);  float p111 = AcHash13(cw0 + float3(1,1,1) + 7.0);
    float px00 = lerp(p000, p100, fw0.x); float px10 = lerp(p010, p110, fw0.x);
    float px01 = lerp(p001, p101, fw0.x); float px11 = lerp(p011, p111, fw0.x);
    float py0 = lerp(px00, px10, fw0.y);  float py1 = lerp(px01, px11, fw0.y);
    float g36 = lerp(py0, py1, fw0.z);
    float3 dg36 = float3(
        lerp(lerp(p100 - p000, p110 - p010, fw0.y), lerp(p101 - p001, p111 - p011, fw0.y), fw0.z) * dfw0.x,
        lerp(px10 - px00, px11 - px01, fw0.z) * dfw0.y,
        (py1 - py0) * dfw0.z);

    float3 w11 = WorldRelCm / 11.0;
    float3 cw1 = floor(w11); float3 fw1 = frac(w11);
    float3 dfw1 = 6.0 * fw1 * (1.0 - fw1); fw1 = fw1 * fw1 * (3.0 - 2.0 * fw1);
    float a000 = AcHash13(cw1 + float3(0,0,0) + 17.0); float a100 = AcHash13(cw1 + float3(1,0,0) + 17.0);
    float a010 = AcHash13(cw1 + float3(0,1,0) + 17.0); float a110 = AcHash13(cw1 + float3(1,1,0) + 17.0);
    float a001 = AcHash13(cw1 + float3(0,0,1) + 17.0); float a101 = AcHash13(cw1 + float3(1,0,1) + 17.0);
    float a011 = AcHash13(cw1 + float3(0,1,1) + 17.0); float a111 = AcHash13(cw1 + float3(1,1,1) + 17.0);
    float ax00 = lerp(a000, a100, fw1.x); float ax10 = lerp(a010, a110, fw1.x);
    float ax01 = lerp(a001, a101, fw1.x); float ax11 = lerp(a011, a111, fw1.x);
    float ay0 = lerp(ax00, ax10, fw1.y);  float ay1 = lerp(ax01, ax11, fw1.y);
    float g11 = lerp(ay0, ay1, fw1.z);
    float3 dg11 = float3(
        lerp(lerp(a100 - a000, a110 - a010, fw1.y), lerp(a101 - a001, a111 - a011, fw1.y), fw1.z) * dfw1.x,
        lerp(ax10 - ax00, ax11 - ax01, fw1.z) * dfw1.y,
        (ay1 - ay0) * dfw1.z);

    float3 w3 = WorldRelCm / 3.2;
    float3 cw2 = floor(w3); float3 fw2 = frac(w3);
    float3 dfw2 = 6.0 * fw2 * (1.0 - fw2); fw2 = fw2 * fw2 * (3.0 - 2.0 * fw2);
    float b000 = AcHash13(cw2 + float3(0,0,0) + 53.0); float b100 = AcHash13(cw2 + float3(1,0,0) + 53.0);
    float b010 = AcHash13(cw2 + float3(0,1,0) + 53.0); float b110 = AcHash13(cw2 + float3(1,1,0) + 53.0);
    float b001 = AcHash13(cw2 + float3(0,0,1) + 53.0); float b101 = AcHash13(cw2 + float3(1,0,1) + 53.0);
    float b011 = AcHash13(cw2 + float3(0,1,1) + 53.0); float b111 = AcHash13(cw2 + float3(1,1,1) + 53.0);
    float bx00 = lerp(b000, b100, fw2.x); float bx10 = lerp(b010, b110, fw2.x);
    float bx01 = lerp(b001, b101, fw2.x); float bx11 = lerp(b011, b111, fw2.x);
    float by0 = lerp(bx00, bx10, fw2.y);  float by1 = lerp(bx01, bx11, fw2.y);
    float g3 = lerp(by0, by1, fw2.z);
    float3 dg3 = float3(
        lerp(lerp(b100 - b000, b110 - b010, fw2.y), lerp(b101 - b001, b111 - b011, fw2.y), fw2.z) * dfw2.x,
        lerp(bx10 - bx00, bx11 - bx01, fw2.z) * dfw2.y,
        (by1 - by0) * dfw2.z);

    float g13 = 0.5;
    float3 dg13 = float3(0.0, 0.0, 0.0);
    if (nearDetail > 0.01) {{
        float3 w13 = WorldRelCm / 1.3;
        float3 cw3 = floor(w13); float3 fw3 = frac(w13);
        float3 dfw3 = 6.0 * fw3 * (1.0 - fw3); fw3 = fw3 * fw3 * (3.0 - 2.0 * fw3);
        float e000 = AcHash13(cw3 + float3(0,0,0) + 109.0); float e100 = AcHash13(cw3 + float3(1,0,0) + 109.0);
        float e010 = AcHash13(cw3 + float3(0,1,0) + 109.0); float e110 = AcHash13(cw3 + float3(1,1,0) + 109.0);
        float e001 = AcHash13(cw3 + float3(0,0,1) + 109.0); float e101 = AcHash13(cw3 + float3(1,0,1) + 109.0);
        float e011 = AcHash13(cw3 + float3(0,1,1) + 109.0); float e111 = AcHash13(cw3 + float3(1,1,1) + 109.0);
        float ex00 = lerp(e000, e100, fw3.x); float ex10 = lerp(e010, e110, fw3.x);
        float ex01 = lerp(e001, e101, fw3.x); float ex11 = lerp(e011, e111, fw3.x);
        float ey0 = lerp(ex00, ex10, fw3.y);  float ey1 = lerp(ex01, ex11, fw3.y);
        g13 = lerp(ey0, ey1, fw3.z);
        dg13 = float3(
            lerp(lerp(e100 - e000, e110 - e010, fw3.y), lerp(e101 - e001, e111 - e011, fw3.y), fw3.z) * dfw3.x,
            lerp(ex10 - ex00, ex11 - ex01, fw3.z) * dfw3.y,
            (ey1 - ey0) * dfw3.z);
    }}

    // Thick, soft natural snow edge: driven by broad 36 cm + 11 cm snow drift clumps and deep
    // vertical bark furrows only (never high-frequency bark normal Nws.z, which caused lace pinholes).
    float barkLum = dot(Surface, float3(0.299, 0.587, 0.114));
    float deepFurrow = smoothstep(0.032, 0.008, barkLum);
    float hasW = smoothstep(0.05, 0.24, bakedW);
    float driftPad = (g36 - 0.48) * 0.28 + (g11 - 0.48) * 0.24 + (g3 - 0.50) * 0.06;
    float woodSig = bakedW + hasW * (deepFurrow * 0.07 + driftPad - 0.04);
    float woodSnow = smoothstep(0.36, 0.58, woodSig);
    float collarSolid = smoothstep(0.34, 0.66, bakedW);

    // Smooth drifted-snow base normal: on the buried foot collar, match the true radial cone
    // elevation while smoothing away the vertical root-flare flutes. Keeping the true cone
    // elevation ensures dot(snowN, Sun) smoothly reaches zero at the geometric shadow terminator
    // instead of staying lit across self-shadowing polygon strips (which caused bright vertical
    // streaks on grazing edges).
    float3 vn = VertN * rsqrt(max(dot(VertN, VertN), 1e-4));
    float2 radXY = WorldRelCm.xy * rsqrt(max(dot(WorldRelCm.xy, WorldRelCm.xy), 100.0));
    float coneZ = {cone_z_expr};
    float coneR = sqrt(max(1.0 - coneZ * coneZ, 0.04));
    float3 smoothDriftN = float3(radXY * coneR, coneZ);
    smoothDriftN *= rsqrt(max(dot(smoothDriftN, smoothDriftN), 1e-4));
    float isFoot = {is_foot_expr};
    float3 limbUp = float3(vn.xy * 0.55, max(vn.z, 0.0) + 0.84);
    limbUp *= rsqrt(max(dot(limbUp, limbUp), 1e-4));
    float3 baseN = lerp(lerp(vn, limbUp, 0.45), smoothDriftN, isFoot * (0.65 + 0.35 * collarSolid));
    baseN *= rsqrt(max(dot(baseN, baseN), 1e-4));

    // Ground-matched snow crust & grain normal relief projected onto the true tangent plane:
    // crisp enough to read in shade (sideB) without creating dark micro-pits at grazing sun (sideA).
    float3 grad3 = dg36 * 0.28 + dg11 * 0.46 + dg3 * 0.48 + dg13 * (0.40 * nearDetail);
    float3 tangGrad = grad3 - baseN * dot(grad3, baseN);
    // Subtle rounded snow-lip upward bevel at the upper edge so pads look thick on top of bark
    float edgeLip = smoothstep(0.15, 0.55, woodSnow) * (1.0 - smoothstep(0.55, 0.92, woodSnow));
    float3 snowN = baseN - tangGrad + float3(0.0, 0.0, 0.14 * edgeLip);
    snowN *= rsqrt(max(dot(snowN, snowN), 1e-4));

    // Ground-matched snow albedo: gentle drift hollows + fine granular texture (no dark speckles)
    float hollowMix = smoothstep(0.56, 0.18, g36 * 0.55 + g11 * 0.45);
    float crunch = (g11 - 0.5) * 0.34 + (g3 - 0.5) * 0.44 + (g13 - 0.5) * 0.34 * nearDetail;
    float3 baseSnowTone = lerp(SnowCol * lerp(1.0, 1.05, collarSolid), HollowCol * 1.18, hollowMix * 0.20);
    float3 woodSnowCol = AcSnowShadeAlbedo(baseSnowTone * clamp(1.0 + 0.24 * crunch, 0.85, 1.12), snowN, 0.46, Parameters.CameraVector);

    // Lead normal fade ahead of albedo so zero bark normal or dark rim bleeds through snow
    float snowNormW = smoothstep(0.08, 0.42, woodSnow);
    outBC = lerp(Surface, woodSnowCol, woodSnow);
    outSSS = lerp(Subsurface, woodSnowCol * 0.28, woodSnow);
    outRgh = lerp(Roughness, lerp(0.86, 0.96, saturate(0.5 - crunch * 0.6)), woodSnow);
    outSpec = lerp(Specular, lerp(0.14, 0.22, saturate(0.5 + crunch * 0.5)), woodSnow);
    outN = lerp(Nws, snowN, snowNormW);
    outN *= rsqrt(max(dot(outN, outN), 1e-4));"""


# The young firs share upright needle ribbons. Keep the squared-off base
# of each ribbon clear. A little snow wraps around the tips on the back.
_FACING = '''
float2 Shoot = Parameters.TexCoords[0].xy;
// Resolve the green underside up close. Farther away each ribbon
// represents a group of shoots, including the snow on their tops.
float Resolved = 1.0 - smoothstep(275.0,650.0,Parameters.SvPosition.w);
float Up = 1.0 - Resolved * saturate(-Parameters.TwoSidedSign);
'''
SPRAY_FACE = _FACING + '''
float Lip = 1.0 - smoothstep(.03,.18,Shoot.y);
float Top = lerp(.07 + .095*Lip, 1.0, Up);
W *= lerp(1.0, Top*(1.0-Resolved*smoothstep(.86,.965,Shoot.y)), Needle);
'''

# Permanent clumps wrap around the shoot end, with clean needles
# underneath. Increase the width of that lip as the tip gets smaller.
CRUST_FACE = _FACING + '''
float Reach = lerp(.125, .285, smoothstep(165.0,435.0,Parameters.SvPosition.w));
float Lip = 1.0 - smoothstep(Reach-.045, Reach+.045, Shoot.y);
float Top = lerp(Lip, 1.0, Up);
W *= lerp(1.0, Top*(1.0-Resolved*smoothstep(.86,.965,Shoot.y)), Needle);
'''

# The existing albedo and a filtered ripple in spray space break up the
# powder without a second atlas or a world-space pattern sliding in wind.
SPRAY_LIGHT = '''
float NearDetail = saturate(1.0-Parameters.SvPosition.w/1800.0);
float2 Wave = Shoot * float2(96.0, 37.0);
float Relief = sin(Wave.x + 1.6*sin(Wave.y))*cos(Wave.y);
float Grain = saturate(Surface.g*6.0)-.5;
Snow *= lerp(1.0, lerp(.45,1.0,Up)*(1.0 + NearDetail*(.09*Relief+.12*Grain)), Needle);
'''


def snow_weight_code(snow):
    lo, hi = snow['instance_range']
    exposure = '(1.0-UV.y)'
    if 'exponent' in snow:
        exposure = 'pow(saturate(1.0-UV.y),%.4g)' % snow['exponent']
    # Half-metre cells, wrapped to keep the sine argument small at world-scale coordinates.
    return ('float2 C=floor(Origin.xy/50.0); C-=997.0*floor(C/997.0);'
            'float R=frac(sin(dot(C,float2(12.9898,78.233)))*43758.5453);'
            'float W=saturate(%s*%.4g*lerp(%.4g,%.4g,R));' % (exposure, snow['amount'], lo, hi))


def _apply_tiered_fir_snow(material, snow):
    """Rich clumped resting snow for remastered snow-laden-tiered-fir (0x020003A4):
    - Needles: uneven upper-half/spine loading (~55-60% white on exposed sprays), olive green
      outer needle tips and lower edges, blue-grey shaded hollows between needles using the
      existing needle atlas height, needles poking through broken clump edges, AcSnowShadeAlbedo
      lighting match to neighboring snow firs/terrain, and dark green undersides from below.
    - Wood: low uneven windward root-flare drift (0.2-0.5 m) with bark visible down between
      flares, rough crevice-packed snow patches above (zero smooth painted cone), and thin
      patchy snow crust on the upper sky-facing spine of dead limbs.
    """
    mel = unreal.MaterialEditingLibrary

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def prop_src(prop):
        src = mel.get_material_property_input_node(material, prop)
        pin = str(mel.get_material_property_input_node_output_name(material, prop) or '')
        return src, pin

    bc_src, bc_pin = prop_src(unreal.MaterialProperty.MP_BASE_COLOR)
    sss_src, sss_pin = prop_src(unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    rgh_src, rgh_pin = prop_src(unreal.MaterialProperty.MP_ROUGHNESS)
    spec_src, spec_pin = prop_src(unreal.MaterialProperty.MP_SPECULAR)
    nrm_src, nrm_pin = prop_src(unreal.MaterialProperty.MP_NORMAL)

    # Reuse the already-created needle atlas TextureSample node (zero extra texture fetch).
    atlas_sample = next(
        (
            e for e in mel.get_material_expressions(material)
            if isinstance(e, unreal.MaterialExpressionTextureSample)
            and e.get_editor_property('texture') is not None
            and 'Needles' in e.get_editor_property('texture').get_name()
        ),
        None,
    )
    if atlas_sample is None:
        raise RuntimeError('Expected T_TieredFirNeedles TextureSample in ' + material.get_name())

    uv0 = node(unreal.MaterialExpressionTextureCoordinate, 2000, 320)
    uv0.set_editor_property('coordinate_index', 0)
    uv1 = node(unreal.MaterialExpressionTextureCoordinate, 2000, 400)
    uv1.set_editor_property('coordinate_index', 1)
    uv3 = node(unreal.MaterialExpressionTextureCoordinate, 2000, 480)
    uv3.set_editor_property('coordinate_index', 3)
    vcol = node(unreal.MaterialExpressionVertexColor, 2000, 560)
    vert_n = node(unreal.MaterialExpressionVertexNormalWS, 2000, 840)
    pix_depth = node(unreal.MaterialExpressionPixelDepth, 2000, 920)

    wpos = node(unreal.MaterialExpressionWorldPosition, 1800, 640)
    wpos.set_editor_property(
        'world_position_shader_offset',
        unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS,
    )
    local_pos = node(unreal.MaterialExpressionTransformPosition, 2020, 640)
    local_pos.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local_pos.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    assert mel.connect_material_expressions(wpos, '', local_pos, '')

    zero = node(unreal.MaterialExpressionConstant3Vector, 1800, 740)
    origin = node(unreal.MaterialExpressionTransformPosition, 2020, 740)
    origin.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    origin.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    assert mel.connect_material_expressions(zero, '', origin, '')

    # World-space cm relative to tree root: exact metric world scale (zero flare/UV stretch),
    # origin-rebase invariant, and sub-mm float32 precision at any AC coordinate.
    world_rel = node(unreal.MaterialExpressionSubtract, 2220, 680)
    assert mel.connect_material_expressions(wpos, '', world_rel, 'A')
    assert mel.connect_material_expressions(origin, '', world_rel, 'B')

    lo, hi = snow['instance_range']
    snow_col = ','.join('%.4g' % float(v) for v in snow['color'])
    hollow_col = ','.join('%.4g' % float(v) for v in snow.get('hollow_color', [0.46, 0.54, 0.66]))
    amount = float(snow['amount'])

    hlsl = f"""
// Multi-scale 3D value noise helpers (local cm -> m):
// - nMed (2.4 m^-1, ~42 cm): bough-scale snow drift variation
// - nClump (9.5 m^-1, ~10.5 cm): 5-15 cm snow clumps separated by bare green gaps
// - nGrain (34.0 m^-1, ~3 cm) & nMicro (85.0 m^-1, ~1.2 cm): fine snow crystal grain & bump
float3 pM = LocalPos * 0.01;
float3 c1 = floor(pM * 2.4);
float3 f1 = frac(pM * 2.4); f1 = f1 * f1 * (3.0 - 2.0 * f1);
float n000 = frac(sin(dot(c1 + float3(0,0,0), float3(127.1,311.7,74.7))) * 43758.5453);
float n100 = frac(sin(dot(c1 + float3(1,0,0), float3(127.1,311.7,74.7))) * 43758.5453);
float n010 = frac(sin(dot(c1 + float3(0,1,0), float3(127.1,311.7,74.7))) * 43758.5453);
float n110 = frac(sin(dot(c1 + float3(1,1,0), float3(127.1,311.7,74.7))) * 43758.5453);
float n001 = frac(sin(dot(c1 + float3(0,0,1), float3(127.1,311.7,74.7))) * 43758.5453);
float n101 = frac(sin(dot(c1 + float3(1,0,1), float3(127.1,311.7,74.7))) * 43758.5453);
float n011 = frac(sin(dot(c1 + float3(0,1,1), float3(127.1,311.7,74.7))) * 43758.5453);
float n111 = frac(sin(dot(c1 + float3(1,1,1), float3(127.1,311.7,74.7))) * 43758.5453);
float nMed = lerp(
    lerp(lerp(n000, n100, f1.x), lerp(n010, n110, f1.x), f1.y),
    lerp(lerp(n001, n101, f1.x), lerp(n011, n111, f1.x), f1.y),
    f1.z);

float3 c2 = floor(pM * 9.5);
float3 f2 = frac(pM * 9.5);
float3 df2 = 6.0 * f2 * (1.0 - f2);
f2 = f2 * f2 * (3.0 - 2.0 * f2);
float g000 = frac(sin(dot(c2 + float3(0,0,0), float3(269.5,183.3,113.5))) * 43758.5453);
float g100 = frac(sin(dot(c2 + float3(1,0,0), float3(269.5,183.3,113.5))) * 43758.5453);
float g010 = frac(sin(dot(c2 + float3(0,1,0), float3(269.5,183.3,113.5))) * 43758.5453);
float g110 = frac(sin(dot(c2 + float3(1,1,0), float3(269.5,183.3,113.5))) * 43758.5453);
float g001 = frac(sin(dot(c2 + float3(0,0,1), float3(269.5,183.3,113.5))) * 43758.5453);
float g101 = frac(sin(dot(c2 + float3(1,0,1), float3(269.5,183.3,113.5))) * 43758.5453);
float g011 = frac(sin(dot(c2 + float3(0,1,1), float3(269.5,183.3,113.5))) * 43758.5453);
float g111 = frac(sin(dot(c2 + float3(1,1,1), float3(269.5,183.3,113.5))) * 43758.5453);
float gx00 = lerp(g000, g100, f2.x); float gx10 = lerp(g010, g110, f2.x);
float gx01 = lerp(g001, g101, f2.x); float gx11 = lerp(g011, g111, f2.x);
float nClump = lerp(lerp(gx00, gx10, f2.y), lerp(gx01, gx11, f2.y), f2.z);
float dClumpX = lerp(lerp(g100 - g000, g110 - g010, f2.y), lerp(g101 - g001, g111 - g011, f2.y), f2.z) * df2.x;
float dClumpY = lerp(gx10 - gx00, gx11 - gx01, f2.z) * df2.y;

float3 c3 = floor(pM * 34.0);
float3 f3 = frac(pM * 34.0);
float3 df3 = 6.0 * f3 * (1.0 - f3);
f3 = f3 * f3 * (3.0 - 2.0 * f3);
float h000 = frac(sin(dot(c3 + float3(0,0,0), float3(53.1,197.7,373.3))) * 43758.5453);
float h100 = frac(sin(dot(c3 + float3(1,0,0), float3(53.1,197.7,373.3))) * 43758.5453);
float h010 = frac(sin(dot(c3 + float3(0,1,0), float3(53.1,197.7,373.3))) * 43758.5453);
float h110 = frac(sin(dot(c3 + float3(1,1,0), float3(53.1,197.7,373.3))) * 43758.5453);
float h001 = frac(sin(dot(c3 + float3(0,0,1), float3(53.1,197.7,373.3))) * 43758.5453);
float h101 = frac(sin(dot(c3 + float3(1,0,1), float3(53.1,197.7,373.3))) * 43758.5453);
float h011 = frac(sin(dot(c3 + float3(0,1,1), float3(53.1,197.7,373.3))) * 43758.5453);
float h111 = frac(sin(dot(c3 + float3(1,1,1), float3(53.1,197.7,373.3))) * 43758.5453);
float hx00 = lerp(h000, h100, f3.x); float hx10 = lerp(h010, h110, f3.x);
float hx01 = lerp(h001, h101, f3.x); float hx11 = lerp(h011, h111, f3.x);
float nGrain = lerp(lerp(hx00, hx10, f3.y), lerp(hx01, hx11, f3.y), f3.z);
float dGrainX = lerp(lerp(h100 - h000, h110 - h010, f3.y), lerp(h101 - h001, h111 - h011, f3.y), f3.z) * df3.x;
float dGrainY = lerp(hx10 - hx00, hx11 - hx01, f3.z) * df3.y;

// Smooth 3D grain blend for 1 m close-ups (zero Z-slice discontinuities)
float nMicro = frac(nGrain * 2.37 + nClump * 1.13);
nMicro = 0.5 + 0.5 * sin(nMicro * 6.2831853);

// Stable per-tree variation in instance_range so stands mix slightly greener & snowier firs
float2 instCell = floor(Origin.xy / 50.0); instCell -= 997.0 * floor(instCell / 997.0);
float instHash = frac(sin(dot(instCell, float2(12.9898, 78.233))) * 43758.5453);
float instScale = lerp({lo:.4g}, {hi:.4g}, instHash);

float skyVis = saturate(UV3.x);
float bakedW = saturate(1.0 - UV3.y);
float isNeedle = step(MaskColor.r + 0.001, MaskColor.g);
float3 Nws = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-4));
float3 SnowCol = float3({snow_col});
float3 HollowCol = float3({hollow_col});

float3 outBC = Surface;
float3 outSSS = Subsurface;
float outRgh = Roughness;
float outSpec = Specular;
float3 outN = Nws;

if (isNeedle > 0.5) {{
    // Per-strip local U across the 5 strips of T_TieredFirNeedles:
    // [0..196, 196..392, 392..596, 596..740, 740..1024] / 1024
    float u = frac(UV0.x);
    float u0 = 0.0, u1 = 196.0 / 1024.0;
    if (u >= 740.0 / 1024.0) {{ u0 = 740.0 / 1024.0; u1 = 1.0; }}
    else if (u >= 596.0 / 1024.0) {{ u0 = 596.0 / 1024.0; u1 = 740.0 / 1024.0; }}
    else if (u >= 392.0 / 1024.0) {{ u0 = 392.0 / 1024.0; u1 = 596.0 / 1024.0; }}
    else if (u >= 196.0 / 1024.0) {{ u0 = 196.0 / 1024.0; u1 = 392.0 / 1024.0; }}
    float uLoc = saturate((u - u0) / max(1e-4, u1 - u0));
    // uSpine = 0 at central woody spine, 1 at outer needle fringe tips
    float uSpine = abs(uLoc - 0.5) * 2.0;
    // vTip = 0 at inner spray root, 1 at protruding outer tip (glTF flipped V -> 1 - UV0.y)
    float vTip = saturate(1.0 - UV0.y);

    // Muted warm brown-olive bare needles (halfway between R1 & R2 brightness, -28% saturation,
    // shifted slightly toward brown so sunlit tips sit beside Original without reading lime).
    float outerExp = saturate(skyVis * 1.35 + 0.10 + 0.12 * vTip);
    float oliveGain = lerp(1.14, 1.46, outerExp);
    float3 warmOlive = Surface * oliveGain * float3(1.08, 0.98, 0.92);
    float bareLum = dot(warmOlive, float3(0.299, 0.587, 0.114));
    float3 bareBC = lerp(bareLum * float3(1.06, 0.99, 0.85), warmOlive, 0.72);
    float3 bareSSS = lerp(dot(Subsurface, float3(0.299, 0.587, 0.114)) * float3(1.06, 0.99, 0.85),
                          Subsurface * float3(1.08, 0.98, 0.92), 0.72) * (oliveGain * 0.85);

    // Per-bough load variation so some exposed sprays hold clumps, others stay mostly bare olive
    float boughHash = frac(sin(dot(floor(UV1.xy * 12.0), float2(41.3, 289.1))) * 43758.5453);
    float boughLoad = lerp(0.68, 1.24, boughHash);

    // Suppress snow on steep undersides when standing underneath low boughs looking up
    float3 viewN = Nws * Parameters.TwoSidedSign;
    float spireT = smoothstep(1050.0, 1650.0, LocalPos.z);
    float underKeep = lerp(smoothstep(-0.78, -0.35, viewN.z), smoothstep(-0.96, -0.60, viewN.z) * 0.55 + 0.45, spireT);

    // Calibrated linear luminance of T_TieredFirNeedles (p5=0.024, p50=0.055, p95=0.149)
    float ndLum = dot(Atlas.rgb, float3(0.299, 0.587, 0.114));
    float ndT = saturate((ndLum - 0.026) / 0.110);

    // Thick 5-15 cm snow clumps along the central spine with bare olive-green gaps between clumps;
    // outer third of needle fringe (uSpine > 0.60) and spray tips (vTip > 0.64) stay mostly green.
    float spineCore = 1.0 - smoothstep(0.32, 0.88, uSpine);
    float tipDrop = smoothstep(0.56, 0.94, vTip);
    float clumpWave = (nClump - 0.46) * 0.66 + (nMed - 0.50) * 0.30 + (nGrain - 0.50) * 0.14;
    float snowSig = bakedW * ({amount:.4g} * 1.48) * instScale * boughLoad * underKeep * (0.42 + 0.68 * spineCore)
                  - 0.44 * (uSpine * uSpine)
                  - 0.48 * tipDrop
                  + clumpWave
                  + (ndT - 0.42) * 0.24;

    float snowMask = smoothstep(0.32, 0.58, snowSig);

    // Warm cream sunlit snow matching ground & blue firs (R/B within 3%); weaker cool tint strictly in hollows
    float hollowW = pow(1.0 - ndT, 2.2) * 0.34 * (1.0 - 0.45 * snowMask);
    float grainMod = lerp(0.93, 1.06, nGrain * 0.65 + nMicro * 0.35);
    float3 snowBase = lerp(SnowCol * grainMod, HollowCol, hollowW);

    // Snow's own soft domed clump normal + fine crystal grain (safe-normalized against NaN)
    float domeSlope = (uLoc - 0.5) * 0.62;
    float3 cg = float3(dClumpX * 0.65 + dGrainX * 0.26 + domeSlope, dClumpY * 0.65 + dGrainY * 0.26, 1.0);
    float3 cgN = cg * rsqrt(max(dot(cg, cg), 1e-4));
    float3 snv = lerp(Nws, cgN, 0.64);
    float3 snowN = snv * rsqrt(max(dot(snv, snv), 1e-4));
    float3 snowShaded = AcSnowShadeAlbedo(snowBase, snowN, 0.48, Parameters.CameraVector);

    outBC = lerp(bareBC, snowShaded, snowMask);
    outSSS = lerp(bareSSS, snowShaded * 0.38, snowMask);
    outRgh = lerp(Roughness, lerp(0.78, 0.90, nGrain), snowMask);
    float3 onv = lerp(Nws, snowN, snowMask * 0.72);
    outN = onv * rsqrt(max(dot(onv, onv), 1e-4));
}} else {{
{_wood_foot_snow_hlsl(cone_z_min=0.24, foot_only=False)}
}}

OutSubsurface = outSSS;
OutRoughness = outRgh;
OutSpecular = outSpec;
OutNormalWS = outN;
return outBC;
""".strip()

    custom = node(unreal.MaterialExpressionCustom, 2480, 420)
    custom.set_editor_property('description', 'Tiered fir clumped resting snow')
    custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('include_file_paths', [PRECISION_INCLUDE, SNOW_SHADING_INCLUDE])
    custom.set_editor_property('code', hlsl)

    bindings = [
        ('Surface', bc_src, bc_pin),
        ('Subsurface', sss_src, sss_pin),
        ('Roughness', rgh_src, rgh_pin),
        ('Specular', spec_src, spec_pin),
        ('NormalWS', nrm_src, nrm_pin),
        ('VertN', vert_n, ''),
        ('PixelDepth', pix_depth, ''),
        ('Atlas', atlas_sample, 'RGB'),
        ('UV0', uv0, ''),
        ('UV1', uv1, ''),
        ('UV3', uv3, ''),
        ('MaskColor', vcol, ''),
        ('LocalPos', local_pos, ''),
        ('WorldRelCm', world_rel, ''),
        ('Origin', origin, ''),
    ]
    pins = []
    for name, _, _ in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        pins.append(item)
    custom.set_editor_property('inputs', pins)

    extra_outs = []
    for out_name, out_type in (
        ('OutSubsurface', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        ('OutRoughness', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ('OutSpecular', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ('OutNormalWS', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
    ):
        o = unreal.CustomOutput()
        o.set_editor_property('output_name', out_name)
        o.set_editor_property('output_type', out_type)
        extra_outs.append(o)
    custom.set_editor_property('additional_outputs', extra_outs)

    for name, src, pin in bindings:
        assert mel.connect_material_expressions(src, pin, custom, name), f'Failed connecting {name}'

    assert mel.connect_material_property(custom, '', unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(custom, 'OutSubsurface', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    assert mel.connect_material_property(custom, 'OutRoughness', unreal.MaterialProperty.MP_ROUGHNESS)
    assert mel.connect_material_property(custom, 'OutSpecular', unreal.MaterialProperty.MP_SPECULAR)
    assert mel.connect_material_property(custom, 'OutNormalWS', unreal.MaterialProperty.MP_NORMAL)


def _apply_foot_snow_drift(material, snow):
    """Apply the shared 0x020003A4 soft world-space snow foot drift to snow-laden conifer trunks.

    Reuses _wood_foot_snow_hlsl with an asymmetric windward drift profile evaluated in world cm
    above the tree root pivot (WorldRelCm.z), so snow-laden-blue-fir (0x020003A7) and
    snow-laden-green-fir (0x020012FB) sit cleanly beside 0x020003A4 with identical granular snow
    while leaving needles and upper limbs completely untouched.
    """
    mel = unreal.MaterialEditingLibrary
    assert not material.get_editor_property('tangent_space_normal'), (
        'Foot snow drift expects world-space normals (tangent_space_normal=False) on '
        + material.get_name()
    )

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def prop_src(prop, fallback_scalar=None):
        src = mel.get_material_property_input_node(material, prop)
        if src is None and fallback_scalar is not None:
            c = node(unreal.MaterialExpressionConstant, 2650, 740)
            c.set_editor_property('r', float(fallback_scalar))
            return c, ''
        pin = str(mel.get_material_property_input_node_output_name(material, prop) or '')
        return src, pin

    bc_src, bc_pin = prop_src(unreal.MaterialProperty.MP_BASE_COLOR)
    sss_src, sss_pin = prop_src(unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    rgh_src, rgh_pin = prop_src(unreal.MaterialProperty.MP_ROUGHNESS, fallback_scalar=0.8)
    spec_src, spec_pin = prop_src(unreal.MaterialProperty.MP_SPECULAR, fallback_scalar=0.5)
    nrm_src, nrm_pin = prop_src(unreal.MaterialProperty.MP_NORMAL)

    vcol = node(unreal.MaterialExpressionVertexColor, 2620, 560)
    vert_n = node(unreal.MaterialExpressionVertexNormalWS, 2620, 840)
    pix_depth = node(unreal.MaterialExpressionPixelDepth, 2620, 920)

    wpos = node(unreal.MaterialExpressionWorldPosition, 2420, 640)
    wpos.set_editor_property(
        'world_position_shader_offset',
        unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS,
    )
    local_pos = node(unreal.MaterialExpressionTransformPosition, 2620, 640)
    local_pos.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local_pos.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    assert mel.connect_material_expressions(wpos, '', local_pos, '')

    zero = node(unreal.MaterialExpressionConstant3Vector, 2420, 740)
    origin = node(unreal.MaterialExpressionTransformPosition, 2620, 740)
    origin.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    origin.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    assert mel.connect_material_expressions(zero, '', origin, '')

    world_rel = node(unreal.MaterialExpressionSubtract, 2820, 680)
    assert mel.connect_material_expressions(wpos, '', world_rel, 'A')
    assert mel.connect_material_expressions(origin, '', world_rel, 'B')

    snow_col = ','.join('%.4g' % float(v) for v in snow.get('foot_color', FOOT_SNOW_COLOR))
    hollow_col = ','.join('%.4g' % float(v) for v in snow.get('hollow_color', FOOT_HOLLOW_COLOR))

    hlsl = f"""
float isNeedle = step(MaskColor.r + 0.001, MaskColor.g);
float3 Nws = NormalWS * rsqrt(max(dot(NormalWS, NormalWS), 1e-4));
float3 outBC = Surface;
float3 outSSS = Subsurface;
float outRgh = Roughness;
float outSpec = Specular;
float3 outN = Nws;

if (isNeedle < 0.5 && WorldRelCm.z < 165.0) {{
    float3 SnowCol = float3({snow_col});
    float3 HollowCol = float3({hollow_col});

    // Trunk-scaled broad rounded windward bank in world cm above root pivot:
    // broad rounded drift on the windward side (~55-80 cm) thinning smoothly around the flanks
    // to almost bare bark on the lee (~4-12 cm), with subtle soft snow tucked <= 10 cm into
    // two or three deep bark cracks right along the drift edge.
    float2 instCell = floor(Origin.xy / 50.0); instCell -= 997.0 * floor(instCell / 997.0);
    float instHash = frac(sin(dot(instCell, float2(12.9898, 78.233))) * 43758.5453);
    float windAz = 0.85 + (instHash - 0.5) * 0.50;
    float az = atan2(WorldRelCm.y, WorldRelCm.x);
    float windT = 0.5 + 0.5 * cos(az - windAz);
    float driftTop = lerp(4.0, 68.0, pow(windT, 1.15));

    // Broad 65 cm world-space 3D noise for gentle organic top-edge undulation
    float3 w65 = WorldRelCm / 65.0;
    float3 c65 = floor(w65); float3 f65 = frac(w65);
    f65 = f65 * f65 * (3.0 - 2.0 * f65);
    float q000 = AcHash13(c65 + float3(0,0,0) + 31.0); float q100 = AcHash13(c65 + float3(1,0,0) + 31.0);
    float q010 = AcHash13(c65 + float3(0,1,0) + 31.0); float q110 = AcHash13(c65 + float3(1,1,0) + 31.0);
    float q001 = AcHash13(c65 + float3(0,0,1) + 31.0); float q101 = AcHash13(c65 + float3(1,0,1) + 31.0);
    float q011 = AcHash13(c65 + float3(0,1,1) + 31.0); float q111 = AcHash13(c65 + float3(1,1,1) + 31.0);
    float g65 = lerp(
        lerp(lerp(q000, q100, f65.x), lerp(q010, q110, f65.x), f65.y),
        lerp(lerp(q001, q101, f65.x), lerp(q011, q111, f65.x), f65.y),
        f65.z);

    float lobeWave = (
        8.0 * sin(az * 2.0 + instHash * 6.283)
        + (g65 - 0.5) * 26.0
    ) * (0.25 + 0.75 * windT);
    float3 vnPre = VertN * rsqrt(max(dot(VertN, VertN), 1e-4));
    float slopeLedge = max(0.0, vnPre.z - 0.12) * 22.0;
    float barkLumPre = dot(Surface, float3(0.299, 0.587, 0.114));
    float crackRun = smoothstep(0.028, 0.008, barkLumPre)
                   * smoothstep(0.62, 0.85, g65)
                   * pow(windT, 1.5) * 10.0;
    float zTop = driftTop + lobeWave + slopeLedge + crackRun;
    float bakedW = 1.0 - smoothstep(zTop - 24.0, zTop + 16.0, WorldRelCm.z);

    if (bakedW > 0.02) {{
{_wood_foot_snow_hlsl(cone_z_min=0.15, foot_only=True, contact_up=0.35)}
    }}
}}

OutSubsurface = outSSS;
OutRoughness = outRgh;
OutSpecular = outSpec;
OutNormalWS = outN;
return outBC;
""".strip()

    custom = node(unreal.MaterialExpressionCustom, 3040, 420)
    custom.set_editor_property('description', 'Conifer soft snow foot drift')
    custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('include_file_paths', [PRECISION_INCLUDE, SNOW_SHADING_INCLUDE])
    custom.set_editor_property('code', hlsl)

    bindings = [
        ('Surface', bc_src, bc_pin),
        ('Subsurface', sss_src, sss_pin),
        ('Roughness', rgh_src, rgh_pin),
        ('Specular', spec_src, spec_pin),
        ('NormalWS', nrm_src, nrm_pin),
        ('VertN', vert_n, ''),
        ('PixelDepth', pix_depth, ''),
        ('MaskColor', vcol, ''),
        ('LocalPos', local_pos, ''),
        ('WorldRelCm', world_rel, ''),
        ('Origin', origin, ''),
    ]
    pins = []
    for name, _, _ in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        pins.append(item)
    custom.set_editor_property('inputs', pins)

    extra_outs = []
    for out_name, out_type in (
        ('OutSubsurface', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        ('OutRoughness', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ('OutSpecular', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ('OutNormalWS', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
    ):
        o = unreal.CustomOutput()
        o.set_editor_property('output_name', out_name)
        o.set_editor_property('output_type', out_type)
        extra_outs.append(o)
    custom.set_editor_property('additional_outputs', extra_outs)

    for name, src, pin in bindings:
        assert mel.connect_material_expressions(src, pin, custom, name), f'Failed connecting {name}'

    assert mel.connect_material_property(custom, '', unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(custom, 'OutSubsurface', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    assert mel.connect_material_property(custom, 'OutRoughness', unreal.MaterialProperty.MP_ROUGHNESS)
    assert mel.connect_material_property(custom, 'OutSpecular', unreal.MaterialProperty.MP_SPECULAR)
    assert mel.connect_material_property(custom, 'OutNormalWS', unreal.MaterialProperty.MP_NORMAL)


def apply(material, snow, foot_drift=False):
    """Whiten needles and upper wood toward the recipe's snow colour.

    The art-lab bake stores the snow weight in Blender's UV3 V; glTF export flips V and the
    importer keeps it, so the weight here is 1 - UV3.y. 'amount' is a gain, clamped to full
    snow; each placed tree scales it by a stable hash of its world position within
    'instance_range', so a stand mixes greener and snowier crowns. Applied after the wet film
    so rain never darkens the snow."""
    if snow.get('mode') == 'tiered_fir':
        _apply_tiered_fir_snow(material, snow)
        return

    mel = unreal.MaterialEditingLibrary

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    uv = node(unreal.MaterialExpressionTextureCoordinate, 2200, 500)
    uv.set_editor_property('coordinate_index', 3)
    origin = node(unreal.MaterialExpressionTransformPosition, 2200, 620)
    origin.set_editor_property('transform_source_type',
                               unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    origin.set_editor_property('transform_type',
                               unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    assert mel.connect_material_expressions(node(unreal.MaterialExpressionConstant3Vector, 2000, 620),
                                            '', origin, '')
    weight = snow_weight_code(snow)
    bindings = [('UV', uv), ('Origin', origin)]
    if snow.get('crust'):
        # Persist the authored patches year round. Winter expands them slightly
        # onto exposed shoots, including standalone trees with primitive cover.
        from seasonal_vegetation_material import conifer_root_cover, season_inputs
        winter, instance = season_inputs(material, 2600, 900)
        cover = conifer_root_cover(material, instance)
        bindings.extend([('Winter', winter), ('Cover', cover),
                         ('Color', node(unreal.MaterialExpressionVertexColor, 2100, 820))])
        weight += (
            'float Needle=step(Color.r,Color.g);'
            'float Extra=saturate(Winter)*saturate(Cover)*smoothstep(.12,.60,UV.x);'
            'float Patch=smoothstep(.487,.513,W+.036*Extra);'
            'W=lerp(saturate(W*1.65),Patch,Needle);') + CRUST_FACE
    elif foot_drift:
        # Keep vertical trunk bark free of the uniform UV3.y grey veil (black bark cracks stay
        # deep brown-black like 0x020003A4); needles and upper sky-facing limb tops keep W.
        bindings.extend([
            ('Color', node(unreal.MaterialExpressionVertexColor, 2100, 820)),
            ('VertN', node(unreal.MaterialExpressionVertexNormalWS, 2100, 900)),
        ])
        weight += (
            'float Needle=step(Color.r+0.001,Color.g);'
            'float WoodTop=smoothstep(0.45,0.80,VertN.z);'
            'W*=lerp(WoodTop,1.0,Needle);')
    color = ','.join('%.4g' % float(v) for v in snow['color'])
    for prop, tint, y in ((unreal.MaterialProperty.MP_BASE_COLOR, '', 400),
                          (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, '*0.6', 520)):
        source = mel.get_material_property_input_node(material, prop)
        custom = node(unreal.MaterialExpressionCustom, 2500, y)
        custom.set_editor_property('description', 'Conifer resting snow')
        custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        connections = [('Surface', source), *bindings]
        for name, _ in connections:
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            inputs.append(item)
        custom.set_editor_property('inputs', inputs)
        light = ''
        if snow.get('crust'):
            # Shade both albedo and transmission, leaving the top face untouched.
            light = SPRAY_LIGHT + '''
Surface *= lerp(float3(.53,.64,.49), 1.0, 1.0-Needle*(1.0-Up));
'''
        custom.set_editor_property('code', weight + 'float3 Snow=float3(' + color + ');' + light +
                                   'return lerp(Surface,Snow' + tint + ',W);')
        for name, expression in connections:
            assert mel.connect_material_expressions(expression, '', custom, name)
        assert mel.connect_material_property(custom, '', prop)
    if snow.get('crust'):
        from seasonal_vegetation_material import snow_facets
        snow_facets(material, weight, dict(bindings))
    if foot_drift:
        _apply_foot_snow_drift(material, snow)
