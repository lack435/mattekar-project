"""Build the saved riverstone chamber and passage from public authored pieces."""
from pathlib import Path
import hashlib
import json
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_tomb_room import ROOT, SOURCE, require
from import_cottage_props import save
from import_drudge_citadel import create, levels
from material_graph_edit import require_no_play_session
from material_weather_intent import exempt, exemption
import dungeon_lod
import tomb_damp_finishes

PASSAGE = ROOT + 'Passage/'
INPUT = SOURCE / 'Passage'
# The lit passage masters (art-lab carries their programs; the editable graphs are these assets).
# The passage is underground, so each declares itself dry. The oil flames are unlit.
FINISH_MASTERS = ('CompactPaving', 'DripCaustic', 'NativeRoomJoint', 'SmallEarth', 'FittedHallEarth', 'SunPuddle', 'TombLampFiredClay')


def finish(name):
    if not name:
        return None
    if name == 'Hidden':
        return require('/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/M_NativeHidden')
    if name == 'StoryStone':
        return require(ROOT + 'M_Stone')
    backing = {'RoomBacking': '5000_10000_0_90_1_0', 'RoomCornice': '5000_10000_0_90_1_1',
               'NearBacking': '6000_10000_0_270_2_0', 'FarBacking': '6000_11000_0_90_2_0'}
    if name in backing:
        return require(ROOT + 'Finishes/MI_Surface_' + backing[name])
    prefix = 'M_' if name in ('SmallEarth', 'FittedHallEarth', 'TombLampFiredClay', 'TombLampOilFlames') else 'MI_'
    return require(PASSAGE + 'Finishes/' + prefix + name)


def declare_weather():
    for name in FINISH_MASTERS:
        material = require(PASSAGE + 'Finishes/M_' + name)
        if exemption(material) != 'Exempt:interior':
            save(exempt(material, 'interior'))


def meshes(only=None):
    require_no_play_session('Build riverstone passage meshes')
    declare_weather()
    if only is None:
        tomb_damp_finishes.save_instances()
    data = json.loads((INPUT / 'passage.json').read_text(encoding='ascii'))
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    for name, material in data['materials'].items():
        if only and name not in only:
            continue
        filename = name + '.mesh.bin'
        if hashlib.sha256((INPUT / 'Meshes' / filename).read_bytes()).hexdigest() != data['meshes'][filename]:
            raise ValueError('Passage source mismatch: ' + name)
        source, = levels(name, INPUT / 'Meshes')
        path = PASSAGE + 'Meshes/SM_' + name
        if u.EditorAssetLibrary.does_asset_exist(path):
            require(path)
        mesh = create(source, finish(material), path)
        settings = editor.get_lod_build_settings(mesh, 0)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.recompute_normals = False
        settings.recompute_tangents = False
        editor.set_lod_build_settings(mesh, 0, settings)
        mesh.set_editor_property('generate_mesh_distance_field', False)
        options = u.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [u.StaticMeshReductionSettings(percent_triangles=f, screen_size=s)
                                      for f, s in [(1, 1), (.32, .25), (.08, .10), (.02, .035)]]
        if editor.set_lods(mesh, options) != 4:
            raise ValueError('Passage mesh reduction failed: ' + name)
        dungeon_lod.apply(mesh)
        save(mesh)
        u.log('RIVERSTONE_SAVED ' + name)


def forged_braces():
    """Update the shared earth graph's forged-iron branch, retaining its other finishes."""
    require_no_play_session('Save forged brace material')
    source = (INPUT/'forged-braces.hlsl').read_bytes()
    data = json.loads((INPUT/'passage.json').read_text(encoding='ascii'))
    if hashlib.sha256(source).hexdigest() != data['shaders']['forged-braces.hlsl']:
        raise ValueError('Forged brace source mismatch')
    material = finish('SmallEarth')
    edit = u.MaterialEditingLibrary
    expressions = edit.get_material_expressions(material)
    node, = [e for e in expressions if isinstance(e, u.MaterialExpressionCustom)]
    code = node.get_editor_property('code')
    start, end = code.index('} else if(iron) {'), code.index('} else if(bed) {')
    texture = require('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_forged_chest_hammer')
    plate, = [e for e in expressions if isinstance(e, u.MaterialExpressionTextureObject)
              and e.get_editor_property('texture') and e.get_editor_property('texture').get_name()
              in ('T_ceiling_short_grain', texture.get_name())]
    material.modify()
    plate.set_editor_property('texture', texture)
    node.set_editor_property('code', code[:start] + source.decode('ascii') + code[end:])
    edit.recompile_material(material)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    save(material)


def save_kit():
    require_no_play_session('Save riverstone passage recipes')
    data = json.loads((INPUT / 'passage.json').read_text(encoding='ascii'))
    path = PASSAGE + 'DA_RiverstonePassage'
    if u.EditorAssetLibrary.does_asset_exist(path):
        kit = require(path)
    else:
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class', u.AcTombRoomKit)
        kit = u.AssetToolsHelpers.get_asset_tools().create_asset(
            'DA_RiverstonePassage', PASSAGE.rstrip('/'), u.AcTombRoomKit, factory)
    kit.set_editor_property('hidden', finish('Hidden'))
    recipes = {}
    for role, row in data['rows'].items():
        fit = u.AcTombPassageRecipe()
        fit.set_editor_property('finishes', [finish(name) for name in row['finishes']])
        pieces = []
        for source in row['pieces']:
            piece = u.AcTombPiece()
            mesh = require(PASSAGE + 'Meshes/SM_' + source['mesh'])
            piece.set_editor_property('mesh', mesh)
            piece.set_editor_property('finish', finish(source.get('finish', data['materials'][source['mesh']])))
            piece.set_editor_property('room_frame', source['art_frame'])
            if 'offset' in source:
                x, y, z, yaw = source['offset']
                piece.set_editor_property('cell_offset', u.Transform(u.Vector(x, y, z), u.Rotator(yaw=yaw)))
            piece.set_editor_property('dust_sites', [u.Vector(*p) for p in data.get('dust_sites', {}).get(source['mesh'], [])])
            pieces.append(piece)
        fit.set_editor_property('pieces', pieces)
        inverse = u.Rotator(yaw=-row['yaw']).quaternion()
        fit.set_editor_property('art_frame', u.Transform(inverse.rotate_vector(u.Vector(*row['origin'])), inverse.rotator()))
        lamps = row.get('lamps', [row['lamp']] if row['lamp'] else [])
        fit.set_editor_property('oil_lamps', [u.Transform(u.Vector(x, y, z), u.Rotator(yaw=yaw))
                                             for x, y, z, yaw in lamps])
        recipes[role] = fit
    kit.set_editor_property('passages', recipes)
    kit.set_editor_property('oil_lamp', require(PASSAGE + 'Meshes/SM_OilLamp'))
    kit.set_editor_property('oil_wicks', require(PASSAGE + 'Meshes/SM_Wicks'))
    kit.set_editor_property('dust', require('/Game/Mattekar/Weather/NS_AcContactDust'))
    kit.set_editor_property('dust_haze', require('/Game/Mattekar/RuntimeContent/Effects/Haze/M_AcRemasteredHaze'))
    kit.set_editor_property('haze_sphere', require('/Engine/BasicShapes/Sphere'))
    kit.set_editor_property('weather', require('/Game/Mattekar/RuntimeContent/MPC_AcWeather'))
    import tomb_fitted_interiors
    tomb_fitted_interiors.apply(kit,('passages',))
    save(kit)
    import tomb_wall_borders
    tomb_wall_borders.build(kit_names=('Passage/DA_RiverstonePassage',))
