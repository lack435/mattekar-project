"""Build permanent wall decorations from promoted source, with no live scene dependency."""
import math
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_texture_settings import compress
from holtburg_wall_decor_source import validate
from holtburg_wall_decor_placement import PLACEMENTS, PLACEMENT_ASSETS, ROOM_CENTER, ROOM_CENTERS, MOUNTS
from wall_decor_material import material
from import_holtburg_tavern_presentation import transform
import authored_roof_weather as weather
import material_weather_intent as intent

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor'
PREFAB_ORIGIN = (3255550, -3459600, 9400)
# Placed Setups wear the kit's wood, iron and twine outdoors too, so they compose the gated
# exterior stage, which stays dry under a roof (#4596).
EXTERIOR = {'wood': weather.OAK, 'iron': weather.IRON, 'twine': weather.OAK}


def relative(point):
    return tuple(a-b for a, b in zip(point, PREFAB_ORIGIN))


def save(asset):
    if not asset or not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Wall decoration asset save failed: ' + str(asset))
    return asset


def build_one(name):
    """Create or replace one design's meshes on the saved materials, leaving every other asset as
    saved: a kit revision that adds a design (torch_rock) imports it alone."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent decorations')
    source = validate()
    kit = runpy.run_path(str(source / 'kit.py'))
    kit['validate']()
    if name not in kit['SPECS'] or 'image' in kit['SPECS'][name]:
        raise ValueError('Not a material-only design in the promoted kit: ' + name)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for role, data in kit['build'](name).items():
        finish = unreal.load_asset(ROOT + '/M_' + role)
        if not finish:
            raise RuntimeError('Saved material missing; run the full import: M_' + role)
        save(mesh_of(editor, name, role, data, finish))
    print('WALL_DECOR_SAVED', name)


def mesh_of(editor, name, role, data, finish):
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']], finish, ROOT + '/SM_' + name + '_' + role, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Mesh import failed: ' + name + '/' + role)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    for fraction, screen in ((1., 1.), (.5, .15), (.2, .05)):
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = fraction
        setting.screen_size = screen
        settings.append(setting)
    options.reduction_settings = settings
    if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
        raise RuntimeError('LOD generation failed: ' + name + '/' + role)
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent decorations')
    source = validate()
    kit = runpy.run_path(str(source / 'kit.py'))
    kit['validate']()
    textures = {}
    for name, spec in kit['SPECS'].items():
        if 'image' not in spec:
            continue
        task = unreal.AssetImportTask()
        task.filename = str(source / 'artwork' / spec['image'])
        task.destination_path = ROOT
        task.destination_name = 'T_' + name
        task.automated = True
        task.replace_existing = True
        task.save = False
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT + '/T_' + name)
        compress(texture)
        textures[name] = save(texture)
    mats = {name: material(texture) for name, texture in textures.items()}
    mats.update({role: material(role=role) for role in ('wood', 'iron')})
    roles = {role for name in kit['SPECS'] for role in kit['build'](name)}
    mats.update({role: material(role=role, tint=tint) for role, tint in kit['COLORS'].items() if role in roles})
    for role, response in EXTERIOR.items():
        if role in mats:
            intent.exterior(mats[role], response)
    mats = {name: save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(
        candidate, ROOT + '/M_' + name)) for name, candidate in mats.items()}
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    meshes = {}
    for name in kit['SPECS']:
        for role, data in kit['build'](name).items():
            meshes[name, role] = save(mesh_of(editor, name, role, data, mats[name if role == 'artwork' else role]))
    groups, lights = {}, {}
    for name, (_, yaw) in PLACEMENTS.items():
        asset = PLACEMENT_ASSETS.get(name, name)
        center = relative(ROOM_CENTERS.get(name, ROOM_CENTER))
        position = relative(MOUNTS[name])
        for role in kit['build'](asset):
            piece = unreal.AcTavernPiece()
            piece.set_editor_property('mesh', meshes[asset, role])
            piece.set_editor_property('transforms', [transform(position, yaw)])
            piece.set_editor_property('camera_collision', False)
            piece.set_editor_property('cast_shadow', asset != 'torch')
            groups.setdefault(center, []).append(piece)
        if asset == 'torch':
            angle = math.radians(yaw)
            point = (position[0] - math.sin(angle)*28, position[1] + math.cos(angle)*28, position[2]+58)
            lights.setdefault(center, []).append(unreal.Vector(point[1], -point[0], point[2]))
    parts = []
    for center, pieces in groups.items():
        part = unreal.AcTavernPart()
        part.set_editor_property('center', unreal.Vector(*center))
        part.set_editor_property('pieces', pieces)
        part.set_editor_property('torch_locations', lights.get(center, []))
        parts.append(part)
    asset = unreal.load_asset(ROOT + '/DA_WallDecor')
    if not asset:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', unreal.AcTavernPresentation)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'DA_WallDecor', ROOT, unreal.AcTavernPresentation, factory)
    asset.set_editor_property('parts', parts)
    save(asset)
    print('WALL_DECOR_SAVED', len(meshes), 'meshes;', len(PLACEMENTS), 'placements; 3 torches;', len(parts), 'rooms')


if __name__ == '__main__':
    # `py import_holtburg_wall_decor.py` rebuilds the kit; with a design name, that design alone.
    if len(sys.argv) > 1:
        build_one(sys.argv[1])
    else:
        build()
