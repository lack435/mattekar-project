"""Import the public stone help marker and its R02 paper layer outside PIE. MIT."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from authored_roof_weather import STONE, compose_exterior
from material_graph_edit import batch, quiet, require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/HelpMarker'
ROOT = '/Game/Mattekar/Rendition/WorldArt/HelpMarker'


def payload():
    manifest = json.loads((SOURCE / 'manifest.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.help-marker.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid help-marker payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Help-marker payload mismatch: ' + name)
    return manifest


def save(asset):
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + asset.get_path_name())
    return asset


# Channel -> payload file. The stone maps are the accepted Meshy download's own bytes. The R02 paper
# keeps its own maps on the mesh's second UV layer (baked into the stone's UV0 the outlined mark
# blurs): colour, relief, and one mask texture with ink (R), outline (G) and paper (B).
TEXTURES = (('BaseColor', 'basecolor.jpg'), ('Normal', 'normal.png'), ('Orm', 'orm.jpg'),
    ('PaperColor', 'paper-color.png'), ('PaperNormal', 'paper-normal.png'), ('PaperMasks', 'paper-masks.png'))
PAPER = ('PaperColor', 'PaperNormal', 'PaperMasks')


def texture(channel, filename):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / filename)
    task.destination_path, task.destination_name = ROOT, 'T_'+channel
    task.automated = task.replace_existing = True
    task.save, task.factory = False, unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    value = unreal.load_asset(ROOT+'/'+task.destination_name)
    if not value:
        raise RuntimeError('Cannot import help-marker texture ' + channel)
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    value.srgb = channel in ('BaseColor', 'PaperColor')
    normal = channel in ('Normal', 'PaperNormal')
    value.compression_settings = (unreal.TextureCompressionSettings.TC_NORMALMAP if normal
        else unreal.TextureCompressionSettings.TC_DEFAULT if value.srgb
        else unreal.TextureCompressionSettings.TC_MASKS)
    # Meshy's glTF normal and the paper relief are both OpenGL (+Y) maps.
    value.flip_green_channel = normal
    if channel in PAPER:
        value.address_x = value.address_y = unreal.TextureAddress.TA_CLAMP
    value.never_stream, value.max_texture_size = False, 2048
    value.set_editor_property('max_texture_size', 2048,
        notify_mode=unreal.PropertyAccessChangeNotifyMode.ALWAYS)
    return save(value)


def material(textures):
    candidate = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary

    def node(kind):
        return editing.create_material_expression(candidate, kind)

    def link(source, output, target, pin):
        if not editing.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Cannot connect help-marker material ' + pin)

    def lerp(first, first_pin, second, second_pin, alpha):
        result = node(unreal.MaterialExpressionLinearInterpolate)
        link(first, first_pin, result, 'A')
        link(second, second_pin, result, 'B')
        link(alpha, '', result, 'Alpha')
        return result

    def constant(value):
        result = node(unreal.MaterialExpressionConstant)
        quiet(result, 'r', value)
        return result

    with batch(candidate):
        quiet(candidate, 'used_with_instanced_static_meshes', True)
        samples = {}
        for name, image in textures.items():
            sample = node(unreal.MaterialExpressionTextureSampleParameter2D)
            quiet(sample, 'parameter_name', name)
            sample.set_editor_property('texture', image)
            samples[name] = sample
        paper_uv = node(unreal.MaterialExpressionTextureCoordinate)
        quiet(paper_uv, 'coordinate_index', 1)
        for name in PAPER:
            link(paper_uv, '', samples[name], 'UVs')
            # One shared clamp sampler keeps the paper inside the exterior weather's sampler budget.
            quiet(samples[name], 'sampler_source', unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
        # Vertex alpha is the front-paper receiver: the stone, rear and pedestal take no paper or ink.
        vertex = node(unreal.MaterialExpressionVertexColor)

        def received(channel):
            result = node(unreal.MaterialExpressionMultiply)
            link(samples['PaperMasks'], channel, result, 'A')
            link(vertex, 'A', result, 'B')
            return result

        paper = received('B')
        base = lerp(samples['BaseColor'], 'RGB', samples['PaperColor'], 'RGB', paper)
        normal = lerp(samples['Normal'], 'RGB', samples['PaperNormal'], 'RGB', paper)
        roughness = lerp(samples['Orm'], 'G', constant(.94), '', paper)
        metallic = lerp(samples['Orm'], 'B', constant(0), '', paper)
        outline = node(unreal.MaterialExpressionVectorParameter)
        quiet(outline, 'parameter_name', 'OutlineColor')
        quiet(outline, 'default_value', unreal.LinearColor(.62, .53, .37, 1))
        base = lerp(base, '', outline, '', received('G'))
        pigment = node(unreal.MaterialExpressionConstant3Vector)
        quiet(pigment, 'constant', unreal.LinearColor(.012, .009, .006, 1))
        base = lerp(base, '', pigment, '', received('R'))
        for expression, prop in ((base, unreal.MaterialProperty.MP_BASE_COLOR),
                (normal, unreal.MaterialProperty.MP_NORMAL),
                (roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                (metallic, unreal.MaterialProperty.MP_METALLIC)):
            if not editing.connect_material_property(expression, '', prop):
                raise RuntimeError('Cannot connect help-marker material ' + str(prop))
        editing.connect_material_property(constant(.20), '', unreal.MaterialProperty.MP_SPECULAR)
        compose_exterior(candidate, dict(response=STONE))
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if problems:
        raise RuntimeError(str(problems))
    return save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT+'/M_HelpMarker'))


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
    task.filename = str(SOURCE/'help-marker.fbx')
    task.destination_path, task.destination_name = ROOT, 'SM_HelpMarker'
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save, task.options, task.factory = False, options, unreal.FbxFactory()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    prior = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag+' 0')
    try:
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag+' '+str(prior))
    value = next((asset for asset in task.get_objects() if isinstance(asset, unreal.StaticMesh)), None)
    if not value:
        raise RuntimeError('Help-marker source import failed')
    value.set_material(0, finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_lods(value)
    # Reimports retain LOD0's previous reduction. Restore the imported source
    # before checking its count and generating the shipping levels again.
    editor.set_lod_reduction_settings(value, 0, unreal.MeshReductionSettings(percent_triangles=1.0))
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    if value.get_num_triangles(0) != manifest['source_triangles']:
        raise RuntimeError('Help-marker source import differs from the accepted geometry')
    settings = editor.get_lod_build_settings(value, 0)
    settings.recompute_normals = settings.recompute_tangents = settings.generate_lightmap_u_vs = False
    settings.use_full_precision_u_vs = True
    editor.set_lod_build_settings(value, 0, settings)
    reduction = unreal.StaticMeshReductionOptions()
    reduction.auto_compute_lod_screen_size = False
    reduction.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=ratio, screen_size=screen)
        for ratio, screen in zip(manifest['lod_ratios'], manifest['screen_sizes'])]
    if editor.set_lods(value, reduction) != 4:
        raise RuntimeError('Cannot build the four help-marker LODs')
    editor.set_lod_screen_sizes(value, manifest['screen_sizes'])
    editor.remove_collisions(value)
    value.set_editor_property('has_navigation_data', False)
    value.set_editor_property('lod_for_collision', unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(value))
    save(value)
    return value


def build():
    require_no_play_session('Importing permanent help markers')
    manifest = payload()
    finish = material({name: texture(name, filename) for name, filename in TEXTURES})
    geometry = mesh(finish, manifest)
    print('HELP_MARKER_SAVED', geometry.get_path_name(), [geometry.get_num_triangles(i) for i in range(4)])


if __name__ == '__main__':
    build()
