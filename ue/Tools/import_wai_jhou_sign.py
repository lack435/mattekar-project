"""Install the approved Wai Jhou mesh, its glTF finishes and section-preserving LODs."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import authored_roof_weather as weather
import collision_lod
import section_preserving_lods
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session
from tools.props.export import read_glb
from tools.world_art import wai_jhou_sign_catalog as sign
from tree_mesh_import import import_mesh

EDITOR = unreal.EditorAssetLibrary
EDIT = unreal.MaterialEditingLibrary
WHITE = '/Engine/EngineResources/WhiteSquareTexture'


def save(asset):
    if not EDITOR.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + asset.get_path_name())


def make_master():
    path = sign.ROOT + '/M_WaiJhouSign'
    material = (unreal.load_asset(path) if EDITOR.does_asset_exist(path) else
                unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                    'M_WaiJhouSign', sign.ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'two_sided', True)
        quiet(material, 'used_with_instanced_static_meshes', True)
        texture = EDIT.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D)
        texture.set_editor_property('texture', unreal.load_asset(WHITE))
        quiet(texture, 'parameter_name', 'SignPaint')
        color = EDIT.create_material_expression(material, unreal.MaterialExpressionVectorParameter)
        quiet(color, 'parameter_name', 'SignTint')
        quiet(color, 'default_value', unreal.LinearColor(1, 1, 1, 1))
        multiply = EDIT.create_material_expression(material, unreal.MaterialExpressionMultiply)
        if not (EDIT.connect_material_expressions(texture, 'RGB', multiply, 'A')
                and EDIT.connect_material_expressions(color, 'RGB', multiply, 'B')
                and EDIT.connect_material_property(multiply, '', unreal.MaterialProperty.MP_BASE_COLOR)):
            raise RuntimeError('Cannot connect sign paint')
        for name, prop in [('SignMetallic', unreal.MaterialProperty.MP_METALLIC),
                           ('SignRoughness', unreal.MaterialProperty.MP_ROUGHNESS)]:
            parameter = EDIT.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
            quiet(parameter, 'parameter_name', name)
            if not EDIT.connect_material_property(parameter, '', prop):
                raise RuntimeError('Cannot connect ' + name)
        weather.compose_exterior(material, {'response': weather.OAK, 'allow_snow': True})
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    save(material)
    return material


def bind_finishes(mesh, document, master):
    # Interchange uses the glTF material name as its slot and saves the embedded images alongside it.
    folder = f'{sign.ROOT}/{sign.ASSET}/Textures'
    textures = {texture.get_name(): texture for path in EDITOR.list_assets(folder)
                if isinstance(texture := unreal.load_asset(path), unreal.Texture2D)}
    library = unreal.AssetToolsHelpers.get_asset_tools()
    for entry in document['materials']:
        name = entry['name'].replace(' ', '_')
        index = mesh.get_material_index(name)
        if index < 0:
            raise ValueError('Missing sign slot ' + name)
        asset_name = 'MI_' + name
        path = sign.ROOT + '/' + asset_name
        instance = (unreal.load_asset(path) if EDITOR.does_asset_exist(path) else
                    library.create_asset(asset_name, sign.ROOT, unreal.MaterialInstanceConstant,
                                         unreal.MaterialInstanceConstantFactoryNew()))
        EDIT.set_material_instance_parent(instance, master)
        pbr = entry['pbrMetallicRoughness']
        paint = unreal.load_asset(WHITE)
        if 'baseColorTexture' in pbr:
            texture = document['textures'][pbr['baseColorTexture']['index']]
            paint = textures[document['images'][texture['source']]['name']]
            if paint.get_name() == 'face' or paint.get_editor_property('compression_settings') == unreal.TextureCompressionSettings.TC_EDITOR_ICON:
                paint.set_editor_property('srgb', True)
                paint.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
                paint.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
                paint.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
                paint.set_editor_property('never_stream', False)
            save(paint)
        EDIT.set_material_instance_texture_parameter_value(instance, 'SignPaint', paint)
        EDIT.set_material_instance_vector_parameter_value(instance, 'SignTint',
            unreal.LinearColor(*pbr.get('baseColorFactor', [1, 1, 1, 1])))
        response = weather.OAK
        if name == 'Weathered_granite':
            response = weather.STONE
        elif 'iron' in name or name in ('Aged_bronze_lip', 'Burnished_fasteners', 'Wai_Jhou_enamel'):
            response = weather.IRON
        for key, value in dict(response, SignMetallic=pbr.get('metallicFactor', 1),
                               SignRoughness=pbr.get('roughnessFactor', 1)).items():
            EDIT.set_material_instance_scalar_parameter_value(instance, key, value)
        save(instance)
        mesh.set_material(index, instance)


def build():
    require_no_play_session('Importing the Wai Jhou sign')
    sign.validated_digest()
    source = sign.SOURCE / (sign.ASSET + '.glb')
    document, _ = read_glb(source)
    mesh = import_mesh(sign.ROOT, sign.ASSET, source)
    bind_finishes(mesh, document, make_master())
    section_preserving_lods.build(mesh, [(1, 1), (.36, .48), (.12, .22), (.025, .09)], preserve_surfaces=True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.get_editor_property('body_setup').set_editor_property(
        'collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    collision_lod.apply(mesh)
    save(mesh)
    # Discard Interchange's intermediate glTF instances once the mesh uses the permanent finishes.
    folder = f'{sign.ROOT}/{sign.ASSET}/Materials'
    if EDITOR.does_directory_exist(folder) and not EDITOR.delete_directory(folder):
        raise RuntimeError('Cannot remove intermediate glTF materials')
    print('WAI_JHOU_SIGN_SAVED', mesh.get_path_name(),
          [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())])


if __name__ == '__main__':
    build()
