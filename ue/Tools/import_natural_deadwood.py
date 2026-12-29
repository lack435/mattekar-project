"""Rebuild the natural deadwood from public SourceArt with PIE stopped."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import material_weather_intent
import authored_roof_weather as weather
import temperate_conifer_authored_lods
import tree_mesh_import
from material_graph_edit import (batch, clear_expressions, interpolated, mesh_position, quiet,
                                 require_no_play_session, surface_node)
from tools.world_art import temperate_tree_catalog as trees

SOURCE = trees.SOURCE.with_name('NaturalDeadwood')
ROOT = '/Game/Mattekar/Rendition/WorldArt/NaturalDeadwood'
STORM = {'deadwood-arch': 'HollowStump', 'deadwood-high-root': 'HighRoot'}


def import_field(name, filename):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE/filename), destination_path=ROOT,
                           destination_name=name, automated=True, replace_existing=True,
                           save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    if not task.get_editor_property('imported_object_paths'):
        raise RuntimeError('Cannot import '+name)
    texture = unreal.load_asset(ROOT+'/'+name)
    # Finish the factory's initial build before replacing compression. Otherwise
    # the new material can sample the white fallback for the rest of this session.
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    texture.set_editor_properties(dict(srgb=False, compression_no_alpha=False,
                                       compression_settings=unreal.TextureCompressionSettings.TC_BC7,
                                       mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE,
                                       never_stream=False))
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)
    return texture


def material(horizontal=False, storm=None, detail=None, windfall=False):
    name = 'M_LengthwiseDeadwood' if horizontal else 'M_NaturalDeadwood'
    fields = {}
    if storm:
        name = 'M_Deadwood'+STORM[storm]
        record = json.loads((SOURCE/(storm+'.provenance.json')).read_bytes())
        fields.update(detail)
        for field in ('Paint','Relief'):
            fields[field] = import_field('T_Deadwood'+STORM[storm]+'_'+field,
                                         record['surface'][field.lower()])
    if windfall:
        name = 'M_DeadwoodWindfall'
        fields.update(detail)
        for field, key in [('Paint','paint'),('Relief','relief'),('Wood','wood'),
                           ('WoodRelief','checks_relief')]:
            fields[field] = import_field('T_DeadwoodWindfall_'+field,'windfall-'+key+'.png')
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
        quiet(result, 'tangent_space_normal', False)
        quiet(result, 'used_with_instanced_static_meshes', True)
        quiet(result, 'dithered_lod_transition', True)
        position = node(unreal.MaterialExpressionWorldPosition)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate), P=position,
                        NormalWS=node(unreal.MaterialExpressionVertexNormalWS))
        if storm or windfall:
            bindings['EyePosition'] = node(unreal.MaterialExpressionCameraPositionWS)
            bindings['Wall'] = node(unreal.MaterialExpressionVertexColor)
            if windfall:
                bindings['Weathering'] = (bindings['Wall'], 'A')
            if storm:
                bindings['Root'] = node(unreal.MaterialExpressionConstant)
                quiet(bindings['Root'], 'r', float(storm == 'deadwood-high-root'))
            for field, texture in fields.items():
                obj = node(unreal.MaterialExpressionTextureObject)
                quiet(obj, 'texture', texture)
                quiet(obj, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
                bindings[field] = obj
        else:
            bindings['Color'] = node(unreal.MaterialExpressionVertexColor)
            bindings['Model'] = interpolated(result, mesh_position(result, position))
        if horizontal or windfall:
            # Resolve the half turn between bridge sections in the shader.
            along = node(unreal.MaterialExpressionConstant3Vector)
            quiet(along, 'constant', unreal.LinearColor(0., 1., 0., 1.))
            axis = node(unreal.MaterialExpressionTransform)
            quiet(axis, 'transform_source_type',
                  unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
            quiet(axis, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            if not editing.connect_material_expressions(along, '', axis, ''):
                raise RuntimeError('Cannot transform the longitudinal axis')
            bindings['Axis'] = interpolated(result, axis)
        source = SOURCE/('lengthwise.hlsl' if horizontal else 'deadwood.hlsl')
        if storm:
            source = SOURCE/'storm.hlsl'
        if windfall:
            source = SOURCE/'windfall.hlsl'
        shader = source.read_text(encoding='ascii')
        surface = surface_node(result, shader, bindings,
                               (('Colour', 3), ('Normal', 3), ('Roughness', 1)))
        for name, prop in (('Colour', unreal.MaterialProperty.MP_BASE_COLOR),
                           ('Normal', unreal.MaterialProperty.MP_NORMAL),
                           ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS)):
            if not editing.connect_material_property(surface[name], '', prop):
                raise RuntimeError('Cannot connect deadwood surface '+name)
        specular = node(unreal.MaterialExpressionConstant)
        quiet(specular, 'r', .24)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        # Stumps and logs are rigid. Only the exterior weather layer can deposit snow.
        weather.compose(result, weather.OAK, walls=True, allow_snow=True)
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
    mesh.set_editor_property('lod_for_collision', mesh.get_num_lods()-1)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    screens = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())['lod']['screen_sizes']
    names = [asset] + [asset+'-lod'+str(i) for i in range(1, len(screens))]
    expected = [json.loads((SOURCE/(n+'.provenance.json')).read_bytes())['geometry']['triangles'] for n in names]
    counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if counts != expected or any(mesh.get_num_sections(i) != 1 for i in range(len(names))):
        raise RuntimeError(f'{asset} changed topology or sections: {counts}')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+asset)
    print('DEADWOOD_IMPORT', asset, counts)


def build(storm_only=False):
    require_no_play_session('Importing natural deadwood')
    trees.build_specs()
    detail = {key: import_field('T_Deadwood'+key, 'storm-'+key.lower()+'.png')
              for key in ('Fibre','Checks')}
    if not storm_only:
        finishes = {'windfall.hlsl': material(windfall=True, detail=detail),
                    'lengthwise.hlsl': material(horizontal=True),
                    'deadwood.hlsl': material()}
    for asset in trees.NATURAL_DEADWOOD.values():
        if asset in STORM:
            install(asset, material(storm=asset, detail=detail))
        elif not storm_only:
            record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
            install(asset, finishes[record['surface']['shader']])


if __name__ == '__main__':
    build(storm_only='--storm' in sys.argv)
