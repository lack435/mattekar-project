"""Build dedicated masked feathery cypress leaf masters for the #9856 swamp family.

Leaves M_SwampYellowLeaves untouched (other trees share it). Each new master carries:
  - BLEND_MASKED (clip 0.333) + MSM_TWO_SIDED_FOLIAGE + TwoSided + DitheredLODTransition,
  - 2-texture sample layout: 2x2 cypress spray RGBA albedo (alpha-coverage mip scaling) +
    linear Fields map (R=NormalX, G=NormalY, B=Translucency, A=Roughness),
  - exact rooted bough spring wind matching M_SwampLargeGreenBark / M_SwampYellowBark,
  - restrained subsurface scattering so leaflets keep crisp light-and-dark shading,
  - all-leaf vegetation weather film (wetness + SurfaceResponse tiers on save),
  - all four seasons, winter snow dusting / bare-crown swap, and #10169 calm spring night.
"""
import unreal
from autumn_birch_material import build as build_tree, custom
from material_graph_edit import batch, quiet
import material_weather_intent
import seasonal_vegetation_material as seasons

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'

LEAF_NORMAL_HLSL = """
float3 N = normalize(Normal);
float3 X = ddx(P), Y = ddy(P);
float3 S = cross(Y, N), T = cross(N, X);
float D = dot(X, S);
float2 U = ddx(UV), V = ddy(UV);
float3 A = S * U.x + T * V.x, B = S * U.y + T * V.y;
float inv = rsqrt(max(max(dot(A, A), dot(B, B)), 1e-16));
float3 Perturb = (A * (Fields.r - .5) + B * (Fields.g - .5)) * sign(D) * inv * 0.95;
return normalize(N + Perturb);
"""


def import_spray_texture(source_path, asset_name, *, is_albedo, root=ROOT):
    """Import a spray atlas texture; albedo gets BC7 + alpha-coverage mip scaling so crowns hold at distance."""
    pkg = f'{root}/{asset_name}'
    task = unreal.AssetImportTask()
    task.filename = str(source_path)
    task.destination_path = root
    task.destination_name = asset_name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(pkg)
    if not isinstance(tex, unreal.Texture2D):
        raise RuntimeError(f'Spray texture import failed: {pkg}')
    if is_albedo:
        tex.set_editor_property('srgb', True)
        tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
        tex.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        tex.set_editor_property('never_stream', False)
        tex.set_editor_property('do_scale_mips_for_alpha_coverage', True)
        tex.set_editor_property('alpha_coverage_thresholds', unreal.Vector4(0.0, 0.0, 0.0, 0.333))
    else:
        tex.set_editor_property('srgb', False)
        tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        tex.set_editor_property('never_stream', False)
        tex.set_editor_property('do_scale_mips_for_alpha_coverage', False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(tex, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save spray texture: {pkg}')
    return tex


def _bind(material, node, name, source, output=''):
    editing = unreal.MaterialEditingLibrary
    inputs = list(node.get_editor_property('inputs'))
    if not any(str(i.get_editor_property('input_name')) == name for i in inputs):
        pin = unreal.CustomInput()
        quiet(pin, 'input_name', name)
        inputs.append(pin)
        quiet(node, 'inputs', inputs)
    if not editing.connect_material_expressions(source, output, node, name):
        raise RuntimeError(f'Cannot bind {name}')


def build(material, albedo_texture, fields_texture, *, tint=(0.94, 1.05, 0.82),
          far_tint=(0.76, 0.88, 0.84), far_leaf_rgb=(0.055, 0.135, 0.032),
          sss_range=(0.02, 0.14)):
    """Build or rebuild a masked feathery spray leaf master in place."""
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(material) as graph:
        # Build base rooted bough spring wind + weather film graph
        build_tree(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(material, 'opacity_mask_clip_value', 0.333)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(material, 'two_sided', True)
        quiet(material, 'dithered_lod_transition', True)
        quiet(material, 'used_with_instanced_static_meshes', True)

        expressions = list(editing.get_material_expressions(material))
        uv = next(n for n in expressions if isinstance(n, unreal.MaterialExpressionTextureCoordinate)
                  and n.get_editor_property('coordinate_index') == 0)

        # Sample 1: RGBA albedo + alpha (alpha-coverage mip scaled)
        albedo_sample = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        quiet(albedo_sample, 'texture', albedo_texture)
        quiet(albedo_sample, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        assert editing.connect_material_expressions(uv, '', albedo_sample, 'UVs')

        # Sample 2: Linear Fields (R=NormalX, G=NormalY, B=Translucency, A=Roughness)
        fields_sample = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        quiet(fields_sample, 'texture', fields_texture)
        quiet(fields_sample, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        assert editing.connect_material_expressions(uv, '', fields_sample, 'UVs')

        # Opacity mask straight from spray alpha (clipped at 0.333)
        assert editing.connect_material_property(albedo_sample, 'A', prop.MP_OPACITY_MASK)

        # Patch pigment, wind spring, micro-normal, and restrained subsurface
        tr, tg, tb = tint
        ftr, ftg, ftb = far_tint
        flr, flg, flb = far_leaf_rgb
        s_lo, s_hi = sss_range
        for node in expressions:
            if not isinstance(node, unreal.MaterialExpressionCustom):
                continue
            desc = node.get_editor_property('description')
            if desc.startswith('Ivory bark'):
                _bind(material, node, 'Spray', albedo_sample, 'RGB')
                cam_pos = editing.create_material_expression(material, unreal.MaterialExpressionCameraPositionWS)
                world_pos = editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
                _bind(material, node, 'CamPos', cam_pos, '')
                _bind(material, node, 'WorldPos', world_pos, '')
                quiet(node, 'description', 'Swamp cypress spray saved surface')
                quiet(node, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
                # Crisp brown twigs up close (0.5-14 m); fade twig brown into clean leaf at 14-42 m,
                # and gently cool/deepen far canopy tint (28-85 m) so sunlit valley stands match Original!
                quiet(node, 'code', (
                    'float Dist = length(WorldPos - CamPos);'
                    'float Far = saturate((Dist - 1400.0) / 2800.0);'
                    'float FarTint = saturate((Dist - 2800.0) / 5700.0);'
                    'float Wood = saturate((Spray.r - Spray.g * 0.90) * 7.5);'
                    f'float3 CleanLeaf = float3({flr:.4f}, {flg:.4f}, {flb:.4f});'
                    'float3 Base = lerp(Spray, CleanLeaf, Far * Wood * 0.88);'
                    f'float3 TintUse = lerp(float3({tr:.4f}, {tg:.4f}, {tb:.4f}), float3({ftr:.4f}, {ftg:.4f}, {ftb:.4f}), FarTint);'
                    'return Base * Color.rgb * TintUse;'
                ))
            elif desc == 'Rooted branch spring turn':
                # Match M_SwampLargeGreenBark / M_SwampYellowLeaves exact wind amplitude so sprays stay locked to twigs!
                quiet(node, 'code', node.get_editor_property('code').replace('.20*tanh(A/45.0)', '.30*tanh(A/28.0)'))
            elif desc.startswith('Fine bark relief'):
                _bind(material, node, 'UV', uv, '')
                _bind(material, node, 'Fields', fields_sample, 'RGB')
                quiet(node, 'description', 'Swamp cypress leaflet normal')
                quiet(node, 'code', LEAF_NORMAL_HLSL)
            elif desc == 'Only leaves transmit light':
                # Restrained warm-tinted subsurface: twigs transmit almost nothing (Fields.b ~ 0.04),
                # thin leaflets transmit moderately with low blue scatter so shade stays crisp, never hazy blue!
                _bind(material, node, 'Fields', fields_sample, 'RGB')
                quiet(node, 'description', 'Swamp cypress restrained translucency')
                quiet(node, 'code', f'return Color * float3(1.04, 1.00, 0.70) * lerp({s_lo:.4f}, {s_hi:.4f}, Fields.b);')

        # Low specular (0.06) eliminates pale grazing Fresnel sheen on shaded cards AND keeps rain
        # darkly damp rather than chalk-white!
        spec = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(spec, 'r', 0.06)
        assert editing.connect_material_property(spec, '', prop.MP_SPECULAR)

        # Feed per-leaflet dry roughness (Fields.a) BEFORE composing weather so both the wet film
        # AND the Off-tier SurfaceTierEnabled gate receive identical dry roughness!
        films = [e for e in editing.get_material_expressions(material)
                 if isinstance(e, unreal.MaterialExpressionCustom)
                 and e.get_editor_property('description') == 'Vegetation moving water film']
        if len(films) != 1:
            raise RuntimeError(f'Expected 1 vegetation wet film, found {len(films)}')
        assert editing.connect_material_expressions(fields_sample, 'A', films[0], 'DryRoughness')
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True, False, True):
            raise RuntimeError('Cannot compose all-leaf vegetation weather')

        # Apply all four seasons, winter snow dusting / bare swap, and #10169 calm spring night!
        seasons.apply(material, 'temperate-wetland-leaves')

    if graph.errors:
        raise RuntimeError('Swamp cypress spray shader errors: ' + str(graph.errors))
    material_weather_intent.require(material, material.get_path_name().split('.')[0])
    return material
