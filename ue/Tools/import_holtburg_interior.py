"""Save both approved rugs/wear and the north doorway pier, outside PIE."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_interior_source import validate
from holtburg_tavern_source import validate as tavern_source
from preview_holtburg_rug import rug_material, PLACEMENTS
from preview_holtburg_door_corner_pier import LOW, SIZE, OWNERS
from import_holtburg_tavern_presentation import transform
from import_holtburg_wall_decor import relative, save

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern/Interior'
TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern/'


def texture(file, name):
    task = unreal.AssetImportTask()
    task.filename = str(file)
    task.destination_path = ROOT
    task.destination_name = 'T_' + name
    task.automated = True
    task.replace_existing = True
    task.save = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result = unreal.load_asset(ROOT + '/T_' + name)
    result.set_editor_property('max_texture_size', 2048)
    result.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    result.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    return save(result)


def mesh(name, data, material):
    result = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']], material, ROOT + '/SM_' + name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not result:
        raise RuntimeError('Interior mesh failed: ' + name)
    if name.startswith('DoorPier_'):
        body = result.get_editor_property('body_setup')
        body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        body.set_editor_property('double_sided_geometry', True)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    levels = []
    for fraction, screen in ((1., 1.), (.35, .2), (.08, .06)):
        level = unreal.StaticMeshReductionSettings()
        level.percent_triangles = fraction
        level.screen_size = screen
        levels.append(level)
    options.reduction_settings = levels
    if unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem).set_lods(result, options) < 0:
        raise RuntimeError('Interior LOD generation failed: ' + name)
    return save(result)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing interior assets')
    source = validate()
    kit = runpy.run_path(str(source / 'kit.py'))
    kit['validate']()
    wear = texture(source / 'artwork/wear-door-dust-v1.png', 'DoorWear')
    groups = {}

    def place(asset, center, position, yaw=0, scale=(1, 1, 1), collision=False):
        piece = unreal.AcTavernPiece()
        piece.set_editor_property('mesh', asset)
        piece.set_editor_property('transforms', [transform(relative(position), yaw, scale)])
        piece.set_editor_property('camera_collision', collision)
        piece.set_editor_property('cast_shadow', collision)
        groups.setdefault(relative(center), []).append(piece)

    for slot, image in (('seating', 'rug-madder-v1.png'), ('hearth', 'rug-woad-medieval-v2.png')):
        mat = rug_material(texture(source / 'artwork' / image, slot), wear, slot)
        mat = save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(mat, ROOT + '/M_Rug_' + slot))
        layout = PLACEMENTS[slot]
        place(mesh('Rug_' + slot, kit['build'](), mat), layout['room'], layout['position'], layout['yaw'], layout['scale'])
    source = tavern_source()
    data = runpy.run_path(str(source / 'study/replacement_pier.py'))['build'](SIZE[0], SIZE[1], SIZE[2] - 73, seed=741)
    for role, geometry in data.items():
        mat = unreal.load_asset(TAVERN + ('M_Mortar' if role == 'mortar' else 'M_StoneRelief'))
        place(mesh('DoorPier_' + role, geometry, mat), OWNERS[0], (LOW[0], LOW[1], LOW[2] + 73), collision=True)
    base = runpy.run_path(str(source / 'study/plinth.py'))['build'](SIZE[0], SIZE[1], 73, 741)
    place(mesh('DoorPier_base', base, unreal.load_asset(TAVERN + 'M_Surface_7')), OWNERS[0], LOW, collision=True)
    parts = []
    for center, pieces in groups.items():
        part = unreal.AcTavernPart()
        part.set_editor_property('center', unreal.Vector(*center))
        part.set_editor_property('pieces', pieces)
        parts.append(part)
    asset = unreal.load_asset(ROOT + '/DA_Interior')
    if not asset:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', unreal.AcTavernPresentation)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset('DA_Interior', ROOT, unreal.AcTavernPresentation, factory)
    asset.set_editor_property('parts', parts)
    save(asset)
    print('INTERIOR_SAVED two rugs, three pier parts; shared wear texture; three LODs each')


if __name__ == '__main__':
    build()
