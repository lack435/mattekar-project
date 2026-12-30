"""Import Beach Palm Form A (SM_BeachPalm) + Form B (SM_BeachPalm_B), 5 authored GLB LODs each,
and two shared SurfaceResponse-gated exterior PBR materials (M_BeachPalmBark + M_BeachPalmFronds)
with MF_AcBiomeMotion trunk sway & frond flutter. Run outside PIE.
"""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art.beach_palm_catalog import (
    ASSET_ROOT,
    FORMS,
    MESH_PATH,
    MESH_PATH_B,
    SOURCE,
    validate_source,
)
import bark_micro_detail
from import_shared_town_art import save_material
from material_graph_edit import batch, mesh_position, quiet, require_no_play_session, surface_node
import tree_mesh_import


def _import_texture(src_path: Path, asset_name: str, *, srgb: bool, compression, alpha_mips: bool = False):
    pkg = f'{ASSET_ROOT}/{asset_name}'
    task = unreal.AssetImportTask()
    task.filename = str(src_path)
    task.destination_path = ASSET_ROOT
    task.destination_name = asset_name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(pkg)
    if not isinstance(tex, unreal.Texture2D):
        raise RuntimeError(f'Palm texture import failed: {pkg}')
    tex.set_editor_property('srgb', srgb)
    tex.set_editor_property('compression_settings', compression)
    tex.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    tex.set_editor_property('never_stream', False)
    if alpha_mips:
        tex.set_editor_property('do_scale_mips_for_alpha_coverage', True)
        tex.set_editor_property('alpha_coverage_thresholds', unreal.Vector4(0.0, 0.0, 0.0, 0.333))
    else:
        tex.set_editor_property('do_scale_mips_for_alpha_coverage', False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(tex, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save palm texture: {pkg}')
    return tex


def _connect_palm_wind(mat, colour_node):
    """Wire identical MF_AcBiomeMotion slow trunk sway + VertexColor.A frond/petiole flutter so
    trunk, crown heart, petioles, and frond blades stay 100% locked together in wind."""
    editing = unreal.MaterialEditingLibrary

    def node(cls):
        return editing.create_material_expression(mat, cls)

    def scalar(val):
        expr = node(unreal.MaterialExpressionConstant)
        quiet(expr, 'r', val)
        return expr

    function = unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
    if not function:
        raise RuntimeError('Missing shared biome motion function MF_AcBiomeMotion')

    motion = node(unreal.MaterialExpressionMaterialFunctionCall)
    motion.set_material_function(function)
    for pin, value in dict(
        Archetype=0.92, CalmBreeze=0.0, Rooted=1.0, RootHeightCm=1.0,
        MaximumOffsetCm=30.0, SpringHz=0.6, MotionStrength=0.7, RawPush=1.0, ContactResponse=1.0,
    ).items():
        if not editing.connect_material_expressions(scalar(value), '', motion, pin):
            raise RuntimeError('Cannot connect palm frond motion ' + pin)

    rooted = node(unreal.MaterialExpressionMultiply)
    if not (editing.connect_material_expressions(motion, 'WorldPositionOffset', rooted, 'A')
            and editing.connect_material_expressions(colour_node, 'A', rooted, 'B')):
        raise RuntimeError('Cannot connect rooted palm frond motion')

    def placed(value):
        point = node(unreal.MaterialExpressionConstant3Vector)
        quiet(point, 'constant', unreal.LinearColor(*value, 0.0))
        transform = node(unreal.MaterialExpressionTransformPosition)
        quiet(transform, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(transform, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        if not editing.connect_material_expressions(point, '', transform, ''):
            raise RuntimeError('Cannot connect palm instance point')
        return transform

    slow = node(unreal.MaterialExpressionMaterialFunctionCall)
    slow.set_material_function(function)
    for pin, value in dict(
        Archetype=0.92, CalmBreeze=0.0, Rooted=1.0, RootHeightCm=1.0,
        MaximumOffsetCm=6.0, SpringHz=0.18, MotionStrength=0.7, RawPush=1.0, ContactResponse=-1.0,
    ).items():
        if not editing.connect_material_expressions(scalar(value), '', slow, pin):
            raise RuntimeError('Cannot connect palm trunk motion ' + pin)
    if not editing.connect_material_expressions(placed((0, 0, 850)), '', slow, 'WindSamplePosition'):
        raise RuntimeError('Cannot sample wind at palm crown')

    enabled = node(unreal.MaterialExpressionScalarParameter)
    quiet(enabled, 'parameter_name', 'PalmTrunkSway')
    quiet(enabled, 'default_value', 1.0)
    response = node(unreal.MaterialExpressionScalarParameter)
    quiet(response, 'parameter_name', 'PalmWindResponse')
    quiet(response, 'default_value', 3.0)
    rest = node(unreal.MaterialExpressionWorldPosition)
    quiet(rest, 'world_position_shader_offset', unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)

    sway = surface_node(
        mat,
        """
float Height = saturate((ModelPosition.z - 250.0) / 575.0);
float CrownMask = Height * Height * (3.0 - 2.0 * Height);
float Scale = length(Up - Origin) / 100.0;
float Response = clamp(Gain, 0.0, 3.0);
float3 TrunkForce = SlowForce * Response;
float Travel = length(TrunkForce);
if (Travel > 3.6)
    TrunkForce *= (3.6 + 2.4 * tanh((Travel - 3.6) / 2.4)) / Travel;
float3 Offset = Fronds * Response + TrunkForce * Scale * CrownMask * saturate(Enabled);
""",
        dict(
            ModelPosition=mesh_position(mat, rest),
            Origin=placed((0, 0, 0)),
            Up=placed((0, 0, 100)),
            SlowForce=(slow, 'WorldPositionOffset'),
            Fronds=rooted,
            Enabled=enabled,
            Gain=response,
        ),
        (('Offset', 3),),
    )
    if not editing.connect_material_property(sway['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect combined palm motion')


def _build_bark_material(tex_bc, tex_n, tex_orm, tex_micro, micro_mf):
    mat = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(mat):
        quiet(mat, 'blend_mode', unreal.BlendMode.BLEND_OPAQUE)
        quiet(mat, 'shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        quiet(mat, 'two_sided', False)
        quiet(mat, 'tangent_space_normal', True)
        quiet(mat, 'used_with_instanced_static_meshes', True)
        quiet(mat, 'dithered_lod_transition', True)

        def _xform_vec(src_node, src_space, dst_space):
            xf = editing.create_material_expression(mat, unreal.MaterialExpressionTransform)
            quiet(xf, 'transform_source_type', src_space)
            quiet(xf, 'transform_type', dst_space)
            if not editing.connect_material_expressions(src_node, '', xf, ''):
                raise RuntimeError('Cannot connect bark vector transform')
            return xf

        def _const3(x, y, z):
            c = editing.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
            quiet(c, 'constant', unreal.LinearColor(x, y, z, 0.0))
            return c

        def _const1(v):
            c = editing.create_material_expression(mat, unreal.MaterialExpressionConstant)
            quiet(c, 'r', v)
            return c

        uv = editing.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        vcol = editing.create_material_expression(mat, unreal.MaterialExpressionVertexColor)

        s_bc = editing.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        quiet(s_bc, 'texture', tex_bc)
        quiet(s_bc, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        editing.connect_material_expressions(uv, '', s_bc, 'UVs')

        mul_bc = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(s_bc, '', mul_bc, 'A')
        editing.connect_material_expressions(vcol, '', mul_bc, 'B')

        s_n = editing.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        quiet(s_n, 'texture', tex_n)
        quiet(s_n, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        editing.connect_material_expressions(uv, '', s_n, 'UVs')

        # Reusable near-only bark micro-detail (MF_BarkMicroDetail: integer (5, 7) tiling = 30.0 x 31.4 cm
        # = ~16.7 px/cm at arm's length with 100% seamless wrap across the u=0/1 trunk seam;
        # HLSL [branch]-skipped > 5.8 m so distant groves & LOD1-4 pay 0.00 ms texture fetch cost).
        uv_scale = editing.create_material_expression(mat, unreal.MaterialExpressionConstant2Vector)
        quiet(uv_scale, 'r', 5.0)
        quiet(uv_scale, 'g', 7.0)
        detail_uv = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(uv, '', detail_uv, 'A')
        editing.connect_material_expressions(uv_scale, '', detail_uv, 'B')

        t_src = unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT
        w_src = unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD
        w_dst = unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD
        t_dst = unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT
        macro_n_ws = _xform_vec(s_n, t_src, w_dst)
        tangent_ws = _xform_vec(_const3(1.0, 0.0, 0.0), t_src, w_dst)
        bitangent_ws = _xform_vec(_const3(0.0, 1.0, 0.0), t_src, w_dst)

        tex_obj = editing.create_material_expression(mat, unreal.MaterialExpressionTextureObject)
        quiet(tex_obj, 'texture', tex_micro)

        mf_call = editing.create_material_expression(mat, unreal.MaterialExpressionMaterialFunctionCall)
        mf_call.set_material_function(micro_mf)
        for pin, src in (
            ('BaseColor', mul_bc),
            ('WorldNormal', macro_n_ws),
            ('DetailUV', detail_uv),
            ('TangentWS', tangent_ws),
            ('BitangentWS', bitangent_ws),
            ('DetailTex', tex_obj),
            ('WoodMask', _const1(1.0)),
            ('AlbedoStrength', _const1(0.28)),
            ('NormalStrength', _const1(0.20)),
            ('FadeStartCm', _const1(220.0)),
            ('FadeEndCm', _const1(580.0)),
        ):
            if not editing.connect_material_expressions(src, '', mf_call, pin):
                raise RuntimeError('Cannot connect MF_BarkMicroDetail pin ' + pin)

        out_n_ts = editing.create_material_expression(mat, unreal.MaterialExpressionTransform)
        quiet(out_n_ts, 'transform_source_type', w_src)
        quiet(out_n_ts, 'transform_type', t_dst)
        if not editing.connect_material_expressions(mf_call, 'OutWorldNormal', out_n_ts, ''):
            raise RuntimeError('Cannot transform micro-detail normal back to tangent space')

        editing.connect_material_property(mf_call, 'OutBaseColor', prop.MP_BASE_COLOR)
        editing.connect_material_property(out_n_ts, '', prop.MP_NORMAL)

        s_orm = editing.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        quiet(s_orm, 'texture', tex_orm)
        quiet(s_orm, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        editing.connect_material_expressions(uv, '', s_orm, 'UVs')
        editing.connect_material_property(s_orm, 'R', prop.MP_AMBIENT_OCCLUSION)
        editing.connect_material_property(s_orm, 'G', prop.MP_ROUGHNESS)

        spec = _const1(0.02)
        editing.connect_material_property(spec, '', prop.MP_SPECULAR)

        _connect_palm_wind(mat, vcol)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(mat, True):
            raise RuntimeError('Cannot compose palm bark exterior weather')
        for expr in editing.get_material_expressions(mat):
            if isinstance(expr, unreal.MaterialExpressionScalarParameter) and str(expr.get_editor_property('parameter_name')) == 'SurfaceResponseStrength':
                quiet(expr, 'default_value', 0.85)
    return save_material(mat, ASSET_ROOT + '/M_BeachPalmBark', two_sided=False)


def _build_frond_material(tex_atlas, tex_fields):
    mat = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(mat):
        quiet(mat, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(mat, 'opacity_mask_clip_value', 0.333)
        quiet(mat, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(mat, 'two_sided', True)
        quiet(mat, 'tangent_space_normal', True)
        quiet(mat, 'used_with_instanced_static_meshes', True)
        quiet(mat, 'dithered_lod_transition', True)

        uv = editing.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        vcol = editing.create_material_expression(mat, unreal.MaterialExpressionVertexColor)

        s_at = editing.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        quiet(s_at, 'texture', tex_atlas)
        quiet(s_at, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        editing.connect_material_expressions(uv, '', s_at, 'UVs')

        s_fl = editing.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        quiet(s_fl, 'texture', tex_fields)
        quiet(s_fl, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        editing.connect_material_expressions(uv, '', s_fl, 'UVs')

        # Leaf vs torn-fibre sleeve mask from Fields.B (0.0 on wood fibres -> neutral 1.0 tint & zero SSS;
        # 0.88 on palm leaves -> rich deep tropical green matching Original 0x020004B1!)
        mul_mask = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        k_four = editing.create_material_expression(mat, unreal.MaterialExpressionConstant)
        quiet(k_four, 'r', 4.0)
        editing.connect_material_expressions(s_fl, 'B', mul_mask, 'A')
        editing.connect_material_expressions(k_four, '', mul_mask, 'B')
        leaf_mask = editing.create_material_expression(mat, unreal.MaterialExpressionSaturate)
        editing.connect_material_expressions(mul_mask, '', leaf_mask, '')

        fibre_tint = editing.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
        quiet(fibre_tint, 'constant', unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        tint = editing.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
        quiet(tint, 'constant', unreal.LinearColor(0.32, 0.50, 0.24, 1.0))
        tint_eff = editing.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate)
        editing.connect_material_expressions(fibre_tint, '', tint_eff, 'A')
        editing.connect_material_expressions(tint, '', tint_eff, 'B')
        editing.connect_material_expressions(leaf_mask, '', tint_eff, 'Alpha')

        mul1 = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(s_at, '', mul1, 'A')
        editing.connect_material_expressions(tint_eff, '', mul1, 'B')

        mul_bc = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(mul1, '', mul_bc, 'A')
        editing.connect_material_expressions(vcol, '', mul_bc, 'B')
        editing.connect_material_property(mul_bc, '', prop.MP_BASE_COLOR)
        editing.connect_material_property(s_at, 'A', prop.MP_OPACITY_MASK)

        # Sunlit lime-green backlit translucency from below on leaves ONLY (zero on torn wood fibre!)
        sss_k = editing.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
        quiet(sss_k, 'constant', unreal.LinearColor(0.14, 0.36, 0.04, 1.0))
        mul_sss0 = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(mul_bc, '', mul_sss0, 'A')
        editing.connect_material_expressions(sss_k, '', mul_sss0, 'B')
        mul_sss = editing.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(mul_sss0, '', mul_sss, 'A')
        editing.connect_material_expressions(leaf_mask, '', mul_sss, 'B')
        editing.connect_material_property(mul_sss, '', prop.MP_SUBSURFACE_COLOR)

        editing.connect_material_property(s_fl, 'G', prop.MP_ROUGHNESS)
        spec = editing.create_material_expression(mat, unreal.MaterialExpressionConstant)
        quiet(spec, 'r', 0.16)
        editing.connect_material_property(spec, '', prop.MP_SPECULAR)
        ao = editing.create_material_expression(mat, unreal.MaterialExpressionConstant)
        quiet(ao, 'r', 0.92)
        editing.connect_material_property(ao, '', prop.MP_AMBIENT_OCCLUSION)

        _connect_palm_wind(mat, vcol)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(mat, True):
            raise RuntimeError('Cannot compose palm frond exterior weather')
        for expr in editing.get_material_expressions(mat):
            if isinstance(expr, unreal.MaterialExpressionScalarParameter) and str(expr.get_editor_property('parameter_name')) == 'SurfaceResponseStrength':
                quiet(expr, 'default_value', 0.85)
    return save_material(mat, ASSET_ROOT + '/M_BeachPalmFronds', two_sided=True)


def _import_palm_form(stem: str, target_mesh_path: str, screens, bark_mat, frond_mat):
    """Import 5 authored GLB LODs into target_mesh_path (e.g. /Game/.../SM_BeachPalm) with 2 slots."""
    target_pkg = target_mesh_path.split('.')[0]
    tmp_root = '/Game/__BeachPalmImportTmp'
    if unreal.EditorAssetLibrary.does_directory_exist(tmp_root):
        unreal.EditorAssetLibrary.delete_directory(tmp_root)

    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    staged_pkg = f'{tmp_root}/{stem}_staged'
    try:
        lod0_mesh = tree_mesh_import.import_mesh(tmp_root, stem, SOURCE / f'{stem}.glb')
        lod0_mesh.set_editor_property('static_materials', [
            unreal.StaticMaterial(material_interface=bark_mat, material_slot_name='Bark'),
            unreal.StaticMaterial(material_interface=frond_mat, material_slot_name='Fronds'),
        ])
        if not unreal.EditorAssetLibrary.duplicate_asset(lod0_mesh.get_path_name().split('.')[0], staged_pkg):
            raise RuntimeError(f'Cannot stage palm mesh at {staged_pkg}')
        staged = unreal.load_asset(staged_pkg)
        if not isinstance(staged, unreal.StaticMesh):
            raise RuntimeError(f'Cannot load staged palm mesh at {staged_pkg}')

        for level in range(1, len(screens)):
            lod_stem = f'{stem}-lod{level}'
            lod_mesh = tree_mesh_import.import_mesh(tmp_root, lod_stem, SOURCE / f'{lod_stem}.glb')
            lod_mesh.set_editor_property('static_materials', [
                unreal.StaticMaterial(material_interface=bark_mat, material_slot_name='Bark'),
                unreal.StaticMaterial(material_interface=frond_mat, material_slot_name='Fronds'),
            ])
            if editor.set_lod_from_static_mesh(staged, level, lod_mesh, 0, True) != level:
                raise RuntimeError(f'Cannot install authored palm LOD {level} on {staged_pkg}')

        if staged.get_num_lods() != 5 or not editor.set_lod_screen_sizes(staged, list(screens)):
            raise RuntimeError(f'Cannot configure 5-LOD screen sizes on {staged_pkg}')
        for level in range(5):
            settings = editor.get_lod_build_settings(staged, level)
            settings.use_full_precision_u_vs = True
            settings.use_high_precision_tangent_basis = False
            settings.generate_lightmap_u_vs = False
            editor.set_lod_build_settings(staged, level, settings)
        nanite = staged.get_editor_property('nanite_settings')
        nanite.set_editor_property('enabled', False)
        staged.set_editor_property('nanite_settings', nanite)
        staged.set_editor_property('generate_mesh_distance_field', True)
        for name in ('positive_bounds_extension', 'negative_bounds_extension'):
            staged.set_editor_property(name, unreal.Vector(140, 140, 140))
        editor.remove_collisions(staged)

        counts = [staged.get_num_triangles(lv) for lv in range(5)]
        sections = [staged.get_num_sections(lv) for lv in range(5)]
        if any(s != 2 for s in sections):
            raise RuntimeError(f'Expected 2 material sections per LOD on {staged_pkg}, got {sections}')
        if not unreal.EditorAssetLibrary.save_loaded_asset(staged, only_if_is_dirty=False):
            raise RuntimeError(f'Cannot save staged palm mesh {staged_pkg}')

        # Replace target only after the entire 5-LOD staged mesh is verified and saved cleanly.
        if unreal.EditorAssetLibrary.does_asset_exist(target_pkg):
            if not unreal.EditorAssetLibrary.delete_asset(target_pkg):
                raise RuntimeError(f'Cannot remove previous palm mesh at {target_pkg}')
        if not unreal.EditorAssetLibrary.duplicate_asset(staged_pkg, target_pkg):
            raise RuntimeError(f'Cannot promote staged palm mesh to {target_pkg}')
        mesh = unreal.load_asset(target_pkg)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError(f'Cannot load promoted palm mesh at {target_pkg}')
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError(f'Cannot save {target_pkg}')
        print('PALM_IMPORT_PASS', target_mesh_path, counts, 'screens=', screens)
    finally:
        if unreal.EditorAssetLibrary.does_directory_exist(tmp_root):
            unreal.EditorAssetLibrary.delete_directory(tmp_root)


def snapshot_today():
    """Duplicate untouched Today SM_BeachPalm + M_BeachPalm (and tiers) to _TodayRef before importing,
    for honest interleaved ABBA timing against untouched main. Remove _TodayRef before committing!"""
    require_no_play_session('Snapshotting untouched Today palm')
    ref_root = ASSET_ROOT + '/_TodayRef'
    if unreal.EditorAssetLibrary.does_directory_exist(ref_root):
        unreal.EditorAssetLibrary.delete_directory(ref_root)
    import surface_shader_variants as tiers
    pairs = [
        (ASSET_ROOT + '/SM_BeachPalm', ref_root + '/SM_BeachPalm_Today'),
        (ASSET_ROOT + '/M_BeachPalm', ref_root + '/M_BeachPalm_Today'),
    ]
    for tier in tiers.TIERS:
        src_t = tiers.authored_variant_path(ASSET_ROOT + '/M_BeachPalm', tier)
        dst_t = f'{ref_root}/M_BeachPalm_Today_{tier}'
        if unreal.EditorAssetLibrary.does_asset_exist(src_t):
            pairs.append((src_t, dst_t))
    for src, dst in pairs:
        if not unreal.EditorAssetLibrary.duplicate_asset(src, dst):
            raise RuntimeError(f'Failed to duplicate {src} -> {dst}')
    # Rebind SM_BeachPalm_Today slot 0 to M_BeachPalm_Today so it is 100% isolated from any edits!
    sm = unreal.load_asset(ref_root + '/SM_BeachPalm_Today')
    mat = unreal.load_asset(ref_root + '/M_BeachPalm_Today')
    sm.set_material(0, mat)
    unreal.EditorAssetLibrary.save_loaded_asset(sm, only_if_is_dirty=False)
    print('PALM_TODAY_SNAPSHOT_OK', ref_root)


def build(materials_only: bool = False):
    require_no_play_session('Importing permanent beach palms Form A + Form B')
    data = validate_source()
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    mf_path = bark_micro_detail.ensure_bark_micro_detail_mf(tools)
    micro_mf = unreal.load_asset(mf_path)
    if not isinstance(micro_mf, unreal.MaterialFunction):
        raise RuntimeError(f'Missing bark micro-detail function: {mf_path}')
    tex_micro = _import_texture(SOURCE / 'T_BeachPalmBark_Micro.png', 'T_BeachPalmBark_Micro',
                                srgb=False, compression=unreal.TextureCompressionSettings.TC_BC7)
    legacy_micro = ASSET_ROOT + '/T_ConiferNeedleAtlas'
    if unreal.EditorAssetLibrary.does_asset_exist(legacy_micro):
        unreal.EditorAssetLibrary.delete_asset(legacy_micro)
    tex_bc = _import_texture(SOURCE / 'T_BeachPalmBark_BC.png', 'T_BeachPalmBark_BC',
                             srgb=True, compression=unreal.TextureCompressionSettings.TC_BC7)
    tex_n = _import_texture(SOURCE / 'T_BeachPalmBark_N.png', 'T_BeachPalmBark_N',
                            srgb=False, compression=unreal.TextureCompressionSettings.TC_NORMALMAP)
    tex_orm = _import_texture(SOURCE / 'T_BeachPalmBark_ORM.png', 'T_BeachPalmBark_ORM',
                              srgb=False, compression=unreal.TextureCompressionSettings.TC_MASKS)
    tex_at = _import_texture(SOURCE / 'T_BeachPalmFrond_Atlas.png', 'T_BeachPalmFrond_Atlas',
                             srgb=True, compression=unreal.TextureCompressionSettings.TC_BC7, alpha_mips=True)
    tex_fl = _import_texture(SOURCE / 'T_BeachPalmFrond_Fields.png', 'T_BeachPalmFrond_Fields',
                             srgb=False, compression=unreal.TextureCompressionSettings.TC_MASKS)

    bark_mat = _build_bark_material(tex_bc, tex_n, tex_orm, tex_micro, micro_mf)
    frond_mat = _build_frond_material(tex_at, tex_fl)

    if materials_only:
        print('PALM_MATERIALS_ONLY_PASS')
        return

    for stem, mesh_path, _ in FORMS:
        form = data['forms'][stem]
        _import_palm_form(stem, mesh_path, form['screen_sizes'], bark_mat, frond_mat)


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'snapshot':
        snapshot_today()
    elif len(sys.argv) > 1 and sys.argv[1] == 'materials':
        build(materials_only=True)
    else:
        build()
