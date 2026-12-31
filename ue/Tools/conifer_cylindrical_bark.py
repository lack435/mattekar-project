"""Cylindrical trunk + per-limb axial textured pine bark for procedural-bark conifers.

Reuses the approved layered-fir bark maps (T_TieredFirBark, T_TieredFirBarkNormal,
T_TieredFirBarkMicro) and MF_BarkMicroDetail with zero mesh or needle changes.
Supports both single trees (UV1.xy == 0 on trunk wood) and DarkMoss multi-stem stands
(UV1.xy == per-stem local metre offset on trunk wood) natively via relXY = LocalPos.xy - UV1.xy * 100.
"""
import importlib
from pathlib import Path
import sys
import unreal

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
BARK_ALBEDO = ROOT + '/T_TieredFirBark'
BARK_NORMAL = ROOT + '/T_TieredFirBarkNormal'
BARK_MICRO = ROOT + '/T_TieredFirBarkMicro'
MICRO_MF = '/Game/Mattekar/Rendition/WorldArt/Shared/MF_BarkMicroDetail.MF_BarkMicroDetail'

# Real-cm plate-size parameters (trunk_wraps, trunk_v_cm) keyed by asset name:
# - Standard ~7.86-8.34 m girth trunks: 2 wraps x 980 cm (~3.93 m/wrap, aspect 0.401).
# - Great fir 14.21 m girth trunk: 4 wraps x 920 cm (~3.55 m/wrap, aspect 0.386) so real plate
#   dimensions match adjacent 2-wrap firs and 0x02000258 without seams.
CYLINDRICAL_BARK_CONIFERS = {
    'temperate-perky-green-fir': (2.0, 980.0),
    'temperate-weathered-ochre-fir': (2.0, 980.0),
    'temperate-perky-tall-fir': (2.0, 980.0),
    'temperate-hanging-great-fir': (4.0, 920.0),
    'temperate-perky-blue-fir': (2.0, 980.0),
    'temperate-perky-giant-fir': (2.0, 980.0),
    'snow-laden-blue-fir': (2.0, 980.0),
    'snow-laden-green-fir': (2.0, 980.0),
}

ROLLOUT_MASTERS = (
    ('temperate-perky-green-fir', 'M_PerkyGreenFir'),
    ('temperate-weathered-ochre-fir', 'M_WeatheredOchreFir'),
    ('temperate-perky-tall-fir', 'M_PerkyTallFir'),
    ('temperate-hanging-great-fir', 'M_HangingGreatFir'),
    ('temperate-perky-blue-fir', 'M_PerkyBlueFir'),
    ('temperate-perky-giant-fir', 'M_PerkyGiantFir'),
    ('snow-laden-blue-fir', 'M_SnowLadenBlueFir'),
    ('snow-laden-green-fir', 'M_SnowLadenGreenFir'),
    ('temperate-perky-green-fir', 'M_StandPerkyGreenFir'),
    ('temperate-perky-blue-fir', 'M_StandPerkyBlueFir'),
    ('temperate-weathered-ochre-fir', 'M_StandWeatheredOchreFir'),
)


def add_cylindrical_fir_bark(tools, root, material, color, mask_color=None,
                             trunk_wraps=2.0, trunk_v_cm=980.0, limb_v_cm=280.0):
    """Apply layered-fir pine bark to wood vertices using seam-free cylindrical trunk UVs
    (centered on UV1.xy * 100 cm so multi-stem stands wrap cleanly around each stem)
    and per-limb axial UVs (from authored UV1/UV2 bough pivots + LocalN) plus MF_BarkMicroDetail."""
    if mask_color is None:
        mask_color = color
    bc_tex = unreal.load_asset(BARK_ALBEDO)
    nm_tex = unreal.load_asset(BARK_NORMAL)
    micro_tex = unreal.load_asset(BARK_MICRO)
    mf_asset = unreal.load_asset(MICRO_MF)
    if not all((bc_tex, nm_tex, micro_tex, mf_asset)):
        raise RuntimeError('Missing shared tiered-fir bark assets or MF_BarkMicroDetail')

    mel = unreal.MaterialEditingLibrary

    def node(cls, x, y):
        return mel.create_material_expression(material, cls, x, y)

    def custom(description, code, inputs, output, x, y, extra_outputs=()):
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
        if extra_outputs:
            outs = []
            for out_name, out_type in extra_outputs:
                o = unreal.CustomOutput()
                o.set_editor_property('output_name', out_name)
                o.set_editor_property('output_type', out_type)
                outs.append(o)
            n.set_editor_property('additional_outputs', outs)
        for name, src, pin in inputs:
            assert mel.connect_material_expressions(src, pin, n, name)
        return n

    world_pos = node(unreal.MaterialExpressionWorldPosition, -1620, -520)
    world_pos.set_editor_property(
        'world_position_shader_offset',
        unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS,
    )
    local_pos = node(unreal.MaterialExpressionTransformPosition, -1380, -520)
    local_pos.set_editor_property(
        'transform_source_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    local_pos.set_editor_property(
        'transform_type',
        unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    assert mel.connect_material_expressions(world_pos, '', local_pos, '')

    vert_n = node(unreal.MaterialExpressionVertexNormalWS, -1620, -340)
    local_n = node(unreal.MaterialExpressionTransform, -1380, -340)
    local_n.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
    )
    local_n.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE,
    )
    assert mel.connect_material_expressions(vert_n, '', local_n, '')

    uv1 = node(unreal.MaterialExpressionTextureCoordinate, -1380, -180)
    uv1.set_editor_property('coordinate_index', 1)
    uv2 = node(unreal.MaterialExpressionTextureCoordinate, -1380, -80)
    uv2.set_editor_property('coordinate_index', 2)

    uv_code = f"""
float3 dPdx = ddx(LocalPos);
float3 dPdy = ddy(LocalPos);
float3 nL = normalize(LocalN);
float3 dNdx = ddx(nL);
float3 dNdy = ddy(nL);
float tau = 6.2831853;
bool isLimb = (MaskAlpha > 0.01);
float2 uv, duvdx, duvdy, muv;
float3 tLoc, bLoc;
if (!isLimb) {{
    float wraps = {trunk_wraps:.4f};
    float vSpan = {trunk_v_cm:.4f};
    float2 relXY = LocalPos.xy - UV1.xy * 100.0;
    float u = wraps * atan2(-relXY.y, relXY.x) / tau;
    float v = 1.0 - LocalPos.z / vSpan;
    float r2 = max(relXY.x * relXY.x + relXY.y * relXY.y, 100.0);
    float k = wraps / tau;
    uv = float2(u, v);
    duvdx = float2(k * (relXY.y * dPdx.x - relXY.x * dPdx.y) / r2, -dPdx.z / vSpan);
    duvdy = float2(k * (relXY.y * dPdy.x - relXY.x * dPdy.y) / r2, -dPdy.z / vSpan);
    muv = float2(u * 13.0, v * 31.0);
    float2 t2 = float2(relXY.y, -relXY.x);
    float t2Len = length(t2);
    tLoc = (t2Len > 1e-4) ? float3(t2 / t2Len, 0.0) : float3(0.0, -1.0, 0.0);
    bLoc = float3(0.0, 0.0, -1.0);
}} else {{
    float vSpan = {limb_v_cm:.4f};
    float3 pivot = float3(UV1.x, UV1.y, UV2.x) * 100.0;
    float a = UV2.y * tau;
    float3 L = float3(cos(a), sin(a), 0.0);
    float3 S = float3(-L.y, L.x, 0.0);
    float along = dot(LocalPos - pivot, L);
    float ns = dot(nL, S);
    float nu = nL.z;
    float u = atan2(nu, ns) / tau;
    float v = along / vSpan;
    float n2 = max(ns * ns + nu * nu, 0.05);
    float dnsdx = dot(dNdx, S);
    float dnudx = dNdx.z;
    float dnsdy = dot(dNdy, S);
    float dnudy = dNdy.z;
    uv = float2(u, v);
    duvdx = float2((ns * dnudx - nu * dnsdx) / (tau * n2), dot(dPdx, L) / vSpan);
    duvdy = float2((ns * dnudy - nu * dnsdy) / (tau * n2), dot(dPdy, L) / vSpan);
    muv = float2(u * 4.0, v * 9.0);
    float3 cT = cross(L, nL);
    float cLen = length(cT);
    tLoc = (cLen > 0.01) ? (cT / cLen) : float3(0.0, 0.0, 1.0);
    bLoc = L;
}}
OutDDX = duvdx;
OutDDY = duvdy;
OutTangentLocal = tLoc;
OutBitangentLocal = bLoc;
OutMicroUV = muv;
return uv;
""".strip()

    cmot = unreal.CustomMaterialOutputType
    uv_node = custom(
        'Seam-free cylindrical trunk and axial limb bark UV',
        uv_code,
        [
            ('LocalPos', local_pos, ''),
            ('LocalN', local_n, ''),
            ('UV1', uv1, ''),
            ('UV2', uv2, ''),
            ('MaskAlpha', mask_color, 'A'),
        ],
        cmot.CMOT_FLOAT2,
        -1120,
        -420,
        extra_outputs=(
            ('OutDDX', cmot.CMOT_FLOAT2),
            ('OutDDY', cmot.CMOT_FLOAT2),
            ('OutTangentLocal', cmot.CMOT_FLOAT3),
            ('OutBitangentLocal', cmot.CMOT_FLOAT3),
            ('OutMicroUV', cmot.CMOT_FLOAT2),
        ),
    )

    bc_sample = node(unreal.MaterialExpressionTextureSample, -820, -760)
    bc_sample.set_editor_property('texture', bc_tex)
    bc_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bc_sample.set_editor_property('mip_value_mode', unreal.TextureMipValueMode.TMVM_DERIVATIVE)
    assert mel.connect_material_expressions(uv_node, '', bc_sample, 'UVs')
    assert mel.connect_material_expressions(uv_node, 'OutDDX', bc_sample, 'DDX(UVs)')
    assert mel.connect_material_expressions(uv_node, 'OutDDY', bc_sample, 'DDY(UVs)')

    nm_sample = node(unreal.MaterialExpressionTextureSample, -820, -520)
    nm_sample.set_editor_property('texture', nm_tex)
    nm_sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    nm_sample.set_editor_property('mip_value_mode', unreal.TextureMipValueMode.TMVM_DERIVATIVE)
    assert mel.connect_material_expressions(uv_node, '', nm_sample, 'UVs')
    assert mel.connect_material_expressions(uv_node, 'OutDDX', nm_sample, 'DDX(UVs)')
    assert mel.connect_material_expressions(uv_node, 'OutDDY', nm_sample, 'DDY(UVs)')

    t_ws = node(unreal.MaterialExpressionTransform, -820, -240)
    t_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
    )
    t_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(uv_node, 'OutTangentLocal', t_ws, '')

    b_ws = node(unreal.MaterialExpressionTransform, -820, -100)
    b_ws.set_editor_property(
        'transform_source_type',
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
    )
    b_ws.set_editor_property(
        'transform_type',
        unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD,
    )
    assert mel.connect_material_expressions(uv_node, 'OutBitangentLocal', b_ws, '')

    base = custom(
        'Cylindrical conifer bark albedo',
        'return lerp(Color.rgb, BarkBC.rgb, step(MaskColor.g, MaskColor.r));',
        [('Color', color, ''), ('BarkBC', bc_sample, 'RGBA'), ('MaskColor', mask_color, '')],
        cmot.CMOT_FLOAT3,
        -480,
        -760,
    )

    rough = custom(
        'Cylindrical conifer bark roughness',
        'return lerp(0.9, BarkBC.a, step(MaskColor.g, MaskColor.r));',
        [('BarkBC', bc_sample, 'RGBA'), ('MaskColor', mask_color, '')],
        cmot.CMOT_FLOAT1,
        -480,
        -600,
    )
    assert mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)

    spec = custom(
        'Cylindrical conifer bark specular',
        'return lerp(0.15, 0.08, step(MaskColor.g, MaskColor.r));',
        [('MaskColor', mask_color, '')],
        cmot.CMOT_FLOAT1,
        -480,
        -460,
    )
    assert mel.connect_material_property(spec, '', unreal.MaterialProperty.MP_SPECULAR)

    normal = custom(
        'Cylindrical conifer bark world normal',
        'float3 vn = normalize(VertN);'
        'float3 tc = T - vn * dot(T, vn);'
        'float tcLen = length(tc);'
        'tc = (tcLen > 0.001) ? (tc / tcLen) : normalize(cross(vn, (abs(vn.z) < 0.9) ? float3(0, 0, 1) : float3(1, 0, 0)));'
        'float3 bc = normalize(cross(vn, tc));'
        'if (dot(bc, B) < 0.0) { bc = -bc; }'
        'float3 woodN = normalize(tc * BarkNM.x + bc * BarkNM.y + vn * BarkNM.z);'
        'return normalize(lerp(vn, woodN, step(MaskColor.g, MaskColor.r)));',
        [
            ('VertN', vert_n, ''),
            ('T', t_ws, ''),
            ('B', b_ws, ''),
            ('BarkNM', nm_sample, ''),
            ('MaskColor', mask_color, ''),
        ],
        cmot.CMOT_FLOAT3,
        -480,
        -320,
    )
    material.set_editor_property('tangent_space_normal', False)

    micro_call = node(unreal.MaterialExpressionMaterialFunctionCall, -120, -600)
    micro_call.set_material_function(mf_asset)

    micro_tex_obj = node(unreal.MaterialExpressionTextureObject, -360, -940)
    micro_tex_obj.set_editor_property('texture', micro_tex)

    wood_mask = custom(
        'Bark wood mask for micro-detail',
        'return step(MaskColor.g, MaskColor.r);',
        [('MaskColor', mask_color, '')],
        cmot.CMOT_FLOAT1,
        -360,
        -820,
    )
    albedo_str = node(unreal.MaterialExpressionConstant, -360, -680)
    albedo_str.set_editor_property('r', 0.16)
    normal_str = node(unreal.MaterialExpressionConstant, -360, -600)
    normal_str.set_editor_property('r', 0.30)

    assert mel.connect_material_expressions(base, '', micro_call, 'BaseColor')
    assert mel.connect_material_expressions(normal, '', micro_call, 'WorldNormal')
    assert mel.connect_material_expressions(uv_node, 'OutMicroUV', micro_call, 'DetailUV')
    assert mel.connect_material_expressions(t_ws, '', micro_call, 'TangentWS')
    assert mel.connect_material_expressions(b_ws, '', micro_call, 'BitangentWS')
    assert mel.connect_material_expressions(micro_tex_obj, '', micro_call, 'DetailTex')
    assert mel.connect_material_expressions(wood_mask, '', micro_call, 'WoodMask')
    assert mel.connect_material_expressions(albedo_str, '', micro_call, 'AlbedoStrength')
    assert mel.connect_material_expressions(normal_str, '', micro_call, 'NormalStrength')
    assert mel.connect_material_property(micro_call, 'OutBaseColor', unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(micro_call, 'OutWorldNormal', unreal.MaterialProperty.MP_NORMAL)

    transmission = custom(
        'Conifer needle subsurface mask',
        'return Color.rgb * step(MaskColor.r, MaskColor.g);',
        [('Color', color, ''), ('MaskColor', mask_color, '')],
        cmot.CMOT_FLOAT3,
        -200,
        -220,
    )
    assert mel.connect_material_property(transmission, '', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)


def build_rollout_materials(backup_dir=None):
    """Rebuild all 11 evergreen bark roll-out masters in-place, refresh all SurfaceTiers,
    and verify zero shader errors on every master.

    When backup_dir is a UE content folder (e.g. '/Game/.../_BarkBenchOld'), copies each
    existing shipping master there first so a fresh editor session can run interleaved
    same-session before/after comparisons and GPU cost measurements before cleanup.
    """
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None:
        raise RuntimeError('Stop PIE before rebuilding conifer bark materials')
    for mod_name in (
        'weathered_fir_material',
        'seasonal_vegetation_material',
        'temperate_conifer_coverage',
        'conifer_snow_material',
    ):
        if mod_name in sys.modules:
            importlib.reload(sys.modules[mod_name])

    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary
    if backup_dir:
        broot = backup_dir.rstrip('/')
        for _, mat_name in ROLLOUT_MASTERS:
            src_path = ROOT + '/' + mat_name
            dst_path = broot + '/' + mat_name
            if not eal.does_asset_exist(dst_path):
                assert eal.duplicate_asset(src_path, dst_path), f'Backup duplicate failed: {src_path}'
                assert eal.save_asset(dst_path, only_if_is_dirty=False)
            old_parent = unreal.load_asset(dst_path)
            base_stem = mat_name.removeprefix('M_')
            for tier in ('Off', 'Low', 'High', 'Ultra'):
                src_mi = f'{ROOT}/SurfaceTiers/MI_{base_stem}_Surface{tier}'
                dst_mi = f'{broot}/SurfaceTiers/MI_{base_stem}_Surface{tier}'
                if eal.does_asset_exist(src_mi) and not eal.does_asset_exist(dst_mi):
                    assert eal.duplicate_asset(src_mi, dst_mi), f'Backup MI duplicate failed: {src_mi}'
                    mi_obj = unreal.load_asset(dst_mi)
                    mi_obj.set_editor_property('parent', old_parent)
                    mel.update_material_instance(mi_obj)
                    assert eal.save_loaded_asset(mi_obj, only_if_is_dirty=False)
        unreal.log('CONIFER_BARK_ROLLOUT BACKUP SAVED -> ' + backup_dir)

    importer_path = TOOLS / 'import_temperate_wind_tree.py'
    src = importer_path.read_text(encoding='ascii')
    for asset, mat_name in ROLLOUT_MASTERS:
        ns = {
            '__file__': str(importer_path),
            'TREE_ASSET': asset,
            'TREE_FOLDER': 'TemperateCorner',
            'TREE_MATERIAL': mat_name,
            'TREE_MATERIAL_ONLY': True,
        }
        exec(compile(src, str(importer_path), 'exec'), ns)
        mat = unreal.load_asset(ROOT + '/' + mat_name)
        if not isinstance(mat, unreal.Material):
            raise RuntimeError('Missing material after rebuild: ' + mat_name)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError(f'{mat_name} shader map errors: {errors}')
        base_stem = mat_name.removeprefix('M_')
        for tier in ('Off', 'Low', 'High', 'Ultra'):
            mi = unreal.load_asset(f'{ROOT}/SurfaceTiers/MI_{base_stem}_Surface{tier}')
            if mi:
                mel.update_material_instance(mi)
                eal.save_loaded_asset(mi, only_if_is_dirty=False)
        unreal.log(f'CONIFER_BARK_ROLLOUT PASS {mat.get_path_name()} (0 shader errors)')
    unreal.log(f'CONIFER_BARK_ROLLOUT COMPLETE count={len(ROLLOUT_MASTERS)}')


if __name__ == '__main__':
    backup = None
    for arg in sys.argv[1:]:
        if arg.startswith('--backup='):
            backup = arg.split('=', 1)[1]
    build_rollout_materials(backup_dir=backup)
