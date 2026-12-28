"""Build the framed Mines bay from the public relief maps and existing kit assets outside PIE."""
import hashlib
import json
from pathlib import Path

import unreal

import authored_roof_weather as weather
import dungeon_recipes as recipes
import drudge_citadel_materials as citadel
from earth_cut_finish import ROOT as CUT_EARTH
from import_earth_tunnel import texture
from import_earth_tunnel_materials import SOURCE, asset_material, finish
from material_graph_edit import batch, quiet, require_no_play_session, surface_node
from precision_field import add_world_origin_cm

ROOT = recipes.MINES_ROOT
FOLDER = SOURCE / 'Mines'


def colour_scale(material, name, value):
    parameter = unreal.MaterialEditingLibrary.create_material_expression(
        material, unreal.MaterialExpressionScalarParameter)
    parameter.set_editor_property('parameter_name', name)
    parameter.set_editor_property('default_value', value)
    return parameter


def save_frame():
    """Use the hall's saved oak and strap maps on the generated bay members only."""
    maps = {}
    for binding, filename in {**citadel.TEXTURES, **citadel.PASSAGE_TEXTURES}.items():
        path = citadel.ROOT + 'Textures/T_' + Path(filename).stem.replace('-', '_')
        maps[binding] = unreal.load_asset(path)
        if not maps[binding]:
            raise RuntimeError('Missing hall finish input: ' + path)
    material = asset_material(ROOT, 'M_MineFrame')
    with batch(material) as compiled:
        citadel.compose_finish(material, maps, overlay=FOLDER / 'frame.hlsl',
                               overlay_inputs={'TimberValue': colour_scale(material, 'TimberValue', .45)})
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    # The same finish also dresses the existing placed hall posts in a fitted bay.
    return finish(material, response=weather.OAK)


def save_corner(material):
    """A three-metre return over the retail arris, buried in both banks at its ends."""
    from math import cos, pi, sin

    vertices, triangles, normals, coords = [], [], [], []
    rows = 36
    for row in range(rows + 1):
        z = row * 300 / rows
        # Only a few cm proud at the diagonal. Vary the shoulder through
        # the layers and tuck the top under the two ceiling plates.
        radius = 18 + 2.6*sin(z*.043) + 1.4*sin(z*.17)
        depth = radius*.31 + 1.65 + 1.05*cos(z*.102)
        center = depth - radius
        side = [(-62, -1.5), (-48, .5), (-35, depth*.48), (-23, depth*.89)]
        points = [(d, p) for p, d in side]
        for index in range(13):
            angle = index*pi/24
            r = radius + .55*sin(angle*6 + z*.18)*sin(angle*2)
            points.append((center+r*cos(angle), center+r*sin(angle)))
        points.extend(reversed(side))
        stride = len(points)
        for col, (x, y) in enumerate(points):
            vertices.append(unreal.Vector(x, y, z))
            coords.append(unreal.Vector2D(col/(stride-1), z/300))
            if row and col:
                i = row*stride + col
                triangles.extend([unreal.IntVector(i-stride-1, i-1, i),
                                  unreal.IntVector(i-stride-1, i, i-stride)])
    for i in range(len(vertices)):
        row, col = divmod(i, stride)
        along = vertices[i+int(col < stride-1)] - vertices[i-int(col > 0)]
        up = vertices[i+stride*int(row < rows)] - vertices[i-stride*int(row > 0)]
        normals.append(along.cross(up).normal())
    mesh = unreal.new_object(unreal.DynamicMesh)
    buffers = unreal.GeometryScriptSimpleMeshBuffers()
    buffers.vertices, buffers.triangles = vertices, triangles
    buffers.normals, buffers.uv0 = normals, coords
    unreal.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, 0)
    target = recipes.MINES['passage_corner']
    if unreal.EditorAssetLibrary.does_asset_exist(target):
        asset = unreal.load_asset(target)
    else:
        create = unreal.GeometryScriptCreateNewStaticMeshAssetOptions()
        create.enable_collision = False
        asset, outcome = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
            mesh, target, create)
        if not asset or outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Could not create ' + target)
    options = unreal.GeometryScriptCopyMeshToAssetOptions()
    options.replace_materials = True
    options.new_materials = [material]
    options.new_material_slot_names = ['Earth']
    options.enable_recompute_normals = False
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
        mesh, asset, options, unreal.GeometryScriptMeshWriteLOD())
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS or not unreal.EditorAssetLibrary.save_loaded_asset(asset, False):
        raise RuntimeError('Could not save ' + target)


def save_detail(material, name):
    """Import a fitted passage detail as one mesh with a single finish."""
    import dungeon_lod
    import section_preserving_lods
    from import_cottage_props import save
    from import_drudge_citadel import create, levels

    path = recipes.MINES[name]
    if unreal.EditorAssetLibrary.does_asset_exist(path) and not unreal.load_asset(path):
        raise RuntimeError('Cannot load ' + path)
    mesh = create(levels(name, FOLDER)[0], material, path)
    mesh.set_editor_property('generate_mesh_distance_field', False)
    section_preserving_lods.build(mesh, [(1., 1.), (.4, .1), (.15, .04)])
    dungeon_lod.apply(mesh)
    save(mesh)


def save_gallery_details(scree, frame):
    save_detail(scree, 'gallery_spoil')
    for name in ('lamp_bracket', 'lamp_hoist', 'lamp_hoist_mount', 'passage_door_frame'):
        save_detail(frame, name)


def build(import_maps=True):
    require_no_play_session('Building the Mines finish')
    manifest = json.loads((FOLDER / 'provenance.json').read_text('ascii'))
    if manifest['schema'] != 'mattekar.mines-relief.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid Mines relief license or schema')
    maps = {}
    for key in ('Bank', 'Tread', 'Cobbles'):
        name = key + '.png'
        if hashlib.sha256((FOLDER / name).read_bytes()).hexdigest() != manifest['files'][name]:
            raise ValueError('Mines relief mismatch: ' + name)
        maps[key] = (texture(FOLDER, ROOT, 'T_' + key, key + '.png', True) if import_maps else
                     unreal.load_asset(ROOT + 'T_' + key))
    for key, name in [('Clay', 'clay_Color'), ('Gravel', 'gravel_Color'), ('GritSlope', 'gravel_Surface')]:
        maps[key] = unreal.load_asset(CUT_EARTH + 'T_' + name)
    if not all(maps.values()):
        raise RuntimeError('Missing Mines material input')
    save_rock()
    save_bank(maps, False)
    save_corner(save_bank(maps, True))
    timber = save_frame()
    for name in ('retaining_boards', 'ramp_cleats', 'broken_timber'):
        save_detail(timber, name)
    scree = save_bank(maps, False, scree=True)
    save_detail(scree, 'bank_scree')
    save_gallery_details(scree, timber)
    save_detail(save_bank(maps, False, threshold=True), 'earth_threshold')
    return recipes.write(recipes.MINES)


def bind_earth(material, pins, maps, code):
    edit = unreal.MaterialEditingLibrary
    for key, image in maps.items():
        obj = edit.create_material_expression(material, unreal.MaterialExpressionTextureObject)
        obj.set_editor_property('texture', image)
        pins[key] = obj
    outputs = [('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Specular', 1)]
    nodes = surface_node(material, code, pins, outputs)
    for key, _ in outputs:
        prop = 'BASE_COLOR' if key == 'Colour' else key.upper()
        if not edit.connect_material_property(nodes[key], '', getattr(unreal.MaterialProperty, 'MP_' + prop)):
            raise RuntimeError('Cannot bind ' + key)


def save_rock():
    """The unframed mine workings share the excavated chamber's room charts."""
    require_no_play_session('Building the excavated mine banks')
    maps = dict(Bank=unreal.load_asset(ROOT + 'T_Bank'),
                Cobbles=unreal.load_asset(ROOT + 'T_Cobbles'),
                Clay=unreal.load_asset(CUT_EARTH + 'T_clay_Color'),
                Gravel=unreal.load_asset(CUT_EARTH + 'T_gravel_Color'),
                Tread=unreal.load_asset(ROOT + 'T_Tread'))
    if not all(maps.values()):
        raise RuntimeError('Missing mine rock input')
    material = asset_material(ROOT, 'M_MineRock')

    def node(kind):
        return unreal.MaterialEditingLibrary.create_material_expression(material, kind)

    with batch(material) as compiled:
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        height = node(unreal.MaterialExpressionTextureCoordinate)
        quiet(height, 'coordinate_index', 1)
        vertex = node(unreal.MaterialExpressionVertexColor)
        pins = dict(ShellNormal=node(unreal.MaterialExpressionVertexNormalWS),
                    P=node(unreal.MaterialExpressionWorldPosition),
                    UV=node(unreal.MaterialExpressionTextureCoordinate),
                    Elevation=height, Course=(vertex, 'G'), Grain=(vertex, 'A'),
                    Firmness=(vertex, 'B'))
        bind_earth(material, pins, maps, (FOLDER / 'rock.hlsl').read_text('ascii'))
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return finish(material)


def threshold_mask(material, pins):
    """Keep the near edge solid through the opening. Feather the far edge in clumps."""
    from surface_weather_graph import AC_DISSOLVE_DITHER_HLSL

    code = (FOLDER / 'threshold_mask.hlsl').read_text('ascii')
    code += '\n' + AC_DISSOLVE_DITHER_HLSL.replace('return Coverage > R ? 1.0 : 0.0;',
                                                 'float Mask = Coverage > R ? 1.0 : 0.0;')
    mask = surface_node(material, code, {key: pins[key] for key in ('LocalPosition', 'Bank', 'Tread')},
                        [('Mask', 1)])
    if not unreal.MaterialEditingLibrary.connect_material_property(
            mask['Mask'], '', unreal.MaterialProperty.MP_OPACITY_MASK):
        raise RuntimeError('Cannot bind the entrance mask')


def save_bank(maps, corner, *, scree=False, threshold=False):
    name = 'M_MineCorner' if corner else 'M_BankedEarth'
    if threshold:
        name = 'M_EarthThreshold'
    material = asset_material(ROOT, 'M_MineScree' if scree else name)
    edit = unreal.MaterialEditingLibrary

    def node(kind, x=0, y=0):
        return edit.create_material_expression(material, kind, x, y)

    with batch(material) as compiled:
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        pins = dict(ShellNormal=node(unreal.MaterialExpressionVertexNormalWS),
                    ToEye=node(unreal.MaterialExpressionCameraVectorWS),
                    P=node(unreal.MaterialExpressionWorldPosition),
                    OriginCm=add_world_origin_cm(node, '/Game/Mattekar/RuntimeContent/MPC_AcWorld', -400, 0))
        pins['SoilValue'] = colour_scale(material, 'SoilValue', .50)
        pins['TreadDust'] = colour_scale(material, 'TreadDust', .75)
        pins['RoofValue'] = colour_scale(material, 'RoofValue', .38)
        pins['Strata'] = colour_scale(material, 'Strata', 1. if corner or scree else 0.)
        if threshold:
            quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
            pins['Chip'] = node(unreal.MaterialExpressionTextureCoordinate)
        if scree:
            pins['Chip'] = node(unreal.MaterialExpressionTextureCoordinate)
            pivot = node(unreal.MaterialExpressionTransformPosition)
            quiet(pivot, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
            quiet(pivot, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            edit.connect_material_expressions(node(unreal.MaterialExpressionConstant3Vector), '', pivot, '')
            offset = node(unreal.MaterialExpressionSubtract)
            edit.connect_material_expressions(pins['P'], '', offset, 'A')
            edit.connect_material_expressions(pivot, '', offset, 'B')
            pins['FromFoot'] = offset
        else:
            local = node(unreal.MaterialExpressionVertexInterpolator)
            edit.connect_material_expressions(node(unreal.MaterialExpressionPreSkinnedPosition), '', local, 'VS')
            pins['LocalPosition'] = local
        if not corner and not scree and not threshold:
            pins['Reducer'] = colour_scale(material, 'Reducer', 0.)
            plane = node(unreal.MaterialExpressionVectorParameter)
            plane.set_editor_property('parameter_name', 'FloorPlane')
            plane.set_editor_property('default_value', unreal.LinearColor(0, 0, 0, 0))
            pins['FloorPlane'] = plane
        axes = {'BayAxis': (1, 0, 0)}
        if scree:
            axes['GradeNormal'] = (0, 0, 1)
        for key, direction in axes.items():
            axis = node(unreal.MaterialExpressionConstant3Vector)
            quiet(axis, 'constant', unreal.LinearColor(*direction, 0))
            basis = node(unreal.MaterialExpressionTransform)
            quiet(basis, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
            quiet(basis, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            edit.connect_material_expressions(axis, '', basis, '')
            pins[key] = basis
        for index in range(0 if scree or threshold else 4):
            name = 'BankFoot' + str(index)
            segment = node(unreal.MaterialExpressionVectorParameter)
            segment.set_editor_property('parameter_name', name)
            segment.set_editor_property('default_value', unreal.LinearColor(0, 0, 0, 0))
            endpoints = node(unreal.MaterialExpressionAppendVector)
            if not (edit.connect_material_expressions(segment, '', endpoints, 'A') and
                    edit.connect_material_expressions(segment, 'A', endpoints, 'B')):
                raise RuntimeError('Cannot bind wall endpoints for ' + name)
            pins[name] = endpoints
        code = (FOLDER / 'bank.hlsl').read_text('ascii')
        if corner:
            code = '#define MINE_CORNER\n' + code + '\n#undef MINE_CORNER\n'
        if scree:
            code = '#define MINE_SCREE\n' + code + '\n#undef MINE_SCREE\n'
        if threshold:
            code = '#define MINE_THRESHOLD\n' + code + '\n#undef MINE_THRESHOLD\n'
        bind_earth(material, pins, maps, code)
        if threshold:
            threshold_mask(material, pins)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    finish(material)
    return material


if __name__ == '__main__':
    build()
