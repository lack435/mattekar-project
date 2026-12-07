"""Promote the accepted cottage through saved, native streamed presentation assets.

Run outside PIE. Inputs are exclusively the public promoted cottage/tavern payloads.
Preserve the accepted LOD0 appearance and generate reduced meshes for distance.
`py <this file> sign` in a running editor rebuilds only the oak shop sign's meshes.
"""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_grocer_source import validate
from holtburg_tavern_source import validate as validate_tavern
from holtburg_town_source import validate as validate_town
from holtburg_town_geometry import build as town_geometry
from holtburg_grocer_geometry import build as dressing_geometry
from holtburg_grocer_gable_geometry import build as gable_geometry
from preview_holtburg_tavern_patch import material
from holtburg_texture_settings import configure as configure_texture
import authored_roof_weather as weather
import collision_lod

ROOT = '/Game/Mattekar/Rendition/Holtburg/Grocer/'
TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern/'
TOWN = '/Game/Mattekar/Rendition/Holtburg/Town/'
# The shop sign paintings come from import_shop_signs.py; the grocer's is the paint default.
GROCER_PAINTING = '/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/T_05000EF2'
# Nobody paints the back of a sign: every face's reverse is the notice board's plain oak boards.
PLAIN_BACK = '/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard/T_WoodBack'


def require(path):
    asset = unreal.load_asset(path)
    if not asset:
        raise RuntimeError('Missing saved dependency: ' + path)
    return asset


def save(asset):
    if not asset or not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot save grocer asset: ' + str(asset))
    return asset


def texture(path, name, color=True, clamp=False):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(path), destination_path=ROOT.rstrip('/'),
                           destination_name=name, automated=True, replace_existing=True,
                           save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = require(ROOT + name)
    configure_texture(tex, color)
    mode = unreal.TextureAddress.TA_CLAMP if clamp else unreal.TextureAddress.TA_WRAP
    tex.set_editor_property('address_x', mode)
    tex.set_editor_property('address_y', mode)
    return save(tex)


def promote(mat, name):
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError('Grocer material failed: ' + str(errors))
    return save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(mat, ROOT + name))


def readable_sides_uv(mat):
    """The paint panel's front and back faces share one U per x, so one side would read mirrored:
    flip U on the side whose mesh-local normal points along +Y so both sides read the right way."""
    mel = unreal.MaterialEditingLibrary

    def node(kind, **properties):
        expression = mel.create_material_expression(mat, kind)
        for key, value in properties.items():
            expression.set_editor_property(key, value)
        return expression

    uv = node(unreal.MaterialExpressionTextureCoordinate)
    u = node(unreal.MaterialExpressionComponentMask, r=True, g=False, b=False, a=False)
    v = node(unreal.MaterialExpressionComponentMask, r=False, g=True, b=False, a=False)
    flipped = node(unreal.MaterialExpressionOneMinus)
    normal = node(unreal.MaterialExpressionVertexNormalWS)
    local = node(unreal.MaterialExpressionTransform,
                 transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                 transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    side = node(unreal.MaterialExpressionComponentMask, r=False, g=True, b=False, a=False)
    sharpen = node(unreal.MaterialExpressionMultiply, const_b=1000.0)
    alpha = node(unreal.MaterialExpressionSaturate)
    pick = node(unreal.MaterialExpressionLinearInterpolate)
    result = node(unreal.MaterialExpressionAppendVector)
    for source, output, target, pin in ((uv, '', u, ''), (uv, '', v, ''), (u, '', flipped, ''),
                                        (normal, '', local, ''), (local, '', side, ''),
                                        (side, '', sharpen, 'A'), (sharpen, '', alpha, ''),
                                        (u, '', pick, 'A'), (flipped, '', pick, 'B'), (alpha, '', pick, 'Alpha'),
                                        (pick, '', result, 'A'), (v, '', result, 'B')):
        if not mel.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Cannot wire the sign paint UVs')
    return result


def front_or_back(mat, front, back):
    """front's colour on the paint panel's front face (mesh-local +Y), back's on its reverse."""
    mel = unreal.MaterialEditingLibrary

    def node(kind, **properties):
        expression = mel.create_material_expression(mat, kind)
        for key, value in properties.items():
            expression.set_editor_property(key, value)
        return expression

    normal = node(unreal.MaterialExpressionVertexNormalWS)
    local = node(unreal.MaterialExpressionTransform,
                 transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                 transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    side = node(unreal.MaterialExpressionComponentMask, r=False, g=True, b=False, a=False)
    sharpen = node(unreal.MaterialExpressionMultiply, const_b=1000.0)
    alpha = node(unreal.MaterialExpressionSaturate)
    blend = node(unreal.MaterialExpressionLinearInterpolate)
    for source, output, target, pin in ((normal, '', local, ''), (local, '', side, ''),
                                        (side, '', sharpen, 'A'), (sharpen, '', alpha, ''),
                                        (alpha, '', blend, 'Alpha'), (back, 'RGB', blend, 'A'),
                                        (front, 'RGB', blend, 'B')):
        if not mel.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Cannot wire the sign front and back')
    return blend


def sign_materials(tex, roles=('paint', 'iron')):
    """The sign's paint and iron bind to its mirrored rig's weather (#2770); its wood is the
    tavern fascia. The paint panel's front (mesh-local +Y) shows the Painting parameter, which every
    shop sign binds to its own painting (AcHoltburgGrocerSign.cpp); tex, the grocer's, is the
    default. Its back shows BackPainting, plain oak boards."""
    mel = unreal.MaterialEditingLibrary
    result = {'wood': require(TAVERN + 'M_EaveFascia')}
    for role in roles:
        mat = unreal.new_object(unreal.Material)
        mat.set_editor_property('used_with_instanced_static_meshes', True)
        if role == 'paint':
            uv = readable_sides_uv(mat)
            samples = []
            for name, image in (('Painting', tex), ('BackPainting', require(PLAIN_BACK))):
                sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D)
                sample.set_editor_property('parameter_name', name)
                sample.set_editor_property('texture', image)
                sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                mel.connect_material_expressions(uv, '', sample, 'UVs')
                samples.append(sample)
            node = front_or_back(mat, samples[0], samples[1])
            mel.connect_material_property(node, '', unreal.MaterialProperty.MP_BASE_COLOR)
        else:
            node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
            node.set_editor_property('constant', unreal.LinearColor(.027, .024, .019, 1))
            mel.connect_material_property(node, '', unreal.MaterialProperty.MP_BASE_COLOR)
        for value, prop in ((.88 if role == 'paint' else .72, unreal.MaterialProperty.MP_ROUGHNESS),
                            (0 if role == 'paint' else .65, unreal.MaterialProperty.MP_METALLIC),
                            (.2, unreal.MaterialProperty.MP_SPECULAR)):
            scalar = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
            scalar.set_editor_property('r', value)
            mel.connect_material_property(scalar, '', prop)
        weather.compose_exterior(mat, {'response': weather.OAK if role == 'paint' else weather.IRON})
        mel.recompile_material(mat)
        result[role] = promote(mat, 'M_Sign_' + role)
    return result


def stone_material(stone_maps, source):
    # The cottage surround's stone slots bind to its shell's weather (#2770).
    return promote(material({'stone': stone_maps}, source / 'stone.hlsl', 0,
                            exterior_weather={'response': weather.STONE}), 'M_Stone')


def build_materials():
    """Rebuild the surround stone and the sign finishes from the saved maps (#2770)."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding grocer materials')
    stone_material({channel: require(TAVERN + 'T_Foundation_' + channel)
                    for channel in ('base', 'normal', 'orm')}, validate())
    sign_materials(require(GROCER_PAINTING))


def mesh(data, mat, path, sign=False):
    points, triangles = data['vertices'], data['triangles']
    if sign:
        points = [(-x, -8-y, z) for x, y, z in points]
        triangles = [triangles[i+j] for i in range(0, len(triangles), 3) for j in (0, 2, 1)]
    result = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in points], triangles,
        [unreal.LinearColor(*p) for p in data['colors']],
        [unreal.Vector2D(*p) for p in data['uvs']], mat, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not result:
        raise RuntimeError('Mesh build failed: ' + path)
    if path.startswith(ROOT + 'SM_Thatch_'):
        configure_thatch_lods(result)
    return save(result)


# The flat paint panel keeps one level; the frame and nails reduce once the sign is a speck.
SIGN_LODS = {'paint': ((1.0, 1.0),), 'wood': ((1.0, 1.0), (.65, .08)), 'iron': ((1.0, 1.0), (.65, .08))}


def sign_meshes(materials, source):
    """Save the oak shop sign every remastered shop face shows (docs/remastered-signs.md).
    sign.py is its only geometry source and this importer its only writer."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for role, data in runpy.run_path(str(source / 'sign.py'))['build']().items():
        path = ROOT + 'SM_Sign_' + role
        # Fully load an existing package first: a load during save must not restore the old mesh.
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            require(path)
        asset = mesh(data, materials[role], path, sign=True)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction, screen in SIGN_LODS[role]:
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(asset, options) < 0 or asset.get_num_lods() != len(settings):
            raise RuntimeError('Cannot build sign LODs: ' + path)
        collision_lod.apply(asset)
        save(asset)
        print('SIGN_SAVED_MESH', path, [asset.get_num_triangles(i) for i in range(asset.get_num_lods())])


def build_sign():
    """Rebuild only the oak shop sign's meshes, on its saved finishes."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the shop sign')
    sign_meshes({'wood': require(TAVERN + 'M_EaveFascia'), 'paint': require(ROOT + 'M_Sign_paint'),
                 'iron': require(ROOT + 'M_Sign_iron')}, validate())


def configure_thatch_lods(asset):
    """Retain authored LOD0; reduce the six roof parts only as they recede."""
    original = asset.get_num_triangles(0)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    for fraction, screen in ((1.0, 1.0), (.5, .35), (.2, .16), (.07, .07)):
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = fraction
        setting.screen_size = screen
        settings.append(setting)
    options.reduction_settings = settings
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if editor.set_lods(asset, options) < 0 or asset.get_num_lods() != 4:
        raise RuntimeError('Cannot generate thatch LODs: ' + asset.get_path_name())
    if asset.get_num_triangles(0) != original:
        raise RuntimeError('Thatch LOD0 changed: ' + asset.get_path_name())


def remove_unused_thatch_orm(mat):
    """Remove the old graph input as well when updating an existing material."""
    mel = unreal.MaterialEditingLibrary
    for expression in mel.get_material_expressions(mat):
        if isinstance(expression, unreal.MaterialExpressionCustom):
            inputs = expression.get_editor_property('inputs')
            expression.set_editor_property('inputs', [i for i in inputs
                if str(i.get_editor_property('input_name')) != 'ThatchOrm'])
        elif isinstance(expression, unreal.MaterialExpressionTextureObject):
            texture = expression.get_editor_property('texture')
            if texture and texture.get_path_name().startswith(ROOT + 'T_Thatch_orm.'):
                mel.delete_material_expression(mat, expression)
    mel.recompile_material(mat)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError('Thatch material failed: ' + str(errors))
    save(mat)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before promoting cottage assets')
    source, tavern, town = validate(), validate_tavern(), validate_town()
    roof_maps = {channel: texture(source / 'maps' / ('thatch_' + channel + '.png'),
                                  'T_Thatch_' + channel, color=channel == 'base')
                 for channel in ('base', 'normal')}
    stone_maps = {channel: require(TAVERN + 'T_Foundation_' + channel)
                  for channel in ('base', 'normal', 'orm')}
    roof = promote(material({'thatch': roof_maps}, source / 'bundles.hlsl', 0,
                            roof_weather=True), 'M_Thatch')
    remove_unused_thatch_orm(roof)
    stone = stone_material(stone_maps, source)
    mel = unreal.MaterialEditingLibrary
    hidden = unreal.new_object(unreal.Material)
    hidden.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    hidden.set_editor_property('used_with_skeletal_mesh', True)
    zero = mel.create_material_expression(hidden, unreal.MaterialExpressionConstant)
    zero.set_editor_property('r', 0)
    mel.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    mel.recompile_material(hidden)
    hidden = promote(hidden, 'M_Hidden')
    additions = []
    for prefix, parts, mats in (
            ('Dress', dressing_geometry(tavern), {role: require(TAVERN + name) for role, name in
             (('timber', 'M_EaveFascia'), ('stone', 'M_Foundation'), ('mortar', 'M_Mortar'))}),
            ('Gable', gable_geometry(tavern), {'plaster': require('/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Infill'),
                                             'timber': require(TAVERN + 'M_Gable_1')}),
            ('Thatch', runpy.run_path(str(source / 'thatch_masses.py'))['build'](), {})):
        for role, data in parts.items():
            mat = mats.get(role, require(TAVERN + 'M_EaveFascia') if role == 'ridge_ties' else roof)
            additions.append(mesh(data, mat, ROOT + 'SM_' + prefix + '_' + role))
    sign_meshes(sign_materials(require(GROCER_PAINTING)), source)
    owner, surrounds = next((o, d) for o, d in town_geometry(town) if o['name'] == 'repeated_north')
    surround_mesh = mesh(surrounds, require(TOWN + 'M_Surround'), TOWN + 'SM_Surround_repeated_north')
    # Retain the existing town surround's three levels.
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    for fraction, screen in ((1.0, 1.0), (.5, .2), (.2, .07)):
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = fraction
        setting.screen_size = screen
        settings.append(setting)
    options.reduction_settings = settings
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if editor.set_lods(surround_mesh, options) < 0:
        raise RuntimeError('Cannot retain existing surround LOD settings')
    save(surround_mesh)
    data = require(TOWN + 'DA_Surrounds')
    parts = list(data.get_editor_property('parts'))
    matches = [i for i, p in enumerate(parts)
               if all(abs(getattr(p.get_editor_property('center'), axis) - value) < 5
                      for axis, value in zip(('x', 'y', 'z'), owner['center']))]
    if len(matches) != 1:
        raise RuntimeError('Expected one saved cottage surround binding')
    part = parts[matches[0]]
    part.set_editor_property('mesh', surround_mesh)
    surfaces = []
    for slot in range(5):
        binding = unreal.AcTavernSurface()
        binding.set_editor_property('slot', slot)
        binding.set_editor_property('material', stone if slot < 2 else hidden)
        surfaces.append(binding)
    part.set_editor_property('surfaces', surfaces)
    part.set_editor_property('additions', additions)
    parts[matches[0]] = part
    data.set_editor_property('parts', parts)
    save(data)
    print('GROCER_PROMOTED', len(additions), 'building meshes, three sign meshes; four thatch LODs')


if __name__ == '__main__':
    build_sign() if sys.argv[1:] == ['sign'] else build()
