"""Reusable near-only bark micro-detail Material Function (MF_BarkMicroDetail).

Adds fine woody bark grain and hairline cracks at close range (~16 px/cm at 32 cm tile scale)
without shifting the passed macro bark colour (strictly neutral-mean B channel) and skips the
texture sample completely beyond FadeEndCm (~5.8 m) and on non-wood vertices via HLSL [branch]
+ Texture2DSampleGrad, so far LODs (LOD1-3) and distant stands pay zero texture fetch cost.

Any tree species (layered fir, beach palm, young firs, elder) can call MF_BarkMicroDetail
with its own 512x512 packed linear RGBA micro-detail texture:
  R: tangent micro-normal X (neutral 0.5)
  G: tangent micro-normal Y (neutral 0.5)
  B: neutral-mean micro light/dark albedo modulation (exact mean 0.500)
  A: neutral-mean micro roughness modulation (exact mean 0.500, optional)
"""
import hashlib
import inspect
import unreal

from material_graph_edit import FunctionInterface
from tree_needle_atlas import import_needle_atlas

MF_PATH = '/Game/Mattekar/Rendition/WorldArt/Shared'
MF_NAME = 'MF_BarkMicroDetail'
FINGERPRINT_TAG = 'MattekarGeneratorFingerprint'

MICRO_HLSL = """
float dist = length(WorldPos - CameraPos);
float fade = (1.0 - smoothstep(FadeStartCm, FadeEndCm, dist)) * saturate(WoodMask);
float3 outBC = BaseColor;
float3 outN = normalize(WorldNormal);
float2 ddxUV = clamp(ddx(DetailUV), -0.03, 0.03);
float2 ddyUV = clamp(ddy(DetailUV), -0.03, 0.03);
[branch]
if (fade > 0.001) {
    float4 d = Texture2DSampleGrad(DetailTex, DetailTexSampler, DetailUV, ddxUV, ddyUV);
    float2 dn = (d.rg - 0.5) * (2.0 * NormalStrength * fade);
    float3 t = TangentWS - outN * dot(TangentWS, outN);
    float tLen = length(t);
    t = (tLen > 0.001) ? (t / tLen) : normalize(cross(outN, (abs(outN.z) < 0.9) ? float3(0, 0, 1) : float3(1, 0, 0)));
    float3 b = normalize(cross(outN, t));
    if (dot(b, BitangentWS) < 0.0) { b = -b; }
    outN = normalize(outN + t * dn.x + b * dn.y);
    float microLum = 1.0 + (d.b - 0.5) * (2.0 * AlbedoStrength * fade);
    outBC = BaseColor * max(0.25, microLum);
}
OutWorldNormal = outN;
return outBC;
""".strip()


def graph_fingerprint():
    src = '\n'.join((inspect.getsource(_rebuild_graph), MICRO_HLSL, MF_PATH, MF_NAME))
    return hashlib.sha256(src.encode('utf-8')).hexdigest()


def _default_micro_asset_name(filename):
    stem = filename.rsplit('.', 1)[0]
    parts = [p for p in stem.replace('-', '_').split('_') if p]
    return 'T_' + ''.join(p[0].upper() + p[1:] for p in parts)


def import_micro_detail_texture(tools, root, path, asset_name=None):
    """Import a linear RGBA micro-detail map (sRGB=False, BC7) under its own asset name and save only if dirty."""
    from tree_needle_atlas import ATLAS_NAMES, imported_source_md5
    if asset_name is None and path.name in ATLAS_NAMES:
        texture = import_needle_atlas(tools, root, path)
    else:
        name = asset_name or _default_micro_asset_name(path.name)
        assert name != 'T_ConiferNeedleAtlas', 'Micro-detail texture must not overwrite T_ConiferNeedleAtlas'
        library = unreal.EditorAssetLibrary
        obj_path = root + '/' + name
        texture = None
        if library.does_asset_exist(obj_path):
            recorded = imported_source_md5(library.find_asset_data(obj_path).get_tag_value('AssetImportData'))
            if recorded == hashlib.md5(path.read_bytes()).hexdigest():
                texture = unreal.load_asset(obj_path)
        if texture is None:
            task = unreal.AssetImportTask()
            task.filename = str(path)
            task.destination_path = root
            task.destination_name = name
            task.automated = True
            task.replace_existing = True
            task.save = True
            tools.import_asset_tasks([task])
            texture = unreal.load_asset(obj_path)
        if not isinstance(texture, unreal.Texture2D):
            raise RuntimeError('Bark micro-detail texture import failed: ' + obj_path)
        if texture.get_editor_property('do_scale_mips_for_alpha_coverage'):
            texture.set_editor_property('do_scale_mips_for_alpha_coverage', False)
    if texture.get_editor_property('compression_settings') != unreal.TextureCompressionSettings.TC_BC7:
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    if texture.get_editor_property('srgb'):
        texture.set_editor_property('srgb', False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=True):
        raise RuntimeError('Bark micro-detail texture save failed: ' + texture.get_path_name())
    return texture


def _rebuild_graph(mf):
    mel = unreal.MaterialEditingLibrary
    iface = FunctionInterface(mf)

    def mk(cls, x, y):
        return mel.create_material_expression_in_function(mf, cls, x, y)

    fi_bc = iface.input('BaseColor', unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -760, -280)
    fi_n = iface.input('WorldNormal', unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -760, -180)
    fi_uv = iface.input('DetailUV', unreal.FunctionInputType.FUNCTION_INPUT_VECTOR2, -760, -80)
    fi_t = iface.input('TangentWS', unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -760, 20)
    fi_b = iface.input('BitangentWS', unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -760, 120)
    fi_tex = iface.input('DetailTex', unreal.FunctionInputType.FUNCTION_INPUT_TEXTURE2D, -760, 220)
    # Thumbnails compile the function outside its callers. Supply a preview
    # texture while keeping the per-species detail map a required input.
    fallback = mk(unreal.MaterialExpressionTextureObject, -1040, 130)
    fallback.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/DefaultTexture.DefaultTexture'))
    assert mel.connect_material_expressions(fallback, '', fi_tex, 'Preview')

    def default_scalar(pin, value, y):
        pin.set_editor_property('use_preview_value_as_default', True)
        preview = mk(unreal.MaterialExpressionConstant, -980, y)
        preview.set_editor_property('r', value)
        assert mel.connect_material_expressions(preview, '', pin, 'Preview')

    fi_mask = iface.input('WoodMask', unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 320)
    default_scalar(fi_mask, 1.0, 320)

    fi_as = iface.input('AlbedoStrength', unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 420)
    default_scalar(fi_as, 0.28, 420)

    fi_ns = iface.input('NormalStrength', unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 520)
    default_scalar(fi_ns, 0.50, 520)

    fi_f0 = iface.input('FadeStartCm', unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 620)
    default_scalar(fi_f0, 220.0, 620)

    fi_f1 = iface.input('FadeEndCm', unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -760, 720)
    default_scalar(fi_f1, 580.0, 720)

    wpos = mk(unreal.MaterialExpressionWorldPosition, -520, -400)
    wpos.set_editor_property(
        'world_position_shader_offset',
        unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS,
    )
    cpos = mk(unreal.MaterialExpressionCameraPositionWS, -520, -320)

    custom = mk(unreal.MaterialExpressionCustom, -180, 0)
    custom.set_editor_property('description', 'Near-only bark micro-detail (branch-skipped > 6 m)')
    custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('code', MICRO_HLSL)

    bindings = [
        ('BaseColor', fi_bc),
        ('WorldNormal', fi_n),
        ('DetailUV', fi_uv),
        ('TangentWS', fi_t),
        ('BitangentWS', fi_b),
        ('DetailTex', fi_tex),
        ('WoodMask', fi_mask),
        ('AlbedoStrength', fi_as),
        ('NormalStrength', fi_ns),
        ('FadeStartCm', fi_f0),
        ('FadeEndCm', fi_f1),
        ('WorldPos', wpos),
        ('CameraPos', cpos),
    ]
    pins = []
    for name, _ in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        pins.append(item)
    custom.set_editor_property('inputs', pins)

    out_n_pin = unreal.CustomOutput()
    out_n_pin.set_editor_property('output_name', 'OutWorldNormal')
    out_n_pin.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('additional_outputs', [out_n_pin])

    for name, src in bindings:
        assert mel.connect_material_expressions(src, '', custom, name)

    fo_bc = iface.output('OutBaseColor', 240, -60)
    fo_n = iface.output('OutWorldNormal', 240, 80)
    assert mel.connect_material_expressions(custom, '', fo_bc, '')
    assert mel.connect_material_expressions(custom, 'OutWorldNormal', fo_n, '')
    iface.finish()


def ensure_bark_micro_detail_mf(tools, mf_path=MF_PATH, mf_name=MF_NAME, force=False):
    """Ensure MF_BarkMicroDetail exists and is current; return its object path."""
    obj = f'{mf_path}/{mf_name}.{mf_name}'
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary
    fp = graph_fingerprint()
    mf = unreal.load_asset(obj) if eal.does_asset_exist(obj) else None
    if not force and mf is not None and eal.get_metadata_tag(mf, FINGERPRINT_TAG) == fp:
        return obj
    if mf is None:
        mf = tools.create_asset(mf_name, mf_path, unreal.MaterialFunction, unreal.MaterialFunctionFactoryNew())
    if mf is None:
        raise RuntimeError('Failed to create ' + obj)
    _rebuild_graph(mf)
    eal.set_metadata_tag(mf, FINGERPRINT_TAG, fp)
    mel.update_material_function(mf, None)
    eal.save_asset(obj)
    unreal.log('[bark-micro-detail] built reusable MF -> ' + obj)
    return obj
