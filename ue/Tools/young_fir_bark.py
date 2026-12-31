"""Apply the shared layered fir bark to young fir UVs and joined boughs."""
import unreal

from bark_micro_detail import ensure_bark_micro_detail_mf
from tiered_fir_bark_material import import_fir_bark_textures


def add_bark(tools, root, source, record, material, color, mask_color=None):
    """Replace procedural Voronoi bark on wood vertices with BC7 albedo+roughness, BC5 normal,
    and near-only reusable MF_BarkMicroDetail grain/cracks (skipped beyond ~6 m)."""
    if mask_color is None:
        mask_color = color
    bark_spec = record['bark_textures']
    bc_tex, nm_tex, micro_tex = import_fir_bark_textures(tools, root, source, bark_spec)

    mel = unreal.MaterialEditingLibrary

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def custom(description, code, inputs, output, x, y):
        n = node(unreal.MaterialExpressionCustom, x, y)
        n.set_editor_property('description', description)
        n.set_editor_property('code', code)
        n.set_editor_property('output_type', output)
        pins = []
        for name, src, pin in inputs:
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            pins.append(item)
        n.set_editor_property('inputs', pins)
        for name, src, pin in inputs:
            assert mel.connect_material_expressions(src, pin, n, name)
        return n

    uv0 = node(unreal.MaterialExpressionTextureCoordinate, -1380, -700)
    uv0.set_editor_property('coordinate_index', 0)

    trunk_uv = node(unreal.MaterialExpressionTextureCoordinate, -1380, -460)
    trunk_uv.set_editor_property('coordinate_index', 4)
    kind = unreal.CustomMaterialOutputType

    def sample(tex, uv, y):
        n = node(unreal.MaterialExpressionTextureSample, -1180, y)
        n.set_editor_property('texture', tex)
        if tex == nm_tex:
            n.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        assert mel.connect_material_expressions(uv, '', n, 'UVs')
        return n

    # UV4 continues the bole across the collar. The red wood mask falls
    # from .18 at its foot to .04 on the limb. Leave green needle masks alone.
    arm = sample(bc_tex, uv0, -780)
    parent = sample(bc_tex, trunk_uv, -490)
    # The red ramp spans 13 cm on small boughs and 26 cm on large ones.
    # Finish the hand-off near the first round ring, before the trunk chart
    # starts running across the underside of the limb.
    collar_end = .28 if bark_spec['tile_width_m'] > 4 else .40
    blend = custom(
        'Young fir branch collar',
        'float t = saturate((.18 - Mask.r) / .14);'
        f'return smoothstep(.04, {collar_end:.2f}, t + .024 * sin(107 * UV.x + sin(529 * UV.y)));',
        [('Mask', mask_color, ''), ('UV', trunk_uv, '')], kind.CMOT_FLOAT1, -950, -390)
    pins = [('Arm', arm, 'RGBA'), ('ParentBark', parent, 'RGBA'),
            ('Mask', mask_color, ''), ('Blend', blend, '')]
    base = custom(
        'Carry the trunk furrows around the collar',
        'float3 luma = float3(.2126, .7152, .0722);'
        'float ratio = (dot(luma, ParentBark.rgb) + .015) / (dot(luma, Arm.rgb) + .015);'
        'float carry = lerp(clamp(ratio, .18, 1.15), 1, smoothstep(.18, 1, Blend));'
        'return lerp(Needles.rgb, lerp(ParentBark.rgb, Arm.rgb * carry, Blend), step(Mask.g, Mask.r));',
        pins + [('Needles', color, '')], kind.CMOT_FLOAT3, -640, -580)
    rough = custom(
        'Fir roughness',
        'return lerp(.9, lerp(ParentBark.a, Arm.a, Blend), step(Mask.g, Mask.r));',
        pins, kind.CMOT_FLOAT1, -640, -300)
    assert mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    detail_normal = custom(
        'Collar relief',
        'return normalize(lerp(float3(0,0,1), lerp(TrunkN, LimbN, Blend), step(Mask.g, Mask.r)));',
        [('TrunkN', sample(nm_tex, trunk_uv, -1080), ''),
         ('LimbN', sample(nm_tex, uv0, -1350), ''), ('Blend', blend, ''),
         ('Mask', mask_color, '')], kind.CMOT_FLOAT3, -940, -1000)
    normal = node(unreal.MaterialExpressionTransform, -680, -930)
    normal.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    normal.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    assert mel.connect_material_expressions(detail_normal, '', normal, '')

    material.set_editor_property('tangent_space_normal', False)

    if micro_tex is not None:
        mf_obj = ensure_bark_micro_detail_mf(tools)
        micro_call = node(unreal.MaterialExpressionMaterialFunctionCall, 120, -640)
        micro_call.set_material_function(unreal.load_asset(mf_obj))

        micro_tex_obj = node(unreal.MaterialExpressionTextureObject, -180, -960)
        micro_tex_obj.set_editor_property('texture', micro_tex)

        tiles = round(bark_spec['tile_width_m'] / .32)
        limb_tiles = round(tiles * .54)
        micro_uv = custom(
            'Vertical wood fibres',
            f'return (Blend > .5 ? Limb * {limb_tiles}.0 : Shaft * {tiles}.0) * float2(1,2);',
            [('Shaft', trunk_uv, ''), ('Limb', uv0, ''), ('Blend', blend, '')],
            kind.CMOT_FLOAT2, -180, -780)
        limb_t_ts = node(unreal.MaterialExpressionConstant3Vector, -460, -1080)
        limb_t_ts.set_editor_property('constant', unreal.LinearColor(1.0, 0.0, 0.0, 1.0))
        limb_t_ws = node(unreal.MaterialExpressionTransform, -280, -1080)
        limb_t_ws.set_editor_property(
            'transform_source_type',
            unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
        )
        limb_t_ws.set_editor_property(
            'transform_type',
            unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
        )
        assert mel.connect_material_expressions(limb_t_ts, '', limb_t_ws, '')

        limb_b_ts = node(unreal.MaterialExpressionConstant3Vector, -460, -960)
        limb_b_ts.set_editor_property('constant', unreal.LinearColor(0.0, 1.0, 0.0, 1.0))
        limb_b_ws = node(unreal.MaterialExpressionTransform, -280, -960)
        limb_b_ws.set_editor_property(
            'transform_source_type',
            unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
        )
        limb_b_ws.set_editor_property(
            'transform_type',
            unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
        )
        assert mel.connect_material_expressions(limb_b_ts, '', limb_b_ws, '')

        micro_t_ws, micro_b_ws = limb_t_ws, limb_b_ws
        wood_mask = custom(
            'Suppress detail at the grain transition',
            'return step(Mask.g, Mask.r) * smoothstep(.08,.43,abs(Blend - .5));',
            [('Mask', mask_color, ''), ('Blend', blend, '')], kind.CMOT_FLOAT1, -180, -640)
        # Restrained vertical-fibre strength (~60% of shared default) over 2048x4096 crisp base bark
        albedo_str = node(unreal.MaterialExpressionConstant, -60, -560)
        albedo_str.set_editor_property('r', 0.16)
        normal_str = node(unreal.MaterialExpressionConstant, -60, -480)
        normal_str.set_editor_property('r', 0.30)

        assert mel.connect_material_expressions(base, '', micro_call, 'BaseColor')
        assert mel.connect_material_expressions(normal, '', micro_call, 'WorldNormal')
        assert mel.connect_material_expressions(micro_uv, '', micro_call, 'DetailUV')
        assert mel.connect_material_expressions(micro_t_ws, '', micro_call, 'TangentWS')
        assert mel.connect_material_expressions(micro_b_ws, '', micro_call, 'BitangentWS')
        assert mel.connect_material_expressions(micro_tex_obj, '', micro_call, 'DetailTex')
        assert mel.connect_material_expressions(wood_mask, '', micro_call, 'WoodMask')
        assert mel.connect_material_expressions(albedo_str, '', micro_call, 'AlbedoStrength')
        assert mel.connect_material_expressions(normal_str, '', micro_call, 'NormalStrength')
        assert mel.connect_material_property(micro_call, 'OutBaseColor', unreal.MaterialProperty.MP_BASE_COLOR)
        assert mel.connect_material_property(micro_call, 'OutWorldNormal', unreal.MaterialProperty.MP_NORMAL)
    else:
        assert mel.connect_material_property(base, '', unreal.MaterialProperty.MP_BASE_COLOR)
        assert mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)

    transmission = custom(
        'Conifer needle subsurface mask',
        'return Color.rgb * step(MaskColor.r, MaskColor.g);',
        [('Color', color, ''), ('MaskColor', mask_color, '')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        -200,
        -250,
    )
    assert mel.connect_material_property(transmission, '', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
