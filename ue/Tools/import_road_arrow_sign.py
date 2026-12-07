"""Import the public road-arrow bundle and its shared atlas variants outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from authored_roof_weather import OAK, compose_exterior
from material_graph_edit import batch, quiet, require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/RoadArrowSign'
ROOT = '/Game/Mattekar/Rendition/WorldArt/RoadArrowSign'


def payload():
    manifest = json.loads((SOURCE / 'manifest.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.road-arrow-sign.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid road-arrow payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Payload mismatch: ' + name)
    labels = json.loads((SOURCE / 'labels.json').read_text(encoding='ascii'))
    identities = [entry['weenie_class_id'] for entry in labels['labels']]
    if len(set(identities)) != len(identities) or not identities or labels['grid'] <= 0:
        raise ValueError('Invalid road-arrow labels')
    return manifest, labels


def save(asset):
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + asset.get_path_name())
    return asset


def texture(channel, filename):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / filename)
    task.destination_path = ROOT
    task.destination_name = 'T_' + channel
    task.automated = task.replace_existing = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    value = unreal.load_asset(ROOT + '/' + task.destination_name)
    if not value:
        raise RuntimeError('Cannot import texture ' + channel)
    # Never change source gamma/compression while an import build still owns it.
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    value.srgb = channel == 'BaseColor'
    if channel == 'Normal':
        value.compression_settings = unreal.TextureCompressionSettings.TC_NORMALMAP
        value.flip_green_channel = True
    elif channel != 'BaseColor':
        value.compression_settings = unreal.TextureCompressionSettings.TC_GRAYSCALE
    value.never_stream = False
    value.max_texture_size = 4096 if channel in ('BaseColor', 'Normal', 'DestinationInk') else 2048
    value.set_editor_property('max_texture_size', value.max_texture_size,
        notify_mode=unreal.PropertyAccessChangeNotifyMode.ALWAYS)
    return save(value)


def material(textures, grid):
    candidate = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary

    def node(kind):
        return editing.create_material_expression(candidate, kind)

    def link(source, output, target, pin):
        if not editing.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Cannot connect ' + pin)

    def sample(channel):
        value = node(unreal.MaterialExpressionTextureSampleParameter2D)
        quiet(value, 'parameter_name', channel)
        value.set_editor_property('texture', textures[channel])
        return value

    with batch(candidate):
        quiet(candidate, 'two_sided', True)
        quiet(candidate, 'tangent_space_normal', True)
        quiet(candidate, 'used_with_instanced_static_meshes', True)
        samples = {channel: sample(channel) for channel in textures}
        coordinates = node(unreal.MaterialExpressionTextureCoordinate)
        quiet(coordinates, 'coordinate_index', 1)
        clamp = node(unreal.MaterialExpressionClamp)
        link(coordinates, '', clamp, '')
        tile = node(unreal.MaterialExpressionVectorParameter)
        quiet(tile, 'parameter_name', 'DestinationInkTile')
        quiet(tile, 'default_value', unreal.LinearColor(0, 0, 1 / grid, 1 / grid))
        offset = node(unreal.MaterialExpressionComponentMask)
        for channel in 'rgba':
            quiet(offset, channel, channel in 'rg')
        link(tile, '', offset, '')
        scale = node(unreal.MaterialExpressionAppendVector)
        link(tile, 'B', scale, 'A')
        link(tile, 'A', scale, 'B')
        multiply, add = node(unreal.MaterialExpressionMultiply), node(unreal.MaterialExpressionAdd)
        link(clamp, '', multiply, 'A')
        link(scale, '', multiply, 'B')
        link(multiply, '', add, 'A')
        link(offset, '', add, 'B')
        link(add, '', samples['DestinationInk'], 'UVs')
        vertex = node(unreal.MaterialExpressionVertexColor)
        mask = node(unreal.MaterialExpressionMultiply)
        link(samples['DestinationInk'], 'R', mask, 'A')
        link(vertex, 'A', mask, 'B')
        opacity = node(unreal.MaterialExpressionScalarParameter)
        quiet(opacity, 'parameter_name', 'DestinationInkOpacity')
        quiet(opacity, 'default_value', .95)
        strength = node(unreal.MaterialExpressionMultiply)
        link(mask, '', strength, 'A')
        link(opacity, '', strength, 'B')
        pigment = node(unreal.MaterialExpressionVectorParameter)
        quiet(pigment, 'parameter_name', 'DestinationInkColor')
        quiet(pigment, 'default_value', unreal.LinearColor(.015, .012, .008, 1))
        blend = node(unreal.MaterialExpressionLinearInterpolate)
        link(samples['BaseColor'], 'RGB', blend, 'A')
        link(pigment, '', blend, 'B')
        link(strength, '', blend, 'Alpha')
        for expression, output, prop in ((blend, '', unreal.MaterialProperty.MP_BASE_COLOR),
                (samples['Normal'], 'RGB', unreal.MaterialProperty.MP_NORMAL),
                (samples['Roughness'], 'R', unreal.MaterialProperty.MP_ROUGHNESS),
                (samples['Metallic'], 'R', unreal.MaterialProperty.MP_METALLIC)):
            if not editing.connect_material_property(expression, output, prop):
                raise RuntimeError('Cannot connect ' + str(prop))
        specular = node(unreal.MaterialExpressionConstant)
        quiet(specular, 'r', .25)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        compose_exterior(candidate, dict(response=OAK))
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if problems:
        raise RuntimeError(str(problems))
    return save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT + '/M_RoadArrowSign'))


def mesh(finish, manifest):
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = data.generate_lightmap_u_vs = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    data.compute_weighted_normals = data.remove_degenerates = False
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / 'SM_RoadArrowSign_LOD0.fbx')
    task.destination_path, task.destination_name = ROOT, 'SM_RoadArrowSign'
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save, task.options, task.factory = False, options, unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    value = next((asset for asset in task.get_objects() if isinstance(asset, unreal.StaticMesh)), None)
    if not value:
        raise RuntimeError('Road-arrow mesh import failed')
    value.set_material(0, finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_lods(value)
    # Keep the authored normals and the ink UVs on channel 1. set_lods copies
    # LOD0's build settings to every reduced level, so set them here once.
    settings = editor.get_lod_build_settings(value, 0)
    settings.recompute_normals = settings.recompute_tangents = settings.generate_lightmap_u_vs = False
    settings.use_full_precision_u_vs = True
    editor.set_lod_build_settings(value, 0, settings)
    if editor.get_num_uv_channels(value, 0) != 2 or value.get_num_triangles(0) != manifest['triangles']:
        raise RuntimeError('Base attributes/count differ from source')
    # UE's reducer preserves atlas seams and the ink receiver. Geometry-only
    # Blender collapse produced visible UV smearing on the low distance levels.
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=ratio, screen_size=screen)
        for ratio, screen in zip(manifest['lod_ratios'], manifest['screen_sizes'])]
    if editor.set_lods(value, options) != 4:
        raise RuntimeError('Cannot generate road-arrow distance LODs')
    for level in range(4):
        target = manifest['triangles'] * manifest['lod_ratios'][level]
        if abs(value.get_num_triangles(level) - target) > max(4, target * .01):
            raise RuntimeError('Distance reduction missed its triangle budget')
        for section in range(value.get_num_sections(level)):
            editor.set_lod_material_slot(value, level, section, 0)
    editor.set_lod_screen_sizes(value, manifest['screen_sizes'])
    editor.remove_collisions(value)
    value.set_editor_property('has_navigation_data', False)
    value.set_editor_property('lod_for_collision', 3)
    return save(value)


def build():
    require_no_play_session('Importing road-arrow signs')
    if not unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem):
        raise RuntimeError('Run this importer in the full editor outside PIE')
    manifest, labels = payload()
    textures = {channel: texture(channel, filename) for channel, filename in (
        ('BaseColor', 'basecolor.png'), ('Normal', 'normal.png'), ('Roughness', 'roughness.png'),
        ('Metallic', 'metallic.png'), ('DestinationInk', 'destination-ink-atlas.png'))}
    finish = material(textures, labels['grid'])
    flag = 'Interchange.FeatureFlags.Import.FBX'
    prior = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        geometry = mesh(finish, manifest)
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(prior))
    assets = unreal.AssetToolsHelpers.get_asset_tools()
    for entry in labels['labels']:
        name = 'MI_Sign_' + str(entry['weenie_class_id'])
        instance = unreal.load_asset(ROOT + '/' + name) if unreal.EditorAssetLibrary.does_asset_exist(ROOT + '/' + name) else None
        instance = instance or assets.create_asset(name, ROOT, unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew())
        unreal.MaterialEditingLibrary.set_material_instance_parent(instance, finish)
        unreal.MaterialEditingLibrary.set_material_instance_vector_parameter_value(instance,
            'DestinationInkTile', unreal.LinearColor(*entry['tile_transform']))
        save(instance)
    print('ROAD_ARROW_SAVED', geometry.get_path_name(), manifest['triangles'], len(labels['labels']), 'label variants')


if __name__ == '__main__':
    build()
