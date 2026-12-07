"""Authored mesh/material builders for the saved Sanctuary earthen room.

Only public payloads and product-authored scalar frames enter these builders.
The original audition entry points and live native-surface measurement are retired.
"""
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, mesh_position, quiet, surface_node
from material_weather_intent import exempt

def import_maps(folder, root):
    result = {}
    for name, filename, colour in [('StrataBase', 'strata-base.png', True),
                                    ('StrataNormal', 'strata-normal.png', False),
                                    ('CeilingBase', 'ceiling-base.png', True),
                                    ('CeilingNormal', 'ceiling-normal.png', False),
                                    ('MuralBase', 'mural-base.png', True),
                                    ('MuralDetail', 'mural-detail.png', False)]:
        task = unreal.AssetImportTask()
        task.filename = str(folder / filename)
        task.destination_path = root
        task.destination_name = 'T_' + name
        task.automated = task.replace_existing = True
        task.save = False
        task.factory = unreal.TextureFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(task.destination_path + '/' + task.destination_name)
        if not texture:
            raise RuntimeError('Cannot import study map ' + name)
        texture.set_editor_property('srgb', colour)
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT if colour
                                    else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP if name.startswith(('Strata', 'Ceiling'))
                                    else unreal.TextureAddress.TA_CLAMP)
        texture.set_editor_property('address_y', texture.get_editor_property('address_x'))
        texture.set_editor_property('never_stream', True)
        result[name] = texture
    result['PavingBase'] = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/T_paving')
    if not all(result.values()):
        raise RuntimeError('Missing shared mineral/ground donor')
    return result


def finish(kind, textures, code):
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material, 'two_sided', True)
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'used_with_instanced_static_meshes', True)
        p = editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
        quiet(p, 'world_position_shader_offset', unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        absolute = editing.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
        bindings = dict(P=p, Model=mesh_position(material, absolute),
                        VertexNormal=editing.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS),
                        Blend=editing.create_material_expression(material, unreal.MaterialExpressionVertexColor),
                        Camera=editing.create_material_expression(material, unreal.MaterialExpressionCameraVectorWS),
                        UV=editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate))
        role = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(role, 'r', kind)
        bindings['Kind'] = role
        for name, texture in textures.items():
            node = editing.create_material_expression(material, unreal.MaterialExpressionTextureObject)
            node.set_editor_property('texture', texture)
            bindings[name] = node
        outputs = surface_node(material, code, bindings,
                               (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('AO', 1), ('Metallic', 1)))
        for name, prop in [('Colour', unreal.MaterialProperty.MP_BASE_COLOR), ('Normal', unreal.MaterialProperty.MP_NORMAL),
                           ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS), ('AO', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION),
                           ('Metallic', unreal.MaterialProperty.MP_METALLIC)]:
            if not editing.connect_material_property(outputs[name], '', prop):
                raise RuntimeError('Cannot bind ' + name)
        specular = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(specular, 'r', .17)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
    errors = compiled.errors + list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:
        raise RuntimeError(str(errors))
    return exempt(material, 'interior')


def sample(field, u, v):
    count = len(field) - 1
    x, y = (u % 1) * count, (v % 1) * count
    i, j = int(x), int(y)
    a, b = x - i, y - j
    return (field[j][i]*(1-a) + field[j][i+1]*a)*(1-b) + (field[j+1][i]*(1-a) + field[j+1][i+1]*a)*b


def join_frames(prepared):
    """Shared planar edges retain their height rather than forming cell borders."""
    all_frames = [frame for _, roles in prepared for frames in roles.values() for frame in frames]
    for frame in all_frames:
        frame['joins'] = [[], [], [], []]
        for other in all_frames:
            if other is frame or (frame['normal']-other['normal']).length() > .002 or abs(frame['distance']-other['distance']) > .15:
                continue
            for axis in (0, 1):
                for side in (0, 1):
                    edge = frame['high' if side else 'low'][axis]
                    opposite = other['low' if side else 'high'][axis]
                    if abs(edge-opposite) < .15:
                        frame['joins'][axis*2+side].append((other['low'][1-axis], other['high'][1-axis]))


def edge_fade(frame, u, v):
    factors = []
    for axis, (value, along) in enumerate(((u, v), (v, u))):
        for side in (0, 1):
            if any(low-.15 <= along <= high+.15 for low, high in frame['joins'][axis*2+side]):
                continue
            factors.append(abs(value-frame['high' if side else 'low'][axis])/10)
    return max(0, min([1, *factors]))


def frame_bounds(frame):
    points = [frame['right']*u + frame['up']*v + frame['normal']*frame['distance']
              for u in (frame['low'][0], frame['high'][0]) for v in (frame['low'][1], frame['high'][1])]
    return [(min(getattr(p, axis) for p in points), max(getattr(p, axis) for p in points))
            for axis in ('x', 'y', 'z')]


def corner_joins(measured):
    """Only actual ceiling/stone-wall intersections receive a rounded bridge."""
    walls = [(frame, frame_bounds(frame)) for _, roles in measured for frame in roles[0]
             if abs(frame['normal'].z) < .01]
    result = []
    for component, roles in measured:
        for ceiling in roles[0]:
            if ceiling['normal'].z > -.99:
                continue
            bounds = frame_bounds(ceiling)
            height = bounds[2][0]
            for wall, wall_bounds in walls:
                axis = 0 if abs(wall['normal'].x) > .99 else 1
                along = 1-axis
                sign = wall['normal'].x if axis == 0 else wall['normal'].y
                fixed = wall_bounds[axis][0]
                border = bounds[axis][0 if sign > 0 else 1]
                low, high = max(bounds[along][0], wall_bounds[along][0]), min(bounds[along][1], wall_bounds[along][1])
                if (abs(fixed-border) > .15 or high-low < .3 or
                        not wall_bounds[2][0]-.15 <= height <= wall_bounds[2][1]+.15):
                    continue
                result.append(dict(component=component, wall=wall, ceiling=ceiling,
                                   axis=axis, along=along, fixed=fixed, height=height,
                                   low=low, high=high, sign=sign))
    # Cell boundaries do not become new physical ends of a continuous edge.
    for join in result:
        low, high = join['low'], join['high']
        changed = True
        while changed:
            changed = False
            for other in result:
                if (other['axis'] != join['axis'] or other['sign'] != join['sign'] or
                        abs(other['fixed']-join['fixed']) > .15 or abs(other['height']-join['height']) > .15 or
                        other['low'] > high+.15 or other['high'] < low-.15):
                    continue
                extended = min(low, other['low']), max(high, other['high'])
                if extended != (low, high):
                    low, high = extended
                    changed = True
        join['extent'] = low, high
    return result


def grid_height(frame, point, data, segments):
    """Match a bridge end to the existing relief's actual triangle interpolation."""
    width, height = [frame['high'][k]-frame['low'][k] for k in (0, 1)]
    u, v = unreal.MathLibrary.dot_vector_vector(point, frame['right']), unreal.MathLibrary.dot_vector_vector(point, frame['up'])
    x = max(0, min(segments, (u-frame['low'][0])/width*segments))
    y = max(0, min(segments, (v-frame['low'][1])/height*segments))
    i, j = min(segments-1, int(x)), min(segments-1, int(y))
    a, b = x-i, y-j
    field = data['fields']['ceiling' if abs(frame['normal'].z) > .65 else 'earth']

    def height_at(ix, iy):
        u, v = frame['low'][0]+width*ix/segments, frame['low'][1]+height*iy/segments
        base = frame['right']*u + frame['up']*v + frame['normal']*frame['distance']
        horizontal = base.y if abs(frame['normal'].x) > .5 else base.x
        vertical = base.y if abs(frame['normal'].z) > .5 else base.z
        return .15 + sample(field, horizontal/data['fields']['repeat_cm'], vertical/data['fields']['repeat_cm'])*edge_fade(frame, u, v)

    first, diagonal = height_at(i, j), height_at(i+1, j+1)
    return (first*(1-a)+height_at(i+1, j)*(a-b)+diagonal*b if a >= b
            else first*(1-b)+diagonal*a+height_at(i, j+1)*(b-a))


def _audition_lods(levels, material, repeat):
    # Tuned while auditions sRGB-encoded vertex RGB; the saved importer keeps that encoding (#4143).
    return unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(
        levels, material, repeat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)


def corner_mesh(joins, data, material, builder=None):
    levels = []
    for template, panel, screen in zip(data['corner_levels'], data['levels'], (1, .45, .18, .065)):
        positions, triangles, colours, uvs = [], [], [], []
        section = template['section']
        segments = round(math.sqrt(len(panel['vertices'])))-1
        for join in joins:
            start = len(positions)
            steps = max(1, math.ceil((join['high']-join['low'])/template['spacing_cm']))
            wall_normal, ceiling_normal = join['wall']['normal'], join['ceiling']['normal']
            for step in range(steps+1):
                along = join['low']+(join['high']-join['low'])*step/steps
                coordinates = [0, 0, join['height']]
                coordinates[join['axis']], coordinates[join['along']] = join['fixed'], along
                corner = unreal.Vector(*coordinates)
                fade = max(0, min(1, (along-join['extent'][0])/50, (join['extent'][1]-along)/50))
                radius = sample(data['fields']['corner_radius'], corner.x/data['fields']['repeat_cm'],
                                corner.y/data['fields']['repeat_cm'])*fade*fade*(3-2*fade)
                wall_depth = grid_height(join['wall'], corner+ceiling_normal*radius, data, segments)
                ceiling_depth = grid_height(join['ceiling'], corner+wall_normal*radius, data, segments)
                for wall_offset, ceiling_offset, blend in section:
                    positions.append(corner + wall_normal*(radius*wall_offset+wall_depth*(1-wall_offset))
                                     + ceiling_normal*(radius*ceiling_offset+ceiling_depth*(1-ceiling_offset)))
                    colours.append(unreal.LinearColor(blend, join['axis'], 1, 1))
                    # Unfold each projection around the curve, keeping both
                    # attachment UVs exact without stretching across the bend.
                    arc = radius*math.pi/2
                    uvs.append(unreal.Vector2D(-join['height']+radius-arc*blend,
                                              join['fixed']+join['sign']*(radius-arc*(1-blend))))
            for step in range(steps):
                for cross in range(len(section)-1):
                    a = start+step*len(section)+cross
                    b, c, d = a+len(section), a+len(section)+1, a+1
                    for p, q, r in ((a, b, c), (a, c, d)):
                        normal = unreal.MathLibrary.cross_vector_vector(positions[q]-positions[p], positions[r]-positions[p])
                        wanted = wall_normal*(1-section[cross][0])+ceiling_normal*(1-section[cross][1])
                        triangles.extend((p, r, q) if unreal.MathLibrary.dot_vector_vector(normal, wanted) > 0 else (p, q, r))
        lod = unreal.AcPreviewMeshLod()
        lod.vertices, lod.triangles, lod.colors, lod.u_vs = positions, triangles, colours, uvs
        lod.screen_size = screen
        levels.append(lod)
    mesh = (builder or _audition_lods)(levels, material, 190)
    if not mesh:
        raise RuntimeError('Cannot create rounded ceiling joins')
    return mesh


def clip_paver(polygon, axis, boundary, keep_low):
    result = []
    for a, b in zip(polygon, polygon[1:]+polygon[:1]):
        first = a[axis]-boundary
        second = b[axis]-boundary
        inside = first <= 0 if keep_low else first >= 0
        other_inside = second <= 0 if keep_low else second >= 0
        if inside:
            result.append(a)
        if inside != other_inside:
            t = first/(first-second)
            result.append(tuple(a[k]+(b[k]-a[k])*t for k in range(3)))
    return result


def paving_mesh(frames, paving, material, builder=None):
    """Clip independent pavers to the floor; cell cuts do not restart courses."""
    levels = []
    repeat, origin = paving['repeat_cm'], paving['origin_cm']
    for variants, screen in zip(paving['levels'], (1, .45, .18, .065)):
        positions, triangles, colours, uvs = [], [], [], []

        def add_polygon(polygon, frame, shade, mortar=False):
            if len(polygon) < 3:
                return
            points = [frame['right']*u+frame['up']*v+frame['normal']*(frame['distance']+z) for u, v, z in polygon]
            for i in range(1, len(points)-1):
                a, b, c = points[0], points[i], points[i+1]
                if unreal.MathLibrary.cross_vector_vector(b-a, c-a).length() < .00001:
                    continue
                start = len(positions)
                positions.extend((a, b, c))
                triangles.extend((start, start+1, start+2))
                colours.extend([unreal.LinearColor(shade, 1, 1, 1)]*3)
                uvs.extend([unreal.Vector2D(48 if mortar else 0, 0)]*3)

        for frame in frames:
            if frame['normal'].z < .99:
                raise ValueError('Paving trial requires an upward rectangular floor')
            low, high = frame['low'], frame['high']
            add_polygon([(low[0], low[1], .08), (low[0], high[1], .08),
                         (high[0], high[1], .08), (high[0], low[1], .08)], frame, 1, True)
            for row in range(math.floor((low[1]-origin[1])/repeat), math.ceil((high[1]-origin[1])/repeat)):
                for column in range(math.floor((low[0]-origin[0])/repeat), math.ceil((high[0]-origin[0])/repeat)):
                    for tile in variants:
                        bounds = tile['bounds']
                        if (bounds[0][1]+column*repeat < low[0] or bounds[0][0]+column*repeat > high[0] or
                                bounds[1][1]+row*repeat < low[1] or bounds[1][0]+row*repeat > high[1]):
                            continue
                        vertices = [(x+column*repeat, y+row*repeat, z) for x, y, z in tile['vertices']]
                        for i in range(0, len(tile['triangles']), 3):
                            polygon = [vertices[k] for k in tile['triangles'][i:i+3]]
                            for axis, boundary, keep_low in ((0,low[0],False), (0,high[0],True),
                                                             (1,low[1],False), (1,high[1],True)):
                                polygon = clip_paver(polygon, axis, boundary, keep_low)
                            add_polygon(polygon, frame, tile['shade'])
        lod = unreal.AcPreviewMeshLod()
        lod.vertices, lod.triangles, lod.colors, lod.u_vs = positions, triangles, colours, uvs
        lod.screen_size = screen
        levels.append(lod)
    mesh = (builder or _audition_lods)(levels, material, 100)
    if not mesh:
        raise RuntimeError('Cannot create independent stone paving')
    return mesh


def relief_mesh(frames, role, data, material, builder=None):
    levels = []
    for template, screen in zip(data['levels'], (1, .45, .18, .065)):
        positions, triangles, uvs = [], [], []
        for frame in frames:
            start = len(positions)
            width, height = [frame['high'][k] - frame['low'][k] for k in (0, 1)]
            field_name = 'mural' if role == 1 else ('ceiling' if abs(frame['normal'].z) > .65 else 'earth')
            field = data['fields'][field_name]
            for a, b, _ in template['vertices']:
                u, v = frame['low'][0]+width*a, frame['low'][1]+height*b
                base = frame['right']*u + frame['up']*v + frame['normal']*frame['distance']
                horizontal = base.y if abs(frame['normal'].x) > .5 else base.x
                vertical = base.y if abs(frame['normal'].z) > .5 else base.z
                depth = sample(field, horizontal/data['fields']['repeat_cm'], vertical/data['fields']['repeat_cm'])
                positions.append(base + frame['normal']*(.15 + depth*edge_fade(frame, u, v)))
                uvs.append(unreal.Vector2D(*[frame['uv_first'][k] + frame['slopes'][k][0]*(u-frame['uv_origin'][0])
                                             + frame['slopes'][k][1]*(v-frame['uv_origin'][1]) for k in (0, 1)]))
            for i in range(0, len(template['triangles']), 3):
                p, q, r = template['triangles'][i:i+3]
                triangles.extend((start+p, start+r, start+q))
        lod = unreal.AcPreviewMeshLod()
        lod.vertices, lod.triangles, lod.u_vs = positions, triangles, uvs
        lod.colors = [unreal.LinearColor(1, 1, 1, 1)] * len(positions)
        lod.screen_size = screen
        levels.append(lod)
    mesh = (builder or _audition_lods)(levels, material, 190)
    if not mesh:
        raise RuntimeError('Cannot create independent relief panels')
    return mesh
