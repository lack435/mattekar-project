"""Rebuild the flowering mounds from public SourceArt with PIE stopped."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import material_weather_intent
import seasonal_vegetation_material as seasons
import temperate_conifer_authored_lods
import tree_mesh_import
from material_graph_edit import batch, clear_expressions, mesh_position, model_normal, pivot_position, quiet, require_no_play_session, surface_node
from tools.world_art import temperate_tree_catalog as trees

SOURCE = trees.SOURCE.with_name('TemperateCorner')
ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'


def material(name='M_FloweringMounds'):
    path = ROOT+'/'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        result = unreal.load_asset(path)
    else:
        result = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    editing = unreal.MaterialEditingLibrary

    def node(cls):
        return editing.create_material_expression(result, cls)

    with batch(result):
        clear_expressions(result)
        quiet(result, 'two_sided', True)
        quiet(result, 'tangent_space_normal', False)
        quiet(result, 'used_with_instanced_static_meshes', True)
        quiet(result, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(result, 'dithered_lod_transition', True)
        pigment = node(unreal.MaterialExpressionVertexColor)
        def weight(name):
            channel = node(unreal.MaterialExpressionCollectionParameter)
            channel.set_editor_property('collection', unreal.load_asset(seasons.WORLD_MPC))
            channel.set_editor_property('parameter_name', name)
            return channel

        def resting_position():
            rest = node(unreal.MaterialExpressionWorldPosition)
            quiet(rest, 'world_position_shader_offset',
                  unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
            return rest

        # Same slot as the spring tree palette, reserved for these shrubs in BindAutumnCrown.
        climate = node(unreal.MaterialExpressionScalarParameter)
        quiet(climate, 'parameter_name', 'MoundPalette')
        quiet(climate, 'use_custom_primitive_data', True)
        quiet(climate, 'primitive_data_index', seasons.SPRING_PALETTE_INDEX)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate), Pigment=pigment,
                        Spring=weight('SeasonSpring'), Autumn=weight('SeasonAutumn'), Admission=climate,
                        P=node(unreal.MaterialExpressionWorldPosition),
                        NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                        Camera=node(unreal.MaterialExpressionCameraVectorWS))
        stable = resting_position()
        if name == 'M_FloweringMounds':
            import darkmoss_motion
            darkmoss_motion.compose(result, bindings, stable, SOURCE)
        shader = (SOURCE/'flowering_mounds.hlsl').read_text(encoding='ascii')
        if name == 'M_EarlyWildflowers':
            shader += '\n' + (SOURCE/'early_wildflowers.hlsl').read_text(encoding='ascii')
        elif name == 'M_DungeonPlants':
            # Static placements receive an exposure-weighted winter affinity.
            # Cell statics leave the slot zero, so floor ornaments stay vivid.
            cover = node(unreal.MaterialExpressionScalarParameter)
            quiet(cover, 'parameter_name', 'WinterAffinity')
            quiet(cover, 'use_custom_primitive_data', True)
            quiet(cover, 'primitive_data_index', seasons.STATIC_AFFINITY_INDEX)
            bindings.update(SiteCover=cover, Winter=weight('SeasonWinter'))
            # This flower lies on the ground. Hide the whole bloom in settled
            # cover, even beyond the wind radius where WPO is disabled.
            burial = seasons.custom_node(
                result, 'Static flower burial',
                'return 1.0 - step(.22, SiteCover * Winter);',
                [('SiteCover', cover, ''), ('Winter', bindings['Winter'], '')],
                unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2780, 1700)
            quiet(result, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
            if not editing.connect_material_property(burial, '', unreal.MaterialProperty.MP_OPACITY_MASK):
                raise RuntimeError('Cannot connect static flower burial')
            # Grain fixed to the plant, whatever the rebased origin or the breeze (#9416).
            bindings['ModelP'] = mesh_position(result, resting_position())
            shader += '\n' + (SOURCE/'dungeon_plants.hlsl').read_text(encoding='ascii')
        elif name == 'M_Copperthorn':
            bindings['Season'], bindings['Cover'] = seasons.season_inputs(result, 2600, 1400)
            # Settled snow keeps to the same leaves, whatever the rebased origin (#9416).
            bindings['Rest'] = pivot_position(result, resting_position())
            shader += '\n' + (SOURCE/'copperthorn.hlsl').read_text(encoding='ascii')
        surface = surface_node(result, shader, bindings,
                               (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Subsurface', 3)))
        if name == 'M_DungeonPlants':
            model_normal(result)
        for output, prop in (('Colour', unreal.MaterialProperty.MP_BASE_COLOR),
                           ('Normal', unreal.MaterialProperty.MP_NORMAL),
                           ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS),
                           ('Subsurface', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)):
            if not editing.connect_material_property(surface[output], '', prop):
                raise RuntimeError('Cannot connect mound surface '+output)
        specular = node(unreal.MaterialExpressionConstant)
        quiet(specular, 'r', .24)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        if name != 'M_FloweringMounds':
            motion = node(unreal.MaterialExpressionMaterialFunctionCall)
            motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
            for pin, value in dict(Archetype=.25, CalmBreeze=0, Rooted=1, RootHeightCm=1,
                                   MaximumOffsetCm=8, SpringHz=.6, MotionStrength=.38,
                                   RawPush=1, ContactResponse=1).items():
                scalar = node(unreal.MaterialExpressionConstant)
                quiet(scalar, 'r', value)
                if not editing.connect_material_expressions(scalar, '', motion, pin):
                    raise RuntimeError('Cannot connect motion '+pin)
            xy = node(unreal.MaterialExpressionTextureCoordinate)
            quiet(xy, 'coordinate_index', 1)
            triple = unreal.CustomMaterialOutputType.CMOT_FLOAT3
            local = seasons.custom_node(result, 'Bloom pivot in centimetres', 'return float3(XY.xy*100,0);',
                                        [('XY', xy, '')], triple, -850, 700)
            pivot = seasons.instance_position(result, local, True, -600, 700)
            sway = seasons.custom_node(result, 'Rooted mound motion',
                                      'return Push * Flex * saturate(length(Position - Pivot) * .08);',
                                      [('Push', motion, 'WorldPositionOffset'), ('Flex', pigment, 'A'),
                                       ('Pivot', pivot, ''), ('Position', stable, '')], triple, -300, 700)
            if not editing.connect_material_property(sway, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
                raise RuntimeError('Cannot connect leaf motion')
        if name == 'M_EarlyWildflowers':
            import winter_ground_flowers
            winter_ground_flowers.apply(result, authored=True)
        elif name != 'M_DungeonPlants':
            seasons.apply(result, 'flowering-mounds')
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(result, True):
            raise RuntimeError('Cannot compose exterior weather')
    material_weather_intent.require(result, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def install(asset, finish):
    mesh = tree_mesh_import.import_mesh(ROOT, asset, SOURCE/(asset+'.glb'))
    # Preserve Interchange's slot identity so a reimport maps LOD0 to the same slot.
    mesh.set_material(0, finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.set_lod_material_slot(mesh, 0, 0, 0)
    mesh.set_editor_property('static_materials', mesh.get_editor_property('static_materials')[:1])
    temperate_conifer_authored_lods.install(mesh)
    editor.remove_collisions(mesh)
    if asset == 'copperthorn':
        # Camera and weather queries only. Gameplay uses the Setup's 85 cm x 5 m cylinder.
        import import_cloud_scenery
        import_cloud_scenery.collision(mesh, {'collision': {'capsule_radius_cm': 85, 'capsule_height_cm': 500}})
    mesh.set_editor_property('lod_for_collision', mesh.get_num_lods()-1)
    is_flowering_mound = asset in trees.FLOWERING_MOUNDS.values()
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        ext = (unreal.Vector(45, 45, 90 if name.startswith('negative') else 45)
               if is_flowering_mound else unreal.Vector(8, 8, 8))
        mesh.set_editor_property(name, ext)
    if is_flowering_mound:
        for level in range(mesh.get_num_lods()):
            if editor.get_num_uv_channels(mesh, level) != 4:
                raise RuntimeError(f'Lost leaf pivots on {asset} LOD {level}')
    screens = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())['lod']['screen_sizes']
    names = [asset] + [asset+'-lod'+str(i) for i in range(1, len(screens))]
    expected = [json.loads((SOURCE/(n+'.provenance.json')).read_bytes())['geometry']['triangles'] for n in names]
    counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if counts != expected or any(mesh.get_num_sections(i) != 1 for i in range(len(names))):
        raise RuntimeError(f'{asset} changed topology or sections: {counts}')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+asset)
    print('MOUND_IMPORT', asset, counts)


def build_dungeon_plants():
    require_no_play_session('Importing dungeon plants')
    trees.build_specs()
    finish = material('M_DungeonPlants')
    for asset in trees.DUNGEON_PLANTS.values():
        install(asset, finish)


def build_early_flowers():
    require_no_play_session('Importing early flowers')
    trees.build_specs()
    shrub = material('M_Copperthorn')
    flowers = material('M_EarlyWildflowers')
    for asset in trees.EARLY_FLOWERS.values():
        install(asset, shrub if asset == 'copperthorn' else flowers)


def build():
    require_no_play_session('Importing flowering mounds')
    trees.build_specs()
    finish = material()
    for asset in trees.FLOWERING_MOUNDS.values():
        install(asset, finish)


if __name__ == '__main__':
    build()
