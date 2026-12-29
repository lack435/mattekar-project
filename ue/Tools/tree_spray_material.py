"""Import single-section evergreen trees with baked exposure and spray relief."""
import hashlib
import json
from pathlib import Path

import unreal

from autumn_birch_material import build as build_base, custom
from material_graph_edit import batch, quiet
from seasonal_vegetation_material import (
    UMBRELLA_SKY, apply as apply_season, conifer_root_cover, instance_position, season_inputs,
)
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh
from tree_needle_atlas import import_needle_atlas

def bind(material, node, label, source, output=''):
    pin = unreal.CustomInput()
    quiet(pin, 'input_name', label)
    quiet(node, 'inputs', [*node.get_editor_property('inputs'), pin])
    if not unreal.MaterialEditingLibrary.connect_material_expressions(source, output, node, label):
        raise RuntimeError('Cannot connect ' + label)


def finish(material, texture, relief_map, asset, description, shader, bark):
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    with batch(material) as graph:
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(material, 'opacity_mask_clip_value', .333)
        build_base(material, leaf_mask_from_uv=True)
        expressions = editing.get_material_expressions(material)
        pigment = next(node for node in expressions if isinstance(node, unreal.MaterialExpressionCustom)
                       and node.get_editor_property('description').startswith('Ivory bark'))
        uv = next(node for node in expressions if isinstance(node, unreal.MaterialExpressionTextureCoordinate)
                  and node.get_editor_property('coordinate_index') == 0)
        sample = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        quiet(sample, 'texture', texture)
        mask = custom(material, 'Evergreen sprays and solid wood',
                      'return UV.x < 1.5 ? Coverage : 1;',
                      [('UV', uv, ''), ('Coverage', sample, 'A')], unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        assert editing.connect_material_property(mask, '', prop.MP_OPACITY_MASK)
        winter, cover = season_inputs(material, 2600, 900)
        detail = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        quiet(detail, 'texture', relief_map)
        quiet(detail, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        visibility = editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        quiet(visibility, 'coordinate_index', 3)
        exposure = 'Sky.x'
        if asset in ('red-spire', 'red-fir', 'red-snag'):
            cover = conifer_root_cover(material, cover)
            # Open tips carry snow on the top of the fan. Its back and the
            # sheltered layers receive little even in a snow-covered stand.
            exposure = ('smoothstep(.045,.238,Sky.x)*.65*'
                        'lerp(.20,1.,smoothstep(-.18,.57,Parameters.TangentToWorld[2].z*Parameters.TwoSidedSign))')
        custom(material, UMBRELLA_SKY,
               'return float3('+exposure+',Shape.b,saturate(Spray.g*1.18-.16*length(Shape.rg-.5)));',
               [('Sky', visibility, ''), ('Shape', detail, 'RGB'), ('Spray', sample, 'RGB')])
        position = editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
        quiet(position, 'world_position_shader_offset',
              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        local = instance_position(material, position, False, 700, 100)
        bind(material, pigment, 'Spray', sample, 'RGB')
        bind(material, pigment, 'Winter', winter)
        bind(material, pigment, 'Cover', cover)
        bind(material, pigment, 'Local', local)
        height = unreal.CustomOutput()
        quiet(height, 'output_name', 'BarkHeight')
        quiet(height, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        pigment.set_editor_property('additional_outputs', [height])
        quiet(pigment, 'description', description)
        quiet(pigment, 'code', shader)
        transmission = next(node for node in expressions if isinstance(node, unreal.MaterialExpressionCustom)
                            and node.get_editor_property('description') == 'Only leaves transmit light')
        bind(material, transmission, 'Blade', detail, 'RGB')
        gain = '.46' if asset == 'jungle-canopy' else '.74'
        if asset in ('red-spire', 'red-fir', 'red-snag'):
            bind(material, transmission, 'Sky', visibility, '')
            quiet(transmission, 'code',
                  f'return Color*({gain}-.22*Blade.b+.09*length(Blade.rg-.5))'
                  '*lerp(.42,1.,smoothstep(.08,.78,Sky.y))*(1-step(1.5,UV.x));')
        else:
            quiet(transmission, 'code',
                  f'return Color*({gain}-.22*Blade.b+.09*length(Blade.rg-.5))*(1-step(1.5,UV.x));')
        # Leaf vein relief is finer than the fissures on the bole.
        relief = next(node for node in expressions if isinstance(node, unreal.MaterialExpressionCustom)
                      and node.get_editor_property('description').startswith('Fine bark relief'))
        bind(material, relief, 'Blade', detail, 'RGB')
        bind(material, relief, 'Height', pigment, 'BarkHeight')
        grain = '-G*min(1.0,.45/max(length(G),.0001))'
        wood_tex = None
        if bark is not None:
            wood = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
            quiet(wood, 'texture', bark)
            quiet(wood, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
            wood_tex = wood
            bind(material, pigment, 'BarkMap', wood, 'RGB')
            bind(material, relief, 'BarkMap', wood, 'RGB')
            grain = '(A*(BarkMap.r-.5)*4.2+B*(BarkMap.g-.5)*8.0)*sign(D)*inv'
            roughness = custom(material, 'Roughness along wood fibres',
                               'return UV.x < 1.5 ? .84 : Grain;',
                               [('UV', uv, ''), ('Grain', wood, 'A')], unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            # Feed the dry inputs before the weather film and the snow glints.
            film = next(node for node in expressions if isinstance(node, unreal.MaterialExpressionCustom)
                        and node.get_editor_property('description') == 'Vegetation moving water film')
            specular = custom(material, 'Dull winter needle wax',
                              'return UV.x < 1.5 ? lerp(.2,.043,saturate(Winter)*saturate(Cover)) : .06;',
                              [('UV', uv, ''), ('Winter', winter, ''), ('Cover', cover, '')],
                              unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            assert editing.connect_material_expressions(roughness, '', film, 'DryRoughness')
            assert editing.connect_material_expressions(specular, '', film, 'DrySpecular')
        quiet(relief, 'code', r"""
float3 N=normalize(Normal);
float3 X=ddx(P),Y=ddy(P);
float3 S=cross(Y,N),T=cross(N,X);
float D=dot(X,S);
float3 G=(S*ddx(Height)+T*ddy(Height))*sign(D)/max(abs(D),.0001);
float2 U=ddx(UV), V=ddy(UV);
float3 A=S*U.x+T*V.x, B=S*U.y+T*V.y;
float inv=rsqrt(max(max(dot(A,A),dot(B,B)),1e-16));
float3 Fold=(A*(Blade.r-.5)+B*(Blade.g-.5))*sign(D)*inv*2.05;
return normalize(N+(UV.x<1.5 ? Fold : GRAIN));
""".replace("GRAIN", grain))
        if asset == 'jungle-canopy':
            # UV3 carries baked sky access through the umbrella at every level.
            occlusion = custom(material, 'Shelter beneath the umbrella',
                               'return UV.x<1.5 ? lerp(.15,.48,smoothstep(.06,.72,Sky.x)) : .32;',
                               [('Sky', visibility, ''), ('UV', uv, '')],
                               unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            assert editing.connect_material_property(occlusion, '', prop.MP_AMBIENT_OCCLUSION)
        elif asset in ('red-spire', 'red-fir', 'red-snag'):
            # UV3.y carries baked 2-BVH hemisphere shelter; wood also folds in mip-filtered BarkMap.b
            # crevice occlusion so fibrous fissures read clearly in open shade without shimmering.
            occ_inputs = [('Sky', visibility, ''), ('UV', uv, '')]
            if wood_tex is not None:
                occ_inputs.append(('BarkMap', wood_tex, 'RGB'))
                occ_code = (
                    'float N=lerp(.32,1.,smoothstep(.06,.78,Sky.y));'
                    'float W=lerp(.38,1.,smoothstep(.15,.85,Sky.y))*lerp(.36,1.,smoothstep(.06,.74,BarkMap.b));'
                    'return UV.x<1.5 ? N : W;'
                )
            else:
                occ_code = (
                    'float N=lerp(.32,1.,smoothstep(.06,.78,Sky.y));'
                    'float W=lerp(.38,1.,smoothstep(.15,.85,Sky.y));'
                    'return UV.x<1.5 ? N : W;'
                )
            occlusion = custom(material, 'Shelter in redwood crown and trunk flutes',
                               occ_code, occ_inputs, unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            assert editing.connect_material_property(occlusion, '', prop.MP_AMBIENT_OCCLUSION)
        # Recompose after replacing dry inputs, so SurfaceTierEnabled's
        # Off branch reads the same values as the High tier on a dry day.
        if bark is not None and not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True):
            raise RuntimeError('Cannot refresh vegetation surface tiers')
        apply_season(material, asset)
    if graph.errors:
        raise RuntimeError(str(graph.errors))


def import_masks(tools, root, path):
    texture = import_needle_atlas(tools, root, path)
    if texture.get_editor_property('compression_settings') != unreal.TextureCompressionSettings.TC_MASKS:
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
    if texture.get_editor_property('srgb'):
        texture.set_editor_property('srgb', False)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=True)
    return texture


def build(root, assets, name, slot, description, shader):
    """Build one master for trees sharing a pair of needle and relief atlases."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    source = Path(unreal.Paths.project_dir())/'SourceArt'/root.removeprefix('/Game/')
    records = {asset: json.loads((source/(asset+'.provenance.json')).read_bytes()) for asset in assets}
    surface = records[assets[0]]['surface']
    atlas = source/surface['atlas']
    relief = source/surface['relief']
    if (hashlib.sha256(atlas.read_bytes()).hexdigest() != surface['sha256']
            or hashlib.sha256(relief.read_bytes()).hexdigest() != surface['relief_sha256']):
        raise ValueError('Payload mismatch for ' + name)
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    texture = import_needle_atlas(tools, root, atlas)
    detail = import_masks(tools, root, relief)
    bark = None
    if 'bark' in surface:
        path = source/surface['bark']
        if hashlib.sha256(path.read_bytes()).hexdigest() != surface['bark_sha256']:
            raise ValueError('Bark mismatch for ' + name)
        bark = import_masks(tools, root, path)
    material = unreal.load_asset(root+'/'+name) if unreal.EditorAssetLibrary.does_asset_exist(root+'/'+name) else (
        tools.create_asset(name, root, unreal.Material, unreal.MaterialFactoryNew()))
    finish(material, texture, detail, assets[0], description, shader, bark)
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
    for asset, record in records.items():
        if record['surface'] != surface:
            raise ValueError('Expected shared textures for ' + asset)
        install_tree(root, source, asset, record, slot, material)


def install_tree(root, source, asset, record, slot, material):
    glb = source/(asset+'.glb')
    for path, field in [(glb, 'export'), (source/(asset+'.mesh.json'), 'promotion')]:
        if hashlib.sha256(path.read_bytes()).hexdigest() != record[field]['sha256']:
            raise ValueError('Payload mismatch ' + str(path))
    mesh = import_mesh(root, asset, glb)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
        material_interface=material, material_slot_name=slot)])
    bound = record['geometry']['maximum_wind_offset_cm']
    for direction in ('positive', 'negative'):
        mesh.set_editor_property(direction+'_bounds_extension', unreal.Vector(bound, bound, bound))
    install(mesh)
    for level in range(len(record['lod']['screen_sizes'])):
        stem = asset + (f'-lod{level}' if level else '')
        spec = json.loads((source/(stem+'.provenance.json')).read_bytes())
        if editor.get_num_uv_channels(mesh, level) != 4 or mesh.get_num_triangles(level) != spec['geometry']['triangles']:
            raise RuntimeError('Lost topology or pivots in ' + stem)
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    unreal.log('EVERGREEN_SAVED '+mesh.get_path_name())
