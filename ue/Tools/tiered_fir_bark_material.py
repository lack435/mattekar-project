"""Dedicated textured conifer bark for masters that ship authored bark maps (e.g. M_PerkyTieredFir)."""
import hashlib
import unreal

from bark_micro_detail import ensure_bark_micro_detail_mf, import_micro_detail_texture
from tree_needle_atlas import import_needle_atlas


def _import_bc7_albedo(tools, root, path):
    texture = import_needle_atlas(tools, root, path)
    if texture.get_editor_property('compression_settings') != unreal.TextureCompressionSettings.TC_BC7:
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=True):
        raise RuntimeError('Bark albedo save failed: ' + texture.get_path_name())
    return texture


def _import_normal_map(tools, root, path):
    texture = import_needle_atlas(tools, root, path)
    if texture.get_editor_property('compression_settings') != unreal.TextureCompressionSettings.TC_NORMALMAP:
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
    if texture.get_editor_property('srgb'):
        texture.set_editor_property('srgb', False)
    if not texture.get_editor_property('flip_green_channel'):
        texture.set_editor_property('flip_green_channel', True)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=True):
        raise RuntimeError('Bark normal map save failed: ' + texture.get_path_name())
    return texture


def import_fir_bark_textures(tools, root, source, bark_spec):
    """Validate and load the shared layered and young fir bark maps."""
    bc_path = source / bark_spec['basecolor']
    nm_path = source / bark_spec['normal']
    if hashlib.sha256(bc_path.read_bytes()).hexdigest() != bark_spec['basecolor_sha256']:
        raise ValueError('Bark basecolor sha256 mismatch: ' + str(bc_path))
    if hashlib.sha256(nm_path.read_bytes()).hexdigest() != bark_spec['normal_sha256']:
        raise ValueError('Bark normal sha256 mismatch: ' + str(nm_path))

    bc_tex = _import_bc7_albedo(tools, root, bc_path)
    nm_tex = _import_normal_map(tools, root, nm_path)
    micro_tex = None
    if 'micro' in bark_spec:
        micro_path = source / bark_spec['micro']
        if hashlib.sha256(micro_path.read_bytes()).hexdigest() != bark_spec['micro_sha256']:
            raise ValueError('Bark micro-detail sha256 mismatch: ' + str(micro_path))
        micro_tex = import_micro_detail_texture(tools, root, micro_path)
    return bc_tex, nm_tex, micro_tex


def add_textured_bark(tools, root, source, record, material, color, mask_color=None):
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

    # Per-instance mesh position (cm) via TRANSFORMPOSSOURCE_INSTANCE (essential for ISMs! #2531)
    # so trunk-to-collar bark crossfades identically on every placed instance with zero seam at ring0.
    world_pos = node(unreal.MaterialExpressionWorldPosition, -1560, -420)
    world_pos.set_editor_property(
        'world_position_shader_offset',
        unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS,
    )
    local_pos = node(unreal.MaterialExpressionTransformPosition, -1320, -420)
    local_pos.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local_pos.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    assert mel.connect_material_expressions(world_pos, '', local_pos, '')

    # No frac() here: texture wraps natively, so atan2(-y, x-5)/tau is continuous across az=0
    # and only wraps at az=pi (LocalPos.x < 5 && abs(LocalPos.y) < 18) where SafeTrunkCyl falls back to UV0.
    trunk_uv = custom(
        'Trunk collar cylindrical UV',
        'float u = atan2(-LocalPos.y, LocalPos.x - 5.0) / 6.2831853;'
        'float v = 1.0 - LocalPos.z / 980.0;'
        'return float2(u, v);',
        [('LocalPos', local_pos, '')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT2,
        -1120,
        -420,
    )

    # Along-limb trunk-scale UV (1.15x trunk plate scale, 1:1 conformal on collar -> zero cylindrical smear!)
    collar_trunk_uv = custom(
        'Along-limb trunk-scale bark UV',
        'return UV0 * float2(0.45, 0.45);',
        [('UV0', uv0, '')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT2,
        -1180,
        -760,
    )

    bc_sample = node(unreal.MaterialExpressionTextureSample, -1000, -820)
    bc_sample.set_editor_property('texture', bc_tex)
    bc_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    assert mel.connect_material_expressions(uv0, '', bc_sample, 'UVs')

    nm_sample = node(unreal.MaterialExpressionTextureSample, -1000, -580)
    nm_sample.set_editor_property('texture', nm_tex)
    nm_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    assert mel.connect_material_expressions(uv0, '', nm_sample, 'UVs')

    bc_collar_sample = node(unreal.MaterialExpressionTextureSample, -960, -1040)
    bc_collar_sample.set_editor_property('texture', bc_tex)
    bc_collar_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    assert mel.connect_material_expressions(collar_trunk_uv, '', bc_collar_sample, 'UVs')

    nm_collar_sample = node(unreal.MaterialExpressionTextureSample, -960, -1240)
    nm_collar_sample.set_editor_property('texture', nm_tex)
    nm_collar_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    assert mel.connect_material_expressions(collar_trunk_uv, '', nm_collar_sample, 'UVs')

    nm_collar_ws = node(unreal.MaterialExpressionTransform, -720, -1240)
    nm_collar_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
    )
    nm_collar_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(nm_collar_sample, '', nm_collar_ws, '')

    bc_trunk_sample = node(unreal.MaterialExpressionTextureSample, -900, -340)
    bc_trunk_sample.set_editor_property('texture', bc_tex)
    bc_trunk_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    assert mel.connect_material_expressions(trunk_uv, '', bc_trunk_sample, 'UVs')

    nm_trunk_sample = node(unreal.MaterialExpressionTextureSample, -900, -140)
    nm_trunk_sample.set_editor_property('texture', nm_tex)
    nm_trunk_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    assert mel.connect_material_expressions(trunk_uv, '', nm_trunk_sample, 'UVs')

    trunk_t_local = custom(
        'Trunk cylindrical tangent local',
        'return normalize(float3(LocalPos.y, -(LocalPos.x - 5.0), 0.0));',
        [('LocalPos', local_pos, '')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        -1120,
        -240,
    )
    trunk_t_ws = node(unreal.MaterialExpressionTransform, -900, 40)
    trunk_t_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
    )
    trunk_t_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(trunk_t_local, '', trunk_t_ws, '')

    trunk_b_local = node(unreal.MaterialExpressionConstant3Vector, -1120, 140)
    trunk_b_local.set_editor_property('constant', unreal.LinearColor(0.0, 0.0, -1.0, 1.0))
    trunk_b_ws = node(unreal.MaterialExpressionTransform, -900, 160)
    trunk_b_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
    )
    trunk_b_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(trunk_b_local, '', trunk_b_ws, '')

    nm_ws = node(unreal.MaterialExpressionTransform, -720, -580)
    nm_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
    )
    nm_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(nm_sample, '', nm_ws, '')

    # Shared collar mask helper (inlined into albedo, roughness & normal so plates & fissures align):
    # MaskColor.r encodes metric distance along limb s_m in [0.00, 0.85 m] (0.180 = trunk/ring0, 0.040 = >=0.85 m).
    # 1) Cylindrical TrunkUV only runs on the vertical trunk & ring0->ring1 lip (s_m <= 0.045 m, stretch <= 1.38:1),
    #    then hands off inside bark furrows to conformal CollarTrunkUV (zero sideways smear!).
    # 2) Chunky trunk-scale bark plates (CollarBC) climb 10-40 cm unevenly onto the limb and flake off along
    #    real bark plate edges (PlateBlend), with deep trunk fissures continuing subtly across the edge.
    # 3) Behind that flake edge, finer limb bark stays warm trunk-coloured and weathers gradually to grey
    #    over 40-60 cm (WeatherGrey: s_m 0.18 -> 0.76 m) so there is never a single colour cut line.
    collar_masks = (
        'float s_m = (1.0 - saturate((MaskColor.r - 0.040) / 0.140)) * 0.85;'
        'float isOnLimb = smoothstep(0.003, 0.014, s_m);'
        'float SafeTrunkCyl = (LocalPos.x < 5.0 && abs(LocalPos.y) < 18.0) ? 0.0 : 1.0;'
        'float2 p = UV0 * float2(14.0, 4.5);'
        'float2 i0 = floor(p); float2 f0 = frac(p); f0 = f0 * f0 * (3.0 - 2.0 * f0);'
        'float h00 = frac(sin(dot(i0, float2(127.1, 311.7))) * 43758.5453);'
        'float h10 = frac(sin(dot(i0 + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);'
        'float h01 = frac(sin(dot(i0 + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);'
        'float h11 = frac(sin(dot(i0 + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);'
        'float n1 = lerp(lerp(h00, h10, f0.x), lerp(h01, h11, f0.x), f0.y);'
        'float2 q = UV0 * float2(48.0, 16.0);'
        'float2 j0 = floor(q); float2 g0 = frac(q); g0 = g0 * g0 * (3.0 - 2.0 * g0);'
        'float k00 = frac(sin(dot(j0, float2(269.5, 183.3))) * 43758.5453);'
        'float k10 = frac(sin(dot(j0 + float2(1.0, 0.0), float2(269.5, 183.3))) * 43758.5453);'
        'float k01 = frac(sin(dot(j0 + float2(0.0, 1.0), float2(269.5, 183.3))) * 43758.5453);'
        'float k11 = frac(sin(dot(j0 + float2(1.0, 1.0), float2(269.5, 183.3))) * 43758.5453);'
        'float n2 = lerp(lerp(k00, k10, g0.x), lerp(k01, k11, g0.x), g0.y);'
        'float tr_h = dot(TrunkBC.rgb, float3(0.299, 0.587, 0.114));'
        'float col_h = dot(CollarBC.rgb, float3(0.299, 0.587, 0.114));'
        'float cyl_to_col = smoothstep(0.020, 0.068, s_m + (n1 - 0.5) * 0.024) * isOnLimb;'
        'float cyl_to_col_n = smoothstep(0.020, 0.068, s_m) * isOnLimb;'
        'float lumMatch = clamp((tr_h + 0.015) / (col_h + 0.015), 0.18, 1.15);'
        'float lumCarry = (1.0 - smoothstep(0.035, 0.135, s_m)) * isOnLimb;'
        'float az_wave = 0.5 + 0.30 * sin(UV0.x * 18.0 + LocalPos.z * 0.04) + 0.20 * cos(UV0.x * 31.0 - LocalPos.z * 0.025);'
        'float col_h_norm = saturate((col_h - 0.04) / 0.16);'
        'float reach_m = 0.14 + 0.19 * saturate(az_wave) + (n1 - 0.5) * 0.09 + (col_h_norm - 0.5) * 0.08;'
        'reach_m = clamp(reach_m, 0.08, 0.38);'
        'float PlateBlend = smoothstep(reach_m - 0.036, reach_m + 0.036, s_m) * smoothstep(0.028, 0.068, s_m);'
        'float FissureCarry = smoothstep(0.14, 0.045, col_h) * smoothstep(0.02, 0.08, s_m) * (1.0 - smoothstep(0.24, 0.50, s_m));'
    )

    dead_limb_code = (
        collar_masks
        + 'float3 trunkSrc = (SafeTrunkCyl > 0.5) ? TrunkBC.rgb : BarkBC.rgb;'
        'float3 collarMatched = CollarBC.rgb * lerp(1.0, lumMatch, lumCarry);'
        'float3 trunkClimb = lerp(trunkSrc, collarMatched, cyl_to_col);'
        'float lum = dot(BarkBC.rgb, float3(0.299, 0.587, 0.114));'
        'float WeatherGrey = smoothstep(0.16, 0.74, s_m + (n1 - 0.5) * 0.18 + (lum - 0.12) * 0.22);'
        'float flake = smoothstep(0.60, 0.64, n1 * 0.52 + n2 * 0.30 + lum * 0.85) * smoothstep(0.32, 0.82, WeatherGrey);'
        'float3 warmLimb = BarkBC.rgb * float3(0.95, 0.94, 0.93);'
        'float3 greyBark = lerp(BarkBC.rgb, lum * float3(0.92, 0.89, 0.85), 0.72) * 0.72;'
        'float3 weatheredLimb = lerp(warmLimb, greyBark, WeatherGrey);'
        'float3 grain = lerp(float3(0.11, 0.10, 0.092), float3(0.175, 0.162, 0.148), saturate(lum * 1.75 + (n2 - 0.5) * 0.45));'
        'float3 limbCol = lerp(weatheredLimb, grain, flake * 0.72);'
        'limbCol *= (1.0 - 0.42 * FissureCarry);'
        'float Heartwood = smoothstep(0.11, 0.20, MaskColor.b) * smoothstep(0.08, 0.20, s_m);'
        'float3 splinterWood = float3(0.25, 0.215, 0.175) * (0.76 + 0.44 * n2);'
        'limbCol = lerp(limbCol, splinterWood, Heartwood);'
        'float3 woodCol = lerp(trunkClimb, limbCol, PlateBlend);'
        'return lerp(Color.rgb, woodCol, step(MaskColor.g, MaskColor.r));'
    )

    base = custom(
        'Textured conifer bark albedo',
        dead_limb_code,
        [
            ('Color', color, ''),
            ('BarkBC', bc_sample, 'RGBA'),
            ('CollarBC', bc_collar_sample, 'RGBA'),
            ('TrunkBC', bc_trunk_sample, 'RGBA'),
            ('MaskColor', mask_color, ''),
            ('UV0', uv0, ''),
            ('LocalPos', local_pos, ''),
        ],
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        -420,
        -760,
    )

    rough = custom(
        'Textured conifer bark roughness',
        collar_masks
        + 'float r_src = (SafeTrunkCyl > 0.5) ? TrunkBC.a : BarkBC.a;'
        'float r_climb = lerp(r_src, CollarBC.a, cyl_to_col);'
        'float r_wood = lerp(r_climb, clamp(BarkBC.a - 0.04, 0.80, 0.95), PlateBlend);'
        'return lerp(0.9, r_wood, step(MaskColor.g, MaskColor.r));',
        [
            ('BarkBC', bc_sample, 'RGBA'),
            ('CollarBC', bc_collar_sample, 'RGBA'),
            ('TrunkBC', bc_trunk_sample, 'RGBA'),
            ('MaskColor', mask_color, ''),
            ('UV0', uv0, ''),
            ('LocalPos', local_pos, ''),
        ],
        unreal.CustomMaterialOutputType.CMOT_FLOAT1,
        -420,
        -600,
    )
    assert mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)

    spec = custom(
        'Textured conifer bark specular',
        'return lerp(0.15, 0.08, step(MaskColor.g, MaskColor.r));',
        [('MaskColor', mask_color, '')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT1,
        -420,
        -460,
    )
    assert mel.connect_material_property(spec, '', unreal.MaterialProperty.MP_SPECULAR)

    vert_n = node(unreal.MaterialExpressionVertexNormalWS, -720, -360)
    normal = custom(
        'Textured conifer bark world normal',
        collar_masks
        + 'float3 vn = normalize(VertN);'
        'float3 bn = normalize(BarkN);'
        'float3 cn = normalize(CollarN);'
        'float3 tc = normalize(TrunkT - vn * dot(TrunkT, vn));'
        'float3 bc = normalize(TrunkB - vn * dot(TrunkB, vn));'
        'float3 tr_n = normalize(tc * TrunkNM.x + bc * TrunkNM.y + vn * TrunkNM.z);'
        'float3 n_src = (SafeTrunkCyl > 0.5) ? tr_n : bn;'
        'float3 climb_n = normalize(lerp(n_src, cn, cyl_to_col_n));'
        'float3 limb_n = normalize(lerp(bn, vn, 0.22));'
        'limb_n = normalize(lerp(limb_n, cn, 0.45 * FissureCarry));'
        'float3 woodN = normalize(lerp(climb_n, limb_n, PlateBlend));'
        'return normalize(lerp(vn, woodN, step(MaskColor.g, MaskColor.r)));',
        [
            ('VertN', vert_n, ''),
            ('BarkN', nm_ws, ''),
            ('CollarN', nm_collar_ws, ''),
            ('TrunkNM', nm_trunk_sample, ''),
            ('TrunkBC', bc_trunk_sample, 'RGBA'),
            ('CollarBC', bc_collar_sample, 'RGBA'),
            ('BarkBC', bc_sample, 'RGBA'),
            ('TrunkT', trunk_t_ws, ''),
            ('TrunkB', trunk_b_ws, ''),
            ('MaskColor', mask_color, ''),
            ('UV0', uv0, ''),
            ('LocalPos', local_pos, ''),
        ],
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        -200,
        -440,
    )
    material.set_editor_property('tangent_space_normal', False)

    if micro_tex is not None:
        mf_obj = ensure_bark_micro_detail_mf(tools)
        micro_call = node(unreal.MaterialExpressionMaterialFunctionCall, 120, -640)
        micro_call.set_material_function(unreal.load_asset(mf_obj))

        micro_tex_obj = node(unreal.MaterialExpressionTextureObject, -180, -960)
        micro_tex_obj.set_editor_property('texture', micro_tex)

        # Metric ~31.4 cm x 31.6 cm micro-detail UV (~16 px/cm, 0.62 mm/texel):
        # Integer tile counts (13, 31) on trunk and (6, 12) on limbs guarantee zero UV wrap seam at az=pi.
        # WoodMask dips smoothly to 0 across the 1 cm collar UV hand-off band (onLimb ~ 0.5) so 2x2 quads
        # never straddle a UV flip, and limbs receive mesh-aligned tangent/bitangent for accurate grain normals.
        micro_uv = custom(
            'Bark micro-detail metric UV (32 cm tile)',
            'float s_m = (1.0 - saturate((MaskColor.r - 0.040) / 0.140)) * 0.85;'
            'float onLimb = smoothstep(0.025, 0.065, s_m);'
            'float2 uvTrunk = TrunkUV * float2(13.0, 31.0);'
            'float2 uvLimb = UV0 * float2(6.0, 12.0);'
            'return (onLimb > 0.5) ? uvLimb : uvTrunk;',
            [('TrunkUV', trunk_uv, ''), ('UV0', uv0, ''), ('MaskColor', mask_color, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT2,
            -180,
            -780,
        )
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

        micro_t_ws = custom(
            'Bark micro-detail tangent WS',
            'float s_m = (1.0 - saturate((MaskColor.r - 0.040) / 0.140)) * 0.85;'
            'float onLimb = smoothstep(0.025, 0.065, s_m);'
            'return (onLimb > 0.5) ? LimbT : TrunkT;',
            [('TrunkT', trunk_t_ws, ''), ('LimbT', limb_t_ws, ''), ('MaskColor', mask_color, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT3,
            -60,
            -900,
        )
        micro_b_ws = custom(
            'Bark micro-detail bitangent WS',
            'float s_m = (1.0 - saturate((MaskColor.r - 0.040) / 0.140)) * 0.85;'
            'float onLimb = smoothstep(0.025, 0.065, s_m);'
            'return (onLimb > 0.5) ? LimbB : TrunkB;',
            [('TrunkB', trunk_b_ws, ''), ('LimbB', limb_b_ws, ''), ('MaskColor', mask_color, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT3,
            -60,
            -780,
        )
        wood_mask = custom(
            'Bark wood mask for micro-detail',
            'float s_m = (1.0 - saturate((MaskColor.r - 0.040) / 0.140)) * 0.85;'
            'float onLimb = smoothstep(0.025, 0.065, s_m);'
            'float seamGuard = smoothstep(0.08, 0.45, abs(onLimb - 0.5));'
            'return step(MaskColor.g, MaskColor.r) * seamGuard;',
            [('MaskColor', mask_color, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT1,
            -180,
            -640,
        )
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
