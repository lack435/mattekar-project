"""Rebuild the accepted opaque fern surface from public, hash-pinned textures."""
import hashlib

import unreal

from material_graph_edit import batch, quiet, surface_node


def _texture(source, root, record, name, normal):
    path = source/record['file']
    if hashlib.sha256(path.read_bytes()).hexdigest() != record['sha256']:
        raise ValueError('Fern texture does not match its authored provenance: '+path.name)
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(path), destination_path=root+'/Textures',
            destination_name=name, automated=True, replace_existing=True, save=False,
            factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = unreal.load_asset(root+'/Textures/'+name)
    result.set_editor_property('srgb', not normal)
    result.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP
        if normal else unreal.TextureCompressionSettings.TC_BC7)
    result.set_editor_property('never_stream', False)
    result.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    result.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    assert unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False)
    return result


def apply(material, source, root, record):
    # The world fern itself now wears the forest fern's surface (#4298); its record keeps these
    # maps for this master, which the shrub-stones brush still wears.
    surface = record['surface']['world_fern_tissue']
    assert surface['kind'] == 'FernLeafSurfaceV2'
    base = _texture(source, root, surface['base_roughness'], 'T_WorldFernBaseRoughness', False)
    normal = _texture(source, root, surface['normal'], 'T_WorldFernNormal', True)
    editing = unreal.MaterialEditingLibrary
    wet = next(n for n in editing.get_material_expressions(material)
        if isinstance(n, unreal.MaterialExpressionCustom)
        and n.get_editor_property('description') == 'Vegetation moving water film')
    old_normal = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_NORMAL)
    assert isinstance(old_normal, unreal.MaterialExpressionNormalize)
    normal_add = editing.get_inputs_for_material_expression(material, old_normal)[0]
    assert isinstance(normal_add, unreal.MaterialExpressionAdd)
    # Insert dry tissue before the existing rain film, preserving its normal delta and wind.
    with batch(material) as build:
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_OPAQUE)
        quiet(material, 'dithered_lod_transition', True)
        vertex = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        uv = editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        samples = []
        for value in (base, normal):
            sample = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
            sample.set_editor_property('texture', value)
            assert editing.connect_material_expressions(uv, '', sample, 'UVs')
            samples.append(sample)
        outputs = surface_node(material, """
float Leaf=1-step(1.5,UV.x);
float3 Tissue=float3(Base.r*.65,Base.g*.82,Base.r*.25)*Color.rgb;
float3 DryColor=lerp(Color.rgb,Tissue,Leaf);
float DryRoughness=lerp(.91,Base.a,Leaf);
float3 DryNormal=normalize(lerp(float3(0,0,1),Normal.rgb,Leaf));
float3 Transmission=Tissue*.50*Leaf;
""", dict(UV=uv, Color=vertex, Base=(samples[0], 'RGBA'), Normal=(samples[1], 'RGB')),
            [('DryColor', 3), ('DryRoughness', 1), ('DryNormal', 3), ('Transmission', 3)])
        assert editing.connect_material_expressions(outputs['DryColor'], '', wet, 'DryColor')
        assert editing.connect_material_expressions(outputs['DryRoughness'], '', wet, 'DryRoughness')
        assert editing.connect_material_expressions(outputs['DryNormal'], '', normal_add, 'A')
        assert editing.connect_material_property(outputs['Transmission'], '', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    if build.errors:
        raise RuntimeError('Fern material failed to compile: '+str(build.errors))
