"""Materials for baking and rendering hemi-octahedral tree impostors.

`build_master` makes the shared runtime material every impostor instance derives
from; `build_pack_materials` makes the three offline materials that turn the raw
capture atlases into the packed colour, normal and coverage/depth mask textures.
All are rebuilt idempotently, like the tree masters, so a generator change is a
rerun with `bake_tree_impostors.py --rebuild-materials`.
"""
import unreal
from material_graph_edit import clear_expressions

from tree_impostor_math import FRAMES

ROOT = '/Game/Mattekar/Rendition/WorldArt/Impostor'
MASTER = ROOT + '/M_TreeImpostor'
PACK_COLOR = ROOT + '/M_ImpostorPackColor'
PACK_NORMAL = ROOT + '/M_ImpostorPackNormal'
PACK_MASK = ROOT + '/M_ImpostorPackMask'
CLIP = 0.5     # coverage is an area fraction, so the unbiased cut is a half
SHADE = 0.6    # stands in for the self-shadowing a flat card cannot cast on itself

# The decode/encode/basis mappings below mirror tree_impostor_math: keep them in step.
VIEW_DIR_CODE = """
// Direction from the impostor centre to the eye. Shadow depth passes are
// orthographic, so there the eye is the light: the card turns to face it.
float ortho = (ResolvedView.ViewToClip[3][3] >= 1.0) ? 1.0 : 0.0;
float3 persp = normalize(CamPos - CenterW);
return normalize(lerp(persp, -ResolvedView.ViewForward, ortho));
"""

BILLBOARD_CODE = """
// Turn the authored card about the sphere centre so it faces the eye.
float3 d = normalize(ViewDir);
float3 hint = abs(d.z) > 0.999 ? float3(0,1,0) : float3(0,0,1);
float3 r = normalize(cross(d, hint));
float3 u = cross(r, d);
float3 target = CenterW + r * ((CardUV.x - 0.5) * 2.0 * RadiusW)
                        + u * ((0.5 - CardUV.y) * 2.0 * RadiusW);
return target - Original;
"""

SAMPLE_CODE = """
// Pick the three atlas frames around the local view direction and blend them,
// projecting this card point onto each frame's own image plane.
float N = Frames;
float3 d = normalize(ViewDir);
float3 e = d; e.z = max(e.z, 0.0);
e /= (abs(e.x) + abs(e.y) + abs(e.z));
float2 enc = float2(e.x + e.y, e.x - e.y) * 0.5 + 0.5;
float2 g = enc * (N - 1.0);
float2 c = floor(min(g, N - 1.001));
float2 f = g - c;
float2 fr[3]; float w[3];
if (f.x + f.y < 1.0) {
    fr[0] = c; fr[1] = c + float2(1,0); fr[2] = c + float2(0,1);
    w[0] = 1.0 - f.x - f.y; w[1] = f.x; w[2] = f.y;
} else {
    fr[0] = c + float2(1,1); fr[1] = c + float2(0,1); fr[2] = c + float2(1,0);
    w[0] = f.x + f.y - 1.0; w[1] = 1.0 - f.x; w[2] = 1.0 - f.y;
}
float2 dx = ddx(CardUV) / N;
float2 dy = ddy(CardUV) / N;
float4 color = 0; float4 normal = 0; float4 mask = 0;
[unroll] for (int k = 0; k < 3; k++) {
    float2 p2 = fr[k] / (N - 1.0) * 2.0 - 1.0;
    float3 fd = float3((p2.x + p2.y) * 0.5, (p2.x - p2.y) * 0.5, 0.0);
    fd.z = 1.0 - abs(fd.x) - abs(fd.y);
    fd = normalize(fd);
    float3 fh = abs(fd.z) > 0.999 ? float3(0,1,0) : float3(0,0,1);
    float3 fr_ = normalize(cross(fd, fh));
    float3 fu = cross(fr_, fd);
    float2 uv = saturate(float2(dot(P, fr_) / Diameter + 0.5, 0.5 - dot(P, fu) / Diameter));
    float2 auv = (fr[k] + uv) / N;
    color += w[k] * Texture2DSampleGrad(ColorTex, ColorTexSampler, auv, dx, dy);
    normal += w[k] * Texture2DSampleGrad(NormalTex, NormalTexSampler, auv, dx, dy);
    mask += w[k] * Texture2DSampleGrad(MaskTex, MaskTexSampler, auv, dx, dy);
}
Alpha = mask.r;
float3 n = normal.rgb * 2.0 - 1.0;
Normal = normalize(n + float3(0, 0, 1e-4));
Depth = mask.g;
return color.rgb;
"""

# Offline packing. Source/RawDepth are the tiled capture atlases at Super times the
# output resolution: base colour or signed world normal, and scene depth in
# centimetres. Each output texel averages the covered sub-texels under it, so a
# needle spray thinner than a texel still leaves fractional coverage instead of a
# hole. Canvas draws never write alpha, so coverage and depth go to a separate RG
# mask texture. Uncovered texels take the nearest covered neighbourhood's average
# so mip filtering does not pull the card edges toward black or a zero normal.
PACK_CODE = """
int S = (int)Super;
float2 sub = 1.0 / (AtlasPx * Super);
float2 first = UV - 0.5 / AtlasPx + 0.5 * sub;
float4 sum = 0; float depthSum = 0; float count = 0;
[loop] for (int y = 0; y < S; y++) [loop] for (int x = 0; x < S; x++) {
    float2 o = first + float2(x, y) * sub;
    float d = Texture2DSampleLevel(RawDepth, RawDepthSampler, o, 0).r;
    if (d < FarCm) {
        sum += Texture2DSampleLevel(Source, SourceSampler, o, 0); depthSum += d; count += 1.0;
    }
}
Coverage = count / (Super * Super);
if (count == 0.0) {
    [unroll] for (int ny = -2; ny <= 2; ny++) [unroll] for (int nx = -2; nx <= 2; nx++) {
        float2 o = UV + float2(nx, ny) / AtlasPx;
        float d = Texture2DSampleLevel(RawDepth, RawDepthSampler, o, 0).r;
        if (d < FarCm) {
            sum += Texture2DSampleLevel(Source, SourceSampler, o, 0); depthSum += d; count += 1.0;
        }
    }
}
float4 v = count > 0.0 ? sum / count : Fallback;
Depth = count > 0.0 ? saturate((depthSum / count - NearCm) / (FarCm - NearCm)) : 1.0;
return v.rgb;
"""


def _custom(material, description, code, inputs, x, y, outputs=(), out_type=None):
    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property('description', description)
    node.set_editor_property('output_type', out_type or unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    pins = []
    for name, _source, _output in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    node.set_editor_property('inputs', pins)
    extra = []
    for name, kind in outputs:
        out = unreal.CustomOutput()
        out.set_editor_property('output_name', name)
        out.set_editor_property('output_type', kind)
        extra.append(out)
    node.set_editor_property('additional_outputs', extra)
    node.set_editor_property('code', code)
    for name, source, output in inputs:
        assert mel.connect_material_expressions(source, output, node, name), name
    return node


def _clear(material):
    mel = unreal.MaterialEditingLibrary
    for _ in range(16):
        if not mel.get_material_expressions(material):
            return
        clear_expressions(material)
    raise RuntimeError('Material graph did not clear: ' + material.get_name())


def _material(tools, path):
    material = unreal.load_asset(path)
    if material is None:
        folder, name = path.rsplit('/', 1)
        material = tools.create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    _clear(material)
    return material


def build_master(tools):
    """The runtime impostor master. Instances set ImpostorColor, ImpostorNormal,
    ImpostorMask, Frames, RadiusCm and CenterCm."""
    mel = unreal.MaterialEditingLibrary
    material = _material(tools, MASTER)
    material.set_editor_property('two_sided', True)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property('opacity_mask_clip_value', CLIP)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    material.set_editor_property('tangent_space_normal', False)
    mel.set_material_usage(material, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def scalar_param(name, value, x, y):
        n = node(unreal.MaterialExpressionScalarParameter, x, y)
        n.set_editor_property('parameter_name', name)
        n.set_editor_property('default_value', value)
        return n

    def constant(value, x, y):
        n = node(unreal.MaterialExpressionConstant, x, y)
        n.set_editor_property('r', value)
        return n

    center = node(unreal.MaterialExpressionVectorParameter, -1600, -200)
    center.set_editor_property('parameter_name', 'CenterCm')
    center.set_editor_property('default_value', unreal.LinearColor(0, 0, 1000, 0))
    radius = scalar_param('RadiusCm', 1000.0, -1600, -60)
    frames = scalar_param('Frames', float(FRAMES), -1600, 40)
    diameter = node(unreal.MaterialExpressionMultiply, -1400, -60)
    assert mel.connect_material_expressions(radius, '', diameter, 'A')
    assert mel.connect_material_expressions(constant(2.0, -1600, 120), '', diameter, 'B')

    def instance_to_world(source, x, y):
        n = node(unreal.MaterialExpressionTransformPosition, x, y)
        n.set_editor_property('transform_source_type',
                              unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        n.set_editor_property('transform_type',
                              unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        assert mel.connect_material_expressions(source, '', n, '')
        return n

    center_world = instance_to_world(center, -1300, -200)
    # Placed scale, measured like the tree masters do for age-by-scale.
    origin = node(unreal.MaterialExpressionConstant3Vector, -1600, 260)
    up = node(unreal.MaterialExpressionConstant3Vector, -1600, 340)
    up.set_editor_property('constant', unreal.LinearColor(0, 0, 100, 0))
    scale = _custom(material, 'Placed scale', 'return length(Up - Origin) / 100.0;',
                    [('Up', instance_to_world(up, -1400, 340), ''),
                     ('Origin', instance_to_world(origin, -1400, 260), '')],
                    -1200, 300, out_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    radius_world = node(unreal.MaterialExpressionMultiply, -1000, 300)
    assert mel.connect_material_expressions(radius, '', radius_world, 'A')
    assert mel.connect_material_expressions(scale, '', radius_world, 'B')

    camera = node(unreal.MaterialExpressionCameraPositionWS, -1300, -400)
    view_dir = _custom(material, 'Impostor view direction', VIEW_DIR_CODE,
                       [('CamPos', camera, ''), ('CenterW', center_world, '')], -1000, -400)
    card_uv = node(unreal.MaterialExpressionTextureCoordinate, -1000, 500)
    original = node(unreal.MaterialExpressionWorldPosition, -1000, 600)
    original.set_editor_property('world_position_shader_offset',
                                 unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    billboard = _custom(material, 'Impostor billboard', BILLBOARD_CODE,
                        [('ViewDir', view_dir, ''), ('CenterW', center_world, ''),
                         ('RadiusW', radius_world, ''), ('CardUV', card_uv, ''),
                         ('Original', original, '')], -600, 500)
    assert mel.connect_material_property(billboard, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

    def world_to_instance(source, x, y):
        n = node(unreal.MaterialExpressionTransform, x, y)
        n.set_editor_property('transform_source_type',
                              unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        n.set_editor_property('transform_type',
                              unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        assert mel.connect_material_expressions(source, '', n, '')
        return n

    world = node(unreal.MaterialExpressionWorldPosition, -1000, -100)
    offset = node(unreal.MaterialExpressionSubtract, -800, -100)
    assert mel.connect_material_expressions(world, '', offset, 'A')
    assert mel.connect_material_expressions(center_world, '', offset, 'B')
    local_offset = world_to_instance(offset, -600, -100)
    local_view = world_to_instance(view_dir, -600, -300)
    color_tex = node(unreal.MaterialExpressionTextureObjectParameter, -800, 100)
    color_tex.set_editor_property('parameter_name', 'ImpostorColor')
    normal_tex = node(unreal.MaterialExpressionTextureObjectParameter, -800, 200)
    normal_tex.set_editor_property('parameter_name', 'ImpostorNormal')
    mask_tex = node(unreal.MaterialExpressionTextureObjectParameter, -800, 300)
    mask_tex.set_editor_property('parameter_name', 'ImpostorMask')
    kinds = unreal.CustomMaterialOutputType
    sample = _custom(material, 'Impostor frame blend', SAMPLE_CODE,
                     [('ViewDir', local_view, ''), ('P', local_offset, ''),
                      ('CardUV', card_uv, ''), ('Frames', frames, ''), ('Diameter', diameter, ''),
                      ('ColorTex', color_tex, ''), ('NormalTex', normal_tex, ''),
                      ('MaskTex', mask_tex, '')],
                     -300, -100,
                     outputs=(('Alpha', kinds.CMOT_FLOAT1), ('Normal', kinds.CMOT_FLOAT3),
                              ('Depth', kinds.CMOT_FLOAT1)))
    normal_world = node(unreal.MaterialExpressionTransform, 0, 100)
    normal_world.set_editor_property('transform_source_type',
                                     unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    normal_world.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    assert mel.connect_material_expressions(sample, 'Normal', normal_world, '')
    normalized = node(unreal.MaterialExpressionNormalize, 200, 100)
    assert mel.connect_material_expressions(normal_world, '', normalized, '')
    props = unreal.MaterialProperty
    # The mesh shades its own needles; the card is lit as one open surface, so
    # darken it toward the crown's average lit tone and keep transmission modest.
    shade = node(unreal.MaterialExpressionMultiply, 0, -200)
    assert mel.connect_material_expressions(sample, '', shade, 'A')
    assert mel.connect_material_expressions(scalar_param('ShadeScale', SHADE, -200, -250), '', shade, 'B')
    transmission = node(unreal.MaterialExpressionMultiply, 0, -120)
    assert mel.connect_material_expressions(shade, '', transmission, 'A')
    assert mel.connect_material_expressions(constant(.5, -200, -120), '', transmission, 'B')
    assert mel.connect_material_property(shade, '', props.MP_BASE_COLOR)
    assert mel.connect_material_property(transmission, '', props.MP_SUBSURFACE_COLOR)
    assert mel.connect_material_property(sample, 'Alpha', props.MP_OPACITY_MASK)
    assert mel.connect_material_property(normalized, '', props.MP_NORMAL)
    assert mel.connect_material_property(constant(.9, 0, 300), '', props.MP_ROUGHNESS)
    assert mel.connect_material_property(constant(.15, 0, 380), '', props.MP_SPECULAR)
    # Distant crowns darken and dull in rain like the near LODs they replace.
    assert unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True)
    mel.recompile_material(material)
    return material


def _pack_material(tools, path, fallback):
    mel = unreal.MaterialEditingLibrary
    material = _material(tools, path)
    # Opaque unlit RGB: a canvas draw writes RGB faithfully and never alpha.
    material.set_editor_property('material_domain', unreal.MaterialDomain.MD_SURFACE)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_OPAQUE)

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def texture_param(name, x, y):
        n = node(unreal.MaterialExpressionTextureObjectParameter, x, y)
        n.set_editor_property('parameter_name', name)
        return n

    def scalar_param(name, value, x, y):
        n = node(unreal.MaterialExpressionScalarParameter, x, y)
        n.set_editor_property('parameter_name', name)
        n.set_editor_property('default_value', value)
        return n

    fallback_node = node(unreal.MaterialExpressionConstant4Vector, -600, 400)
    fallback_node.set_editor_property('constant', unreal.LinearColor(*fallback))
    kinds = unreal.CustomMaterialOutputType
    pack = _custom(material, 'Pack impostor atlas', PACK_CODE,
                   [('UV', node(unreal.MaterialExpressionTextureCoordinate, -600, -200), ''),
                    ('Source', texture_param('Source', -600, -100), ''),
                    ('RawDepth', texture_param('RawDepth', -600, 0), ''),
                    ('AtlasPx', scalar_param('AtlasPx', 1024.0, -600, 100), ''),
                    ('Super', scalar_param('Super', 1.0, -600, 150), ''),
                    ('NearCm', scalar_param('NearCm', 0.0, -600, 200), ''),
                    ('FarCm', scalar_param('FarCm', 1.0, -600, 300), ''),
                    ('Fallback', fallback_node, '')],
                   -200, 0, outputs=(('Coverage', kinds.CMOT_FLOAT1), ('Depth', kinds.CMOT_FLOAT1)))
    return material, pack


def _finish(material, source, output=''):
    mel = unreal.MaterialEditingLibrary
    assert mel.connect_material_property(source, output, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(material)
    return material


def build_pack_materials(tools):
    """Colour atlas: RGB base colour. Normal atlas: RGB normal*0.5+0.5. Mask atlas:
    R coverage, G depth through the bounding sphere."""
    mel = unreal.MaterialEditingLibrary
    color, pack = _pack_material(tools, PACK_COLOR, (0, 0, 0, 0))
    _finish(color, pack)
    normal, pack = _pack_material(tools, PACK_NORMAL, (0, 0, 0, 0))
    encode = mel.create_material_expression(normal, unreal.MaterialExpressionCustom, 100, 0)
    encode.set_editor_property('description', 'Encode signed normal')
    encode.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    pin = unreal.CustomInput()
    pin.set_editor_property('input_name', 'N')
    encode.set_editor_property('inputs', [pin])
    encode.set_editor_property('code', 'return normalize(N + float3(0, 0, 1e-4)) * 0.5 + 0.5;')
    assert mel.connect_material_expressions(pack, '', encode, 'N')
    _finish(normal, encode)
    mask, pack = _pack_material(tools, PACK_MASK, (0, 0, 0, 0))
    combine = mel.create_material_expression(mask, unreal.MaterialExpressionAppendVector, 100, 0)
    assert mel.connect_material_expressions(pack, 'Coverage', combine, 'A')
    assert mel.connect_material_expressions(pack, 'Depth', combine, 'B')
    _finish(mask, combine)
    return color, normal, mask
