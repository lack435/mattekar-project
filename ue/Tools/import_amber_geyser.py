"""Bake the mineral cones and the mist and rising threads for each spring."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import authored_roof_weather as weather
import collision_lod
import material_weather_intent
import section_preserving_lods
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session
from surface_weather_graph import property_source
from tools.world_art import amber_geyser_catalog as geyser

sys.path.insert(0, str(geyser.SOURCE))
import acid_vent
import geyser_materials as kit

EDITOR = unreal.EditorAssetLibrary
VAPOR_FOLDER = '/Game/Mattekar/RuntimeContent/Effects/Geysers'


def save(asset):
    if not EDITOR.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + asset.get_path_name())


def material(folder, name, build):
    path = folder + '/' + name
    asset = (unreal.load_asset(path) if EDITOR.does_asset_exist(path) else
             unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                 name, folder, unreal.Material, unreal.MaterialFactoryNew()))
    with batch(asset) as graph:
        clear_expressions(asset)
        build(asset)
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    save(asset)
    return asset


def stone(asset, *, green_spring=False):
    acid_vent.finish(asset, green_spring=green_spring)
    properties = unreal.MaterialProperty
    specular = kit.expr(asset, unreal.MaterialExpressionConstant)
    quiet(specular, 'r', .5)
    kit.prop(specular, '', properties.MP_SPECULAR)
    dry = {prop: property_source(asset, prop) for prop in (
        properties.MP_BASE_COLOR, properties.MP_ROUGHNESS, properties.MP_NORMAL, properties.MP_SPECULAR)}
    weather.compose_exterior(asset, {'response': weather.STONE})
    # The pool is already liquid. Only the surrounding mineral face takes precipitation.
    liquid = kit.expr(asset, unreal.MaterialExpressionComponentMask)
    for channel in ('r', 'g', 'b', 'a'):
        quiet(liquid, channel, channel == 'g')
    kit.wire(kit.expr(asset, unreal.MaterialExpressionTextureCoordinate), '', liquid, '')
    for prop, original in dry.items():
        blend = kit.expr(asset, unreal.MaterialExpressionLinearInterpolate)
        kit.wire(property_source(asset, prop), '', blend, 'A')
        kit.wire(original, '', blend, 'B')
        kit.wire(liquid, '', blend, 'Alpha')
        kit.prop(blend, '', prop)


def vapor(asset, kind, high):
    kit.mineral_plume(kind, high, asset)
    material_weather_intent.exempt(asset, 'particle')


def cone(rock, path):
    mesh = acid_vent.mound(rock, path.split('.')[0])
    if not mesh or mesh.get_material(0) != rock:
        raise RuntimeError('Cannot bind mineral surface on ' + path)
    section_preserving_lods.build(mesh, [(1., 1.), (.34, .32), (.12, .091), (.043, .054)])
    mesh.get_editor_property('body_setup').set_editor_property(
        'collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    collision_lod.apply(mesh)
    save(mesh)
    print('AMBER_GEYSER_SAVED', mesh.get_path_name(),
          [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())])


def build_green():
    require_no_play_session('Importing the green mineral geyser')
    geyser.validated_digest()
    rock = material(geyser.ROOT, 'M_GreenGeyserRock', lambda asset: stone(asset, green_spring=True))
    cone(rock, geyser.GREEN_MESH)


def build_cones():
    require_no_play_session('Importing the amber mineral geyser')
    geyser.validated_digest()
    rock = material(geyser.ROOT, 'M_AmberGeyserRock', stone)
    cone(rock, geyser.MESH)
    build_green()


def build_vapor(kind):
    require_no_play_session('Importing mineral spring vapour')
    geyser.validated_digest()
    material(VAPOR_FOLDER, f'M_{kind}GeyserMist', lambda asset: vapor(asset, kind, False))
    material(VAPOR_FOLDER, f'M_{kind}GeyserPlume', lambda asset: vapor(asset, kind, True))


def build():
    build_cones()
    for kind in kit.MINERAL_COLOURS:
        build_vapor(kind)


if __name__ == '__main__':
    build()
