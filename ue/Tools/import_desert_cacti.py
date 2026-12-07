"""Import the cohesive cactus family from public payloads, outside PIE.

Ribs, curved arms and close spines are authored geometry. One rigid, opaque skin
material supplies fine surface variation and the shared rain response.
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.world_art.desert_cactus_catalog import SOURCE, ASSET_ROOT, SETUPS, mesh_path, validate_source
from material_graph_edit import clear_expressions
from manifest_io import write_json_atomic
import authored_roof_weather


def skin_textures():
    textures = []
    for name, asset in (('cactus-skin-fields', 'T_CactusSkinFields'),
                        ('cactus-cork-normal', 'T_CactusCorkNormal')):
        task = unreal.AssetImportTask()
        task.filename = str(SOURCE/(name+'.png'))
        task.destination_path, task.destination_name = ASSET_ROOT, asset
        task.automated = task.replace_existing = True
        task.save = False
        task.factory = unreal.TextureFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ASSET_ROOT+'/'+asset)
        if not isinstance(texture, unreal.Texture2D):
            raise RuntimeError('Missing baked cactus skin '+asset)
        for key, value in dict(srgb=False, never_stream=False,
                compression_settings=unreal.TextureCompressionSettings.TC_BC7,
                address_x=unreal.TextureAddress.TA_WRAP, address_y=unreal.TextureAddress.TA_WRAP,
                mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE).items():
            texture.set_editor_property(key, value)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
            raise RuntimeError('Cannot save cactus skin '+asset)
        textures.append(texture)
    return textures


def custom(material, code, inputs, output=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(material, unreal.MaterialExpressionCustom)
    node.set_editor_property('code', code)
    node.set_editor_property('output_type', output)
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    node.set_editor_property('inputs', pins)
    for name, source in inputs.items():
        expression, pin = source if isinstance(source, tuple) else (source, '')
        if not mel.connect_material_expressions(expression, pin, node, name):
            raise RuntimeError('Cannot connect cactus surface '+name)
    return node


def material():
    mel, prop = unreal.MaterialEditingLibrary, unreal.MaterialProperty
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    name = 'M_DesertCactus'
    result = unreal.load_asset(ASSET_ROOT+'/'+name)
    if not result:
        result = tools.create_asset(name, ASSET_ROOT, unreal.Material, unreal.MaterialFactoryNew())
    clear_expressions(result)
    result.set_editor_property('used_with_instanced_static_meshes', True)
    result.set_editor_property('dithered_lod_transition', True)
    color = mel.create_material_expression(result, unreal.MaterialExpressionVertexColor)
    uv = mel.create_material_expression(result, unreal.MaterialExpressionTextureCoordinate)
    coordinates = custom(result, 'return float2(UV.x,UV.y*.25);', {'UV': uv},
                         unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    samples = []
    for texture in skin_textures():
        sample = mel.create_material_expression(result, unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture', texture)
        sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        if not mel.connect_material_expressions(coordinates, '', sample, 'UVs'):
            raise RuntimeError('Cannot bind cactus skin coordinates')
        samples.append(sample)
    detail, cork_normal = samples
    fields = {'Color': color, 'Role': (color, 'A'), 'detail': (detail, 'RGB')}
    masks = 'float skin=1-smoothstep(.72,.92,Role); float cork=saturate(Role*2)*skin; '
    base = custom(result, masks+
        'float3 callus=lerp(float3(.155,.108,.050),float3(.225,.174,.097),detail.x); '
        'float3 aged=lerp(Color.rgb,callus,detail.y*.48*skin); '
        'return aged*(1+(detail.x-.5)*.24*skin);', fields)
    roughness = custom(result, masks+
        'return saturate(lerp(.62,.76,Role)+skin*((detail.x-.5)*.13+detail.y*.13)+cork*.05);', fields,
                       unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    specular = custom(result, 'return lerp(0.30,0.17,Role);', {'Role': (color, 'A')},
                      unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    # Baked gradients keep the same shallow skin/cork relief without per-pixel noise.
    normal = custom(result, masks+
        'float2 skinNormal=float2(detail.b,NormalY)*2-1; '
        'float2 corkNormal=CorkNormal.rg*2-1; '
        'return normalize(float3((skinNormal+cork*corkNormal)*skin,1));',
        dict(fields, NormalY=(detail, 'A'), CorkNormal=(cork_normal, 'RGB')))
    for node, channel in ((base, prop.MP_BASE_COLOR), (roughness, prop.MP_ROUGHNESS),
                          (specular, prop.MP_SPECULAR), (normal, prop.MP_NORMAL)):
        if not mel.connect_material_property(node, '', channel):
            raise RuntimeError('Cannot bind cactus material channel')
    authored_roof_weather.compose(result, response=dict(SurfaceResponseStrength=.95,
        SurfaceVerticalResponse=.30, SurfaceExteriorWallResponse=.25, SurfacePorosity=.25,
        SurfaceWetDarkeningTarget=.84, SurfaceWetRoughnessTarget=.47,
        SurfaceWetSpecularTarget=.38), walls=True)
    mel.recompile_material(result)
    if not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError('Cannot save cactus material')
    return result


def import_one(asset, destination, params):
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    source = manager.create_source_data(str(SOURCE/(asset+'.glb')))
    if not manager.import_asset(destination, source, params):
        raise RuntimeError('Cannot import '+asset)
    manager.wait_until_all_tasks_done(False)
    result = unreal.load_asset(destination+'/'+asset+'/StaticMeshes/'+asset)
    if not isinstance(result, unreal.StaticMesh):
        raise RuntimeError('Missing imported cactus '+asset)
    return result


def import_family(finish, records):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assets_pipe = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_pipe = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None, assets_pipe)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs', False)
    common = pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs', True)
    common.set_editor_property('use_high_precision_tangent_basis', False)
    params = unreal.ImportAssetParameters()
    params.is_automated, params.replace_existing = True, True
    params.override_pipelines = [unreal.SoftObjectPath(assets_pipe), unreal.SoftObjectPath(gltf_pipe)]
    temporary = '/Game/__CactusLODImport'
    report = {}
    for size in SETUPS:
        asset = 'desert-cactus-'+size
        mesh = import_one(asset, ASSET_ROOT, params)
        nanite = mesh.get_editor_property('nanite_settings')
        # The property-change path clears Interchange's fast build before authored LODs are appended.
        nanite.set_editor_property('enabled', True)
        mesh.set_editor_property('nanite_settings', nanite)
        nanite.set_editor_property('enabled', False)
        mesh.set_editor_property('nanite_settings', nanite)
        for slot in range(len(mesh.get_editor_property('static_materials'))):
            mesh.set_material(slot, finish)
        editor.remove_collisions(mesh)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
        if editor.set_lods_with_notification(mesh, options, False) != 1:
            raise RuntimeError('Cannot initialize cactus LODs')
        for level in (1, 2, 3):
            lod = import_one(asset+'-lod'+str(level), temporary, params)
            lod.set_material(0, finish)
            if editor.set_lod_from_static_mesh(mesh, level, lod, 0, True) != level:
                raise RuntimeError('Cannot append authored cactus LOD')
        if not editor.set_lod_screen_sizes(mesh, records[size]['lod']['screen_sizes']):
            raise RuntimeError('Cannot set cactus screen sizes')
        actual = [mesh.get_num_triangles(level) for level in range(4)]
        expected = [json.loads((SOURCE/(asset+('-lod'+str(level) if level else '')+'.provenance.json')).read_bytes())['geometry']['triangles'] for level in range(4)]
        if actual != expected:
            raise RuntimeError('Cactus topology changed during import: '+str((actual, expected)))
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save cactus mesh')
        for folder in ('Materials', 'Textures'):
            path = ASSET_ROOT+'/'+asset+'/'+folder
            if unreal.EditorAssetLibrary.does_directory_exist(path):
                unreal.EditorAssetLibrary.delete_directory(path)
        report[size] = actual
    if not unreal.EditorAssetLibrary.delete_directory(temporary):
        raise RuntimeError('Cannot remove cactus LOD scratch assets')
    return report


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the cactus family')
    records = validate_source()
    finish = material()
    if globals().get('CACTUS_MATERIAL_ONLY', False):
        report = {size: [unreal.load_asset(mesh_path(size)).get_num_triangles(level)
                         for level in range(4)] for size in SETUPS}
    else:
        report = import_family(finish, records)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('Cactus shader errors: '+str(errors))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'CactusImportReport.json', report,
                      indent=2, encoding='ascii', trailing_newline=True)
    print('CACTUS_IMPORT PASS', json.dumps(report))


if __name__ == '__main__':
    build()
