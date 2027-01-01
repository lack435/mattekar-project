"""Import the lavender prism variants, outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_budget
import measured_lod_switches
import section_preserving_lods
import precision_field
from material_graph_edit import batch, clear_expressions, mesh_position, quiet, require_no_play_session, surface_node
import surface_weather_graph as weather
from terrain_splat_season import WORLD_MPC
from tree_mesh_import import import_mesh

ROOT = '/Game/Mattekar/Rendition/WorldArt/LavenderPrisms'
SOURCE = Path(unreal.Paths.project_dir())/'SourceArt'/ROOT.removeprefix('/Game/')
RUNTIME = '/Game/Mattekar/RuntimeContent/'
FORMS = ('lavender-prisms', 'lavender-prisms-v1', 'lavender-prisms-v2')


def texture(name, color=False):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/(name+'.png'))
    task.destination_path = ROOT
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = unreal.load_asset(ROOT+'/'+name)
    result.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    result.set_editor_property('srgb', color)
    if color:
        result.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    assert unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False)
    return result


def master(name, shader, plate, **images):
    library, editing = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    path = ROOT+'/'+name
    material = (unreal.load_asset(path) if library.does_asset_exist(path) else
                unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    with batch(material) as graph:
        clear_expressions(material)
        for name, value in dict(blend_mode=unreal.BlendMode.BLEND_OPAQUE, shading_model=unreal.MaterialShadingModel.MSM_SUBSURFACE,
                                tangent_space_normal=False, used_with_instanced_static_meshes=True,
                                dithered_lod_transition=True).items():
            quiet(material, name, value)

        def node(kind):
            return editing.create_material_expression(material, kind)

        def link(first, second, pin):
            assert editing.connect_material_expressions(first, '', second, pin)

        def scalar(name, value):
            result = node(unreal.MaterialExpressionScalarParameter)
            quiet(result, 'parameter_name', name)
            quiet(result, 'default_value', value)
            return result

        world = node(unreal.MaterialExpressionWorldPosition)
        view = node(unreal.MaterialExpressionCameraVectorWS)
        end = node(unreal.MaterialExpressionAdd)
        link(world, end, 'A')
        link(view, end, 'B')
        model = node(unreal.MaterialExpressionPreSkinnedNormal)
        normal = node(unreal.MaterialExpressionVertexInterpolator)
        link(model, normal, '')
        sheet = node(unreal.MaterialExpressionTextureObjectParameter)
        quiet(sheet, 'parameter_name', 'Plate')
        sheet.set_editor_property('texture', plate)
        quiet(sheet, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        maps = {}
        for key, image in images.items():
            tex = node(unreal.MaterialExpressionTextureObjectParameter)
            quiet(tex, 'parameter_name', key)
            tex.set_editor_property('texture', image)
            quiet(tex, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
            maps[key] = tex
        # Where the crystal stands, free of the floating origin, so neighbours can differ and stay put.
        pivot = node(unreal.MaterialExpressionTransformPosition)
        quiet(pivot, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(pivot, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(node(unreal.MaterialExpressionConstant3Vector), pivot, '')
        place = node(unreal.MaterialExpressionAdd)
        link(pivot, place, 'A')
        link(precision_field.add_world_origin_cm(lambda kind, x, y: node(kind), WORLD_MPC, 0, 0), place, 'B')
        surface = surface_node(material, (SOURCE/shader).read_text(encoding='ascii'),
                               dict(Position=mesh_position(material, world), ViewEnd=mesh_position(material, end),
                                    Color=node(unreal.MaterialExpressionVertexColor), ModelNormal=normal,
                                    Plate=sheet, Seed=scalar('PrismSeed', 0),
                                    Relief=scalar('PrismRelief', .10), Origin=place, **maps),
                               [('BaseColor', 3), ('Roughness', 1), ('Specular', 1), ('Transmit', 3), ('Solid', 1),
                                ('Occlusion', 1), ('ModelSpaceNormal', 3)])
        turn = node(unreal.MaterialExpressionTransform)
        quiet(turn, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        quiet(turn, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        link(surface['ModelSpaceNormal'], turn, '')
        prop = unreal.MaterialProperty
        for source, target in ((surface['BaseColor'], prop.MP_BASE_COLOR), (surface['Roughness'], prop.MP_ROUGHNESS),
                               (surface['Specular'], prop.MP_SPECULAR), (surface['Transmit'], prop.MP_SUBSURFACE_COLOR),
                               (surface['Solid'], prop.MP_OPACITY), (surface['Occlusion'], prop.MP_AMBIENT_OCCLUSION)):
            assert editing.connect_material_property(source, '', target)
        weather.compose_wet_only(material, surface['BaseColor'], '', RUNTIME+'MF_AcSurfaceWeather', RUNTIME+'MPC_AcWorld',
                                 RUNTIME+'T_AcCoverageDefault', dry_roughness_source=surface['Roughness'],
                                 dry_specular_source=surface['Specular'], world_normal_source=turn)
        # The weather response ends on a neutral normal; the sculpted one goes back on top.
        assert editing.connect_material_property(turn, '', prop.MP_NORMAL)
    if graph.errors:
        raise RuntimeError('Prism shader: '+str(graph.errors))
    assert library.save_loaded_asset(material, only_if_is_dirty=False)
    return material


def instance(name, parent, seed):
    library, editing = unreal.EditorAssetLibrary, unreal.MaterialEditingLibrary
    path = ROOT+'/'+name
    result = (unreal.load_asset(path) if library.does_asset_exist(path) else
              unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, unreal.MaterialInstanceConstant,
                                                                     unreal.MaterialInstanceConstantFactoryNew()))
    editing.set_material_instance_parent(result, parent)
    editing.clear_all_material_instance_parameters(result)
    editing.set_material_instance_scalar_parameter_value(result, 'PrismSeed', seed)
    editing.update_material_instance(result)
    assert library.save_loaded_asset(result, only_if_is_dirty=False)
    return result


def model(asset, material):
    record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
    glb = SOURCE/(asset+'.glb')
    for path, expected in ((glb, record['export']['sha256']),
                           (SOURCE/(asset+'.mesh.json'), record['promotion']['sha256'])):
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError('Prism source mismatch '+path.name)
    for name, expected in record['surface']['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != expected:
            raise ValueError('Prism surface mismatch '+name)
    mesh = import_mesh(ROOT, asset, glb, full_fallback=True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    slots = mesh.get_editor_property('static_materials')
    names = [str(slot.get_editor_property('material_slot_name')) for slot in slots]
    unreal.log(f'PRISM_IMPORT {asset} {names} {mesh.get_num_triangles(0)}')
    if names != ['M_LavenderPrism'] or not material:
        raise RuntimeError(f'{asset}: unexpected prism materials {names}')
    mesh.set_material(0, material)
    if mesh.get_num_triangles(0) != record['geometry']['triangles']:
        raise RuntimeError(f'{asset}: unexpected LOD0 geometry')
    section_preserving_lods.build(mesh, [(1.,1.),(.48,.34),(.21,.15),(.072,.065)],
                                  weighted=True, preserve_surfaces=True)
    sizes = measured_lod_switches.fit(mesh)
    # Reduced levels have render buffers only, without source mesh descriptions.
    if len(sizes) < 2 or any(mesh.get_num_tex_coords(level) != 2 for level in range(len(sizes))):
        raise RuntimeError(f'{asset}: missing levels or prism coordinates')
    distances = [lod_budget.distance_for_size(mesh.get_bounds().sphere_radius, size)/100
                 for size in sizes[1:]]
    counts = [mesh.get_num_triangles(level) for level in range(len(sizes))]
    unreal.log(f'PRISM_LEVELS {asset} {counts} {sizes} {distances}')
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    unreal.log(f'PRISM_SAVED {mesh.get_path_name()} {mesh.get_num_triangles(0)}')


def build():
    require_no_play_session('Lavender prism import')
    plate = texture('T_PrismPlate')
    parent = master('M_LavenderPrism', 'twin.hlsl', plate, VeilMap=texture('T_VeilQuartz', True))
    for index, form in enumerate(FORMS):
        material = parent if index == 0 else instance(f'MI_LavenderPrism_V{index}', parent, index)
        model(form, material)


if __name__ == '__main__':
    build()
