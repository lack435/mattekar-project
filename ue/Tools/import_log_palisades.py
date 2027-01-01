"""Install the log palisades: one surface for wood, bark, hide collars, iron and painted bands, and one for the gate's
carving. Runs in the editor."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
import material_weather_intent
import rigid_world_art
import winter_cap_graph
from material_graph_edit import batch, clear_expressions, mesh_position, quiet, require_no_play_session, surface_node

FOLDER = 'LogPalisades'
ROOT = '/Game/Mattekar/Rendition/WorldArt/'+FOLDER
SOURCE = rigid_world_art.trees.SOURCE.with_name(FOLDER)
# Shader input: texture, compression, sampler.
MAPS = dict(
    LogMap=('T_LogColor', 'TC_BC7', 'SAMPLERTYPE_COLOR'),
    GrainMap=('T_LogNormal', 'TC_NORMALMAP', 'SAMPLERTYPE_NORMAL'),
    BarkMap=('T_BarkColor', 'TC_BC7', 'SAMPLERTYPE_COLOR'),
    PlateMap=('T_BarkNormal', 'TC_NORMALMAP', 'SAMPLERTYPE_NORMAL'),
    MarksMap=('T_LogMarks', 'TC_MASKS', 'SAMPLERTYPE_MASKS'),
    CollarMap=('T_CollarHide', 'TC_DEFAULT', 'SAMPLERTYPE_COLOR'),
    CollarNormMap=('T_CollarNormal', 'TC_NORMALMAP', 'SAMPLERTYPE_NORMAL'),
    CordMap=('T_CordColor', 'TC_BC7', 'SAMPLERTYPE_COLOR'),
    CordNormMap=('T_CordNormal', 'TC_NORMALMAP', 'SAMPLERTYPE_NORMAL'),
    IronMap=('T_RivetIron', 'TC_DEFAULT', 'SAMPLERTYPE_COLOR'),
    WalkMap=('T_Walkway', 'TC_BC7', 'SAMPLERTYPE_COLOR'))
CARVING = dict(
    PaintMap=('T_GateColor', 'TC_DEFAULT', 'SAMPLERTYPE_COLOR'),
    ReliefMap=('T_GateNormal', 'TC_NORMALMAP', 'SAMPLERTYPE_NORMAL'),
    LogMap=MAPS['LogMap'], GrainMap=MAPS['GrainMap'])
# Mesh name's start: material, shader, its maps.
SURFACES = dict(palisade=('M_LogPalisades', 'logs.hlsl', MAPS), gate=('M_PalisadeGate', 'gate.hlsl', CARVING))


def import_map(name, compression, sampler):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE/(name+'.png')), destination_path=ROOT, automated=True,
                           replace_existing=True, save=False).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'/'+name)
    if not texture:
        raise RuntimeError('Cannot import '+name)
    texture.set_editor_property('compression_settings', getattr(unreal.TextureCompressionSettings, compression))
    texture.set_editor_property('srgb', sampler == 'SAMPLERTYPE_COLOR')
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)


def import_maps():
    for name, compression, sampler in {**MAPS, **CARVING}.values():
        import_map(name, compression, sampler)


def material(kind):
    name, shader, maps = SURFACES[kind]
    path = ROOT+'/'+name
    result = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else
              unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                  name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    editing = unreal.MaterialEditingLibrary

    def node(cls):
        return editing.create_material_expression(result, cls)

    with batch(result):
        clear_expressions(result)
        quiet(result, 'tangent_space_normal', False)
        quiet(result, 'used_with_instanced_static_meshes', True)
        quiet(result, 'dithered_lod_transition', True)
        finish, marks = node(unreal.MaterialExpressionVertexColor), node(unreal.MaterialExpressionTextureCoordinate)
        quiet(marks, 'coordinate_index', 1)
        both = node(unreal.MaterialExpressionAppendVector)
        for pin, output in (('A', ''), ('B', 'A')):
            if not editing.connect_material_expressions(finish, output, both, pin):
                raise RuntimeError('Cannot read the palisade finish')
        world_pos = node(unreal.MaterialExpressionWorldPosition)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate), Marks=marks, Finish=both,
                        P=world_pos, NormalWS=node(unreal.MaterialExpressionVertexNormalWS))
        if kind == 'palisade':
            bindings['Model'] = mesh_position(result, world_pos)
        for key, (texture, _, sampler) in maps.items():
            sample = node(unreal.MaterialExpressionTextureObject)
            quiet(sample, 'texture', unreal.load_asset(ROOT+'/'+texture))
            quiet(sample, 'sampler_type', getattr(unreal.MaterialSamplerType, sampler))
            bindings[key] = sample
        surface = surface_node(result, (SOURCE/shader).read_text(encoding='ascii'), bindings,
                               [('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Specular', 1), ('Occlusion', 1), ('Grip', 1)])
        for output, prop in (('Colour', 'MP_BASE_COLOR'), ('Normal', 'MP_NORMAL'), ('Roughness', 'MP_ROUGHNESS'),
                           ('Specular', 'MP_SPECULAR'), ('Occlusion', 'MP_AMBIENT_OCCLUSION')):
            if not editing.connect_material_property(surface[output], '', getattr(unreal.MaterialProperty, prop)):
                raise RuntimeError('Cannot connect palisade '+output)
        # The wall's own weather reaches the kit when the game adds it.
        weather.compose(result, weather.OAK, walls=True, allow_snow=True, owner_gate=weather.EXTERIOR_GATE)
        winter_cap_graph.compose_winter_cap(result, 'point', grip=surface['Grip'])
    material_weather_intent.require(result, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def build(palisades_only=False, leaves_only=False):
    require_no_play_session('Importing '+FOLDER)
    if leaves_only:
        finish = unreal.load_asset(ROOT+'/M_LogPalisades')
        if not finish:
            raise RuntimeError('Import the palisade finish first')
        install_leaves(finish)
        return
    if palisades_only:
        for key in ('CollarNormMap', 'CordMap', 'CordNormMap'):
            import_map(*MAPS[key])
    else:
        import_maps()
    kinds = ('palisade',) if palisades_only else SURFACES
    for kind in kinds:
        finish = material(kind)
        for mesh in sorted(SOURCE.glob(kind+'-????????.glb')):
            rigid_world_art.install(mesh.stem, finish, ROOT, SOURCE)
        if kind == 'palisade':
            install_leaves(finish)


def install_leaves(finish):
    for side in ('a', 'b'):
        rigid_world_art.install('palisade-leaf-'+side, finish, ROOT, SOURCE)


if __name__ == '__main__':
    build('--palisades-only' in sys.argv, '--leaves-only' in sys.argv)
