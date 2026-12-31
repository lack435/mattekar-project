"""Build both green (0x020004BE) and wetland olive (0x020012FF) finishes on the forked weeping
broadleaf V0 + V1 using public willow spray atlas textures, accepted T_TwinElmWood bark,
zero-stretch pendulum strand wind (still limbs), and shared seasonal vegetation response."""
import hashlib
import json
from pathlib import Path

try:
    import unreal
except ImportError:
    unreal = None

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
TWIN_ELM_WOOD = f'{ROOT}/T_TwinElmWood'
TWIN_ELM_GRAIN = f'{ROOT}/T_TwinElmGrain'
WILLOW_ATLAS_NAME = 'T_WeepingWillowSpray_Atlas'
WILLOW_FIELDS_NAME = 'T_WeepingWillowSpray_Fields'
WEEPING_MANIFEST_PREFIXES = (
    'temperate-forked-weeping-tree',
    'temperate-forked-weeping-tree-v1',
)

# Rigid pendulum wind around each hanging strand's top twig attachment (Pivot):
# wood limbs carry Mask=0 (100% still), hanging willow curtains sway softly with zero stretching.
PENDULUM_TURN_HLSL = (
    'float3 Rest=normalize(End-Pivot); float3 Down=float3(0,0,-1); '
    'float3 Gust=Force+Rest*(length(Force.xy)*.22); '
    'float3 Torque=cross(Down,Gust); float A=length(Torque); '
    'return float4(Torque/max(A,.0001),.19*tanh(A/34.0)*saturate(Mask));'
)


def verify_willow_texture_hashes(source):
    """Verify both public willow spray PNGs exist and match the SHA-256 hashes recorded in
    every forked weeping broadleaf provenance manifest under source."""
    source = Path(source)
    albedo_png = source / f'{WILLOW_ATLAS_NAME}.png'
    fields_png = source / f'{WILLOW_FIELDS_NAME}.png'
    if not albedo_png.is_file() or not fields_png.is_file():
        raise RuntimeError(f'Missing public willow spray textures under {source}')

    actual_albedo = hashlib.sha256(albedo_png.read_bytes()).hexdigest()
    actual_fields = hashlib.sha256(fields_png.read_bytes()).hexdigest()

    manifests = []
    for base in WEEPING_MANIFEST_PREFIXES:
        for suffix in ('', '-lod1', '-lod2', '-lod3', '-lod4',
                       '-bare-lod0', '-bare-lod1', '-bare-lod2', '-bare-lod3', '-bare-lod4'):
            path = source / f'{base}{suffix}.provenance.json'
            if not path.is_file():
                raise RuntimeError(f'Missing forked weeping provenance manifest: {path}')
            manifests.append(path)

    for path in manifests:
        record = json.loads(path.read_text(encoding='ascii'))
        spray = record.get('spray_atlas')
        if not isinstance(spray, dict):
            raise RuntimeError(f'Missing spray_atlas provenance in {path}')
        if spray.get('file') != albedo_png.name or spray.get('sha256') != actual_albedo:
            raise RuntimeError(
                f'Willow spray atlas hash mismatch in {path.name}: '
                f'expected {spray.get("sha256")}, got {actual_albedo}'
            )
        if spray.get('fields_file') != fields_png.name or spray.get('fields_sha256') != actual_fields:
            raise RuntimeError(
                f'Willow spray fields hash mismatch in {path.name}: '
                f'expected {spray.get("fields_sha256")}, got {actual_fields}'
            )
    return albedo_png, fields_png


def ensure_willow_textures():
    """Import or reload the public willow strand atlas and per-leaflet fields map."""
    import swamp_spray_leaf_material as spray_mat

    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    albedo_png, fields_png = verify_willow_texture_hashes(source)
    albedo = spray_mat.import_spray_texture(albedo_png, WILLOW_ATLAS_NAME, is_albedo=True, root=ROOT)
    fields = spray_mat.import_spray_texture(fields_png, WILLOW_FIELDS_NAME, is_albedo=False, root=ROOT)
    return albedo, fields


def finish(material, source, spray_albedo, spray_fields, vertex, uv, turn, moved, position):
    """Connect the dry willow spray + TwinElm V-collar bark surface before seasonal & wet-film layers."""
    from autumn_birch_material import custom
    from bark_micro_detail import ensure_bark_micro_detail_mf
    from material_graph_edit import quiet
    from seasonal_vegetation_material import SPRING_PALETTE_INDEX, WORLD_MPC, instance_position

    mel = unreal.MaterialEditingLibrary
    cmot = unreal.CustomMaterialOutputType
    prop = unreal.MaterialProperty
    tools = unreal.AssetToolsHelpers.get_asset_tools()

    wood_tex = unreal.load_asset(TWIN_ELM_WOOD)
    grain_tex = unreal.load_asset(TWIN_ELM_GRAIN)
    if wood_tex is None or grain_tex is None:
        raise RuntimeError('Missing accepted T_TwinElmWood or T_TwinElmGrain')

    def node(cls, x=0, y=0):
        return mel.create_material_expression(material, cls, x, y)

    quiet(turn, 'code', PENDULUM_TURN_HLSL)

    # CPD 13 selects the wetland olive 0x020012FF finish (written by AcSeasonVegetation).
    olive = node(unreal.MaterialExpressionScalarParameter, -1600, 520)
    quiet(olive, 'parameter_name', 'OliveFork')
    quiet(olive, 'use_custom_primitive_data', True)
    quiet(olive, 'primitive_data_index', SPRING_PALETTE_INDEX)

    night_blend = node(unreal.MaterialExpressionCollectionParameter, -1600, 600)
    night_blend.set_editor_property('collection', unreal.load_asset(WORLD_MPC))
    night_blend.set_editor_property('parameter_name', 'NightBlend')

    rest = node(unreal.MaterialExpressionWorldPosition, -1600, 680)
    quiet(rest, 'world_position_shader_offset',
          unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    local = instance_position(material, rest, False, -1400, 680)

    albedo_s = node(unreal.MaterialExpressionTextureSample, -1200, 40)
    quiet(albedo_s, 'texture', spray_albedo)
    quiet(albedo_s, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    if not mel.connect_material_expressions(uv, '', albedo_s, 'UVs'):
        raise RuntimeError('Cannot connect willow albedo UVs')

    fields_s = node(unreal.MaterialExpressionTextureSample, -1200, 260)
    quiet(fields_s, 'texture', spray_fields)
    quiet(fields_s, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    if not mel.connect_material_expressions(uv, '', fields_s, 'UVs'):
        raise RuntimeError('Cannot connect willow fields UVs')

    mask = custom(material, 'Willow spray alpha or solid wood',
                  'return UV.x < 1.5 ? Coverage : 1.0;',
                  [('UV', uv, ''), ('Coverage', albedo_s, 'A')], cmot.CMOT_FLOAT1)
    quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
    quiet(material, 'opacity_mask_clip_value', 0.333)
    quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    quiet(material, 'two_sided', True)
    if not mel.connect_material_property(mask, '', prop.MP_OPACITY_MASK):
        raise RuntimeError('Cannot connect forked tree opacity mask')

    uv3 = node(unreal.MaterialExpressionTextureCoordinate, -1200, 460)
    quiet(uv3, 'coordinate_index', 3)
    uv4 = node(unreal.MaterialExpressionTextureCoordinate, -1200, 560)
    quiet(uv4, 'coordinate_index', 4)
    page_obj = node(unreal.MaterialExpressionTextureObject, -1200, 660)
    quiet(page_obj, 'texture', wood_tex)

    surf = node(unreal.MaterialExpressionCustom, -500, 100)
    quiet(surf, 'description', 'Forked weeping willow atlas and TwinElm bark')
    quiet(surf, 'output_type', cmot.CMOT_FLOAT3)
    quiet(surf, 'code', source.read_text(encoding='ascii').strip())
    bindings = [
        ('UV', uv, ''),
        ('ParentUV', uv3, ''),
        ('Collar', uv4, ''),
        ('Color', vertex, ''),
        ('NormalWS', moved, ''),
        ('WorldPos', position, ''),
        ('LocalPos', local, ''),
        ('SprayRGB', albedo_s, 'RGB'),
        ('Fields', fields_s, 'RGBA'),
        ('Page', page_obj, ''),
        ('Olive', olive, ''),
        ('NightBlend', night_blend, ''),
    ]
    pins = []
    for pname, _, _ in bindings:
        ci = unreal.CustomInput()
        quiet(ci, 'input_name', pname)
        pins.append(ci)
    surf.set_editor_property('inputs', pins)

    outs = []
    for oname, otype in (
        ('OutSubsurface', cmot.CMOT_FLOAT3),
        ('OutRoughness', cmot.CMOT_FLOAT1),
        ('OutSpecular', cmot.CMOT_FLOAT1),
        ('OutNormalWS', cmot.CMOT_FLOAT3),
        ('OutTangentWS', cmot.CMOT_FLOAT3),
        ('OutBitangentWS', cmot.CMOT_FLOAT3),
    ):
        co = unreal.CustomOutput()
        co.set_editor_property('output_name', oname)
        co.set_editor_property('output_type', otype)
        outs.append(co)
    surf.set_editor_property('additional_outputs', outs)

    for pname, src, spin in bindings:
        if not mel.connect_material_expressions(src, spin, surf, pname):
            raise RuntimeError('Cannot bind forked tree surface input: ' + pname)

    grain = node(unreal.MaterialExpressionMaterialFunctionCall, 120, -180)
    if not grain.set_material_function(unreal.load_asset(ensure_bark_micro_detail_mf(tools))):
        raise RuntimeError('Cannot bind bark micro detail MF')
    grain_obj = node(unreal.MaterialExpressionTextureObject, -260, -420)
    quiet(grain_obj, 'texture', grain_tex)
    quiet(grain_obj, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)

    detail_uv = custom(material, 'Bark grain UV',
                       'return float2(UV.x*8.0,(UV.y-1.0)*1.282*8.0);',
                       [('UV', uv, '')], cmot.CMOT_FLOAT2)
    wood_mask = custom(material, 'Wood mask', 'return step(1.5, UV.x);',
                       [('UV', uv, '')], cmot.CMOT_FLOAT1)
    alb_str = node(unreal.MaterialExpressionConstant, -160, -520)
    quiet(alb_str, 'r', 0.24)
    nrm_str = node(unreal.MaterialExpressionConstant, -160, -600)
    quiet(nrm_str, 'r', 0.36)

    for pin_name, src, spin in (
        ('DetailTex', grain_obj, ''),
        ('BaseColor', surf, ''),
        ('WorldNormal', surf, 'OutNormalWS'),
        ('TangentWS', surf, 'OutTangentWS'),
        ('BitangentWS', surf, 'OutBitangentWS'),
        ('DetailUV', detail_uv, ''),
        ('WoodMask', wood_mask, ''),
        ('AlbedoStrength', alb_str, ''),
        ('NormalStrength', nrm_str, ''),
    ):
        if not mel.connect_material_expressions(src, spin, grain, pin_name):
            raise RuntimeError('Cannot bind bark micro detail pin: ' + pin_name)

    for src, spin, target in (
        (grain, 'OutBaseColor', prop.MP_BASE_COLOR),
        (grain, 'OutWorldNormal', prop.MP_NORMAL),
        (surf, 'OutSubsurface', prop.MP_SUBSURFACE_COLOR),
        (surf, 'OutRoughness', prop.MP_ROUGHNESS),
        (surf, 'OutSpecular', prop.MP_SPECULAR),
    ):
        if not mel.connect_material_property(src, spin, target):
            raise RuntimeError(f'Cannot connect forked tree {target}')


def build(material, source=None):
    from autumn_birch_material import build as build_base
    from material_graph_edit import batch
    import seasonal_vegetation_material

    source = source or Path(__file__).with_name('forked_weeping_tree_fields.hlsl')
    spray_albedo, spray_fields = ensure_willow_textures()
    with batch(material) as graph:
        build_base(
            material,
            leaf_mask_from_uv=True,
            finish=lambda *args: finish(material, source, spray_albedo, spray_fields, *args),
        )
        seasonal_vegetation_material.apply(material, 'temperate-forked-weeping-tree')
    if graph.errors:
        raise RuntimeError('Forked tree shaders: ' + str(graph.errors))
