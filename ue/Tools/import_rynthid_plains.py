"""Import the Rynthid Infested Plains trial pieces from public SourceArt with PIE stopped (#9860).

Run it in the editor. Name pieces to import only those: build(['horn-a']); build([]) redoes the finishes alone.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import material_weather_intent
from material_graph_edit import pivot_position
import rigid_world_art as art
import section_preserving_lods
import tree_mesh_import

ROOT = '/Game/Mattekar/Rendition/WorldArt/RynthidPlains'
BASALT = '/Game/Mattekar/Rendition/WorldArt/VolcanicRims'
MINERAL = '/Game/Mattekar/Rendition/WorldArt/CobaltCrystals/Textures/T_CobaltMineralInterior'
SPURS = ('36', '37', '38', '39')
# Distant levels for the trial: share of the triangles, and the screen size below which each takes over.
LEVELS = ((1., 1.), (.38, .80), (.14, .40), (.05, .20), (.016, .09))
# Screen sizes for the four swaps on the wide platform pieces. Measured
# with lod_budget.surface_move on the saved levels (p95 under 2 px at 4K).
PLATFORM_SWITCHES = {
    'rynthid-rim-33': (1.33, .49, .23, .12),
    'rynthid-rim-34': (.84, .40, .20, .10),
    'rynthid-rim-35': (.89, .40, .20, .11),
    'rynthid-cone-3b': (.45, .23, .115, .069),
}


def levels_for(name):
    if name not in PLATFORM_SWITCHES:
        return LEVELS
    swaps = PLATFORM_SWITCHES[name]
    sizes = (max(1., swaps[0] + .02), *swaps)
    return tuple((fraction, size) for (fraction, _), size in zip(LEVELS, sizes, strict=True))


def source_folder():
    return art.trees.SOURCE.with_name('RynthidPlains')


def vein(source):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(source/'rynthid-vein.png'), destination_path=ROOT, destination_name='T_RynthidVein', automated=True,
                           replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'/T_RynthidVein')
    for key, value in dict(srgb=False, compression_settings=unreal.TextureCompressionSettings.TC_MASKS,
                           mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE, never_stream=False).items():
        texture.set_editor_property(key, value)
    unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
    return texture


def picture(node, texture):
    sample = node(unreal.MaterialExpressionTextureObject)
    art.quiet(sample, 'texture', texture)
    masks = texture.get_editor_property('compression_settings') == unreal.TextureCompressionSettings.TC_MASKS
    art.quiet(sample, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if masks
              else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    return sample


def scalar(node, name, value):
    result = node(unreal.MaterialExpressionScalarParameter)
    art.quiet(result, 'parameter_name', name)
    art.quiet(result, 'default_value', value)
    return result


def stone(source, name, horn, live, ashen=0.):
    split = unreal.load_asset(ROOT+'/T_RynthidVein')

    def finish(node, bindings):
        for key, tile in dict(Wall='T_BasaltWall', Top='T_BasaltTop', Flake='T_BasaltHorn', Mottle='T_BasaltMottle').items():
            bindings[key] = picture(node, unreal.load_asset(BASALT+'/'+tile))
        bindings['Vein'] = picture(node, split)
        bindings['ModelNormal'] = art.interpolated(unreal.load_asset(ROOT+'/'+name), node(unreal.MaterialExpressionPreSkinnedNormal))
        bindings['DepthCm'] = node(unreal.MaterialExpressionPixelDepth)
        for key, value in dict(Horn=horn, Live=live, Ashen=ashen).items():
            constant = node(unreal.MaterialExpressionConstant)
            art.quiet(constant, 'r', value)
            bindings[key] = constant
        bindings['GlowStrength'] = scalar(node, 'GlowStrength', 1.)
        # The red keeps its strength on screen by day and by night.
        bindings['Exposure'] = node(unreal.MaterialExpressionEyeAdaptationInverse)
        return ''

    return art.material(ROOT, source/'stone.hlsl', master=name, finish=finish, specular=True, glow=True)


def crystal(source, name, hang):

    def finish(node, bindings):
        result = unreal.load_asset(ROOT+'/'+name)
        editing = unreal.MaterialEditingLibrary
        view = node(unreal.MaterialExpressionCameraVectorWS)
        end = node(unreal.MaterialExpressionAdd)
        editing.connect_material_expressions(bindings['P'], '', end, 'A')
        editing.connect_material_expressions(view, '', end, 'B')
        bindings['View'] = view
        bindings['ViewEnd'] = art.mesh_position(result, end)
        bindings['ModelNormal'] = art.interpolated(result, node(unreal.MaterialExpressionPreSkinnedNormal))
        bindings['MineralMap'] = picture(node, unreal.load_asset(MINERAL))
        bindings['Hang'] = node(unreal.MaterialExpressionConstant)
        art.quiet(bindings['Hang'], 'r', hang)
        bindings['GlowStrength'] = scalar(node, 'GlowStrength', 1.)
        # The red keeps its strength on screen by day and by night.
        bindings['Exposure'] = node(unreal.MaterialExpressionEyeAdaptationInverse)
        if name == 'M_RynthidTuft':
            bindings['DepthCm'] = node(unreal.MaterialExpressionPixelDepth)
            return (source/'tuft.hlsl').read_text(encoding='ascii')
        return ''

    return art.material(ROOT, source/'crystal.hlsl', master=name, finish=finish, specular=True, glow=True)


def light(source):
    name = 'M_RynthidLight'
    path = ROOT+'/'+name
    editing = unreal.MaterialEditingLibrary
    result = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else \
        unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew())

    def node(cls):
        return editing.create_material_expression(result, cls)

    with art.batch(result):
        art.clear_expressions(result)
        for key, value in dict(blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
                               two_sided=True, used_with_instanced_static_meshes=True).items():
            art.quiet(result, key, value)
        fade = node(unreal.MaterialExpressionDepthFade)
        art.quiet(fade, 'opacity_default', 1.)
        art.quiet(fade, 'fade_distance_default', 35.)
        surface = art.surface_node(result, (source/'light.hlsl').read_text(encoding='ascii'), dict(
            UV=node(unreal.MaterialExpressionTextureCoordinate), Color=node(unreal.MaterialExpressionVertexColor),
            P=node(unreal.MaterialExpressionWorldPosition), Time=node(unreal.MaterialExpressionTime), View=node(unreal.MaterialExpressionCameraVectorWS), Contact=fade,
            MineralMap=picture(node, unreal.load_asset(MINERAL)), Vein=picture(node, unreal.load_asset(ROOT+'/T_RynthidVein')),
            GlowStrength=scalar(node, 'GlowStrength', 1.), Exposure=node(unreal.MaterialExpressionEyeAdaptationInverse)), [('Emission', 3), ('Opacity', 1)])
        editing.connect_material_property(surface['Emission'], '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        editing.connect_material_property(surface['Opacity'], '', unreal.MaterialProperty.MP_OPACITY)
        material_weather_intent.exempt(result, 'emissive')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def shell(source, name):
    """The clear surface over a separately cut heart."""
    path = ROOT+'/'+name
    editing = unreal.MaterialEditingLibrary
    result = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else \
        unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew())

    def node(cls):
        return editing.create_material_expression(result, cls)

    with art.batch(result):
        art.clear_expressions(result)
        for key, value in dict(blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, shading_model=unreal.MaterialShadingModel.MSM_DEFAULT_LIT,
                               translucency_lighting_mode=unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING,
                               tangent_space_normal=False, two_sided=False, used_with_instanced_static_meshes=True).items():
            art.quiet(result, key, value)
        position, view = node(unreal.MaterialExpressionWorldPosition), node(unreal.MaterialExpressionCameraVectorWS)
        end = node(unreal.MaterialExpressionAdd)
        editing.connect_material_expressions(position, '', end, 'A')
        editing.connect_material_expressions(view, '', end, 'B')
        pigment = node(unreal.MaterialExpressionVertexColor)
        bindings = dict(
            Color=pigment, P=position, View=view, NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
            Model=art.interpolated(result, art.mesh_position(result, position)), ViewEnd=art.mesh_position(result, end),
            ModelNormal=art.interpolated(result, node(unreal.MaterialExpressionPreSkinnedNormal)), MineralMap=picture(node, unreal.load_asset(MINERAL)),
            GlowStrength=scalar(node, 'GlowStrength', 1.), Exposure=node(unreal.MaterialExpressionEyeAdaptationInverse))
        bindings['Seed'] = (pigment, 'A')
        bindings['DepthCm'] = node(unreal.MaterialExpressionPixelDepth)
        surface = art.surface_node(result, (source/'gem.hlsl').read_text(encoding='ascii'), bindings,
            [('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Specular', 1), ('Emission', 3), ('Opacity', 1)])
        for key, prop in dict(Colour='BASE_COLOR', Normal='NORMAL', Roughness='ROUGHNESS', Specular='SPECULAR', Emission='EMISSIVE_COLOR', Opacity='OPACITY').items():
            editing.connect_material_property(surface[key], '', getattr(unreal.MaterialProperty, 'MP_'+prop))
        material_weather_intent.exempt(result, 'emissive')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def mineral(source, name, shader):
    def finish(node, bindings):
        bindings['ModelNormal'] = art.interpolated(unreal.load_asset(ROOT+'/'+name), node(unreal.MaterialExpressionPreSkinnedNormal))
        bindings['Exposure'] = node(unreal.MaterialExpressionEyeAdaptationInverse)
        bindings['View'] = node(unreal.MaterialExpressionCameraVectorWS)
        bindings['DepthCm'] = node(unreal.MaterialExpressionPixelDepth)
        if shader == 'lava.hlsl':
            # The light direction enables UE's sky functions in this material and
            # lets the glass attenuate the solar aureole near the direct highlight.
            bindings['SkyLightDir'] = node(unreal.MaterialExpressionSkyAtmosphereLightDirection)
            bindings['FromPivot'] = pivot_position(unreal.load_asset(ROOT+'/'+name), bindings['P'])
            for driver, collection in (('RainIntensity', 'AcWeather'), ('SnowfallRate', 'AcWeather'),
                                       ('NightBlend', 'AcWorld')):
                parameter = node(unreal.MaterialExpressionCollectionParameter)
                parameter.set_editor_property('collection', unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_'+collection))
                parameter.set_editor_property('parameter_name', driver)
                bindings[driver] = parameter
            bindings['Vein'] = picture(node, unreal.load_asset(ROOT+'/T_RynthidVein'))
            bindings['Tile'] = picture(node, unreal.load_asset(BASALT+'/T_BasaltWall'))
            bindings['Flake'] = picture(node, unreal.load_asset(BASALT+'/T_BasaltHorn'))
        else:
            bindings['MineralMap'] = picture(node, unreal.load_asset(MINERAL))
        return ''

    return art.material(ROOT, source/shader, master=name, finish=finish, specular=True, glow=True)


def ash(source):
    def finish(node, bindings):
        bindings['Tile'] = picture(node, unreal.load_asset(BASALT+'/T_BasaltTop'))
        bindings['Flake'] = picture(node, unreal.load_asset(BASALT+'/T_BasaltMottle'))
        return ''

    return art.material(ROOT, source/'ash.hlsl', master='M_RynthidAsh', finish=finish, cutout=True, specular=True)


def install(name, finish, source):
    mesh = tree_mesh_import.import_mesh(ROOT, name, source/(name+'.glb'))
    if isinstance(finish, dict):
        slots = mesh.get_editor_property('static_materials')
        labels = [str(slot.get_editor_property('imported_material_slot_name')) for slot in slots]
        print('RYNTHID_SLOTS', name, labels)
        for index, label in enumerate(labels):
            mesh.set_material(index, finish[label])
    else:
        mesh.set_material(0, finish)
    unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field', False)
    if mesh.get_num_triangles(0) > 1000:
        section_preserving_lods.build(mesh, levels_for(name))
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)
    print('RYNTHID_IMPORT', name, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


def spurs(finish):
    """The accepted basalt spurs keep their shape and take the trial's finish."""
    library = unreal.EditorAssetLibrary
    for kind in SPURS:
        old, new = 'basalt-spur-'+kind, 'rynthid-spur-'+kind
        path = f'{ROOT}/{new}/StaticMeshes/{new}'
        mesh = unreal.load_asset(path) if library.does_asset_exist(path) else \
            library.duplicate_asset(f'{BASALT}/{old}/StaticMeshes/{old}', path)
        mesh.set_material(0, finish)
        if not library.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save '+new)


GLASS = ('horn-a', 'horn-b', 'burst-26', 'burst-20', 'rim-33', 'ash-a', 'ash-b', 'ash-c')


def glass_study(pieces=GLASS):
    art.require_no_play_session('Importing the Rynthid glass study')
    source = source_folder()
    finishes = dict(Rock=unreal.load_asset(ROOT+'/M_RynthidStone'),
                    Lava=mineral(source, 'M_RynthidLava', 'lava.hlsl'),
                    Heart=mineral(source, 'M_RynthidHeart', 'heart.hlsl'),
                    Ash=ash(source),
                    Gem=shell(source, 'M_RynthidGem'))
    for kind in pieces:
        install('rynthid-'+kind, finishes, source)


def build(pieces=None):
    art.require_no_play_session('Importing the Rynthid plains')
    source = source_folder()
    vein(source)
    finishes = dict(stone=stone(source, 'M_RynthidStone', 0., 1.), horn=stone(source, 'M_RynthidHorn', 1., 1.),
                    spur=stone(source, 'M_RynthidSpur', 1., 0.), crust=stone(source, 'M_RynthidCrust', 0., 1., 1.), crystal=crystal(source, 'M_RynthidCrystal', 0.),
                    hang=crystal(source, 'M_RynthidCrystalHang', 1.), light=light(source))
    finishes['tuft-31'] = crystal(source, 'M_RynthidTuft', 1.)
    families = dict(horn='horn', rim='stone', cone='stone', crust='crust', ramp='light', floor='light', fan='hang', tuft='hang')
    spurs(finishes['spur'])
    glass_study([kind for kind in GLASS if pieces is None or kind in pieces])
    for path in sorted(source.glob('rynthid-*.glb')):
        kind = path.stem.removeprefix('rynthid-')
        if kind not in GLASS and (pieces is None or kind in pieces):
            family = 'crust' if kind == 'burst-crust' else families.get(kind.split('-')[0], 'crystal')
            install(path.stem, finishes.get(kind, finishes[family]), source)


if __name__ == '__main__':
    build()
