"""A fitted prop as a placed-prop payload: the item fit's aligned model (tools/items fit --kind prop) written as a
mattekar-authored-prop.v1 part with the 'baked' family's maps, so the placed prop and the portable item draw the
same mesh.

The fit writes meshy/r<N>/aligned.glb in the retail Setup's frame (glTF: metres, Y up) with its baked maps
embedded. A placed prop is UE centimetres in that frame with Y reflected (export_sconce.py in art-lab, the first
Meshy-made prop): glTF (x, y, z) is AC (x, -z, y), and UE flips AC's Y, so UE = (x, z, y) * 100. That is one
reflection from glTF's right-handed frame, so the index order is kept and winds as the other payloads do. UVs
stay glTF's (rows run down, as UE's do). The maps are the embedded ones as they are: base colour (sRGB), normal
(OpenGL green, as glTF stores it) and metallic-roughness (G roughness, B metallic): authored_prop_materials'
BAKED_MAPS, saved as <part>-base.png, <part>-normal.png and <part>-mr.png.
"""
import itertools
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

_COMPONENTS = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}
_FORMATS = {5121: 'B', 5123: 'H', 5125: 'I', 5126: 'f'}
_MAPS = {'base': ('pbrMetallicRoughness', 'baseColorTexture'), 'normal': ('normalTexture',),
         'mr': ('pbrMetallicRoughness', 'metallicRoughnessTexture')}


def read_glb(path):
    """(glTF JSON, binary chunk) of a .glb."""
    data = Path(path).read_bytes()
    magic, _, _ = struct.unpack_from('<4sII', data)
    if magic != b'glTF':
        raise ValueError(f'{path} is not a .glb')
    offset, gltf, binary = 12, None, b''
    while offset < len(data):
        length, kind = struct.unpack_from('<I4s', data, offset)
        chunk = data[offset + 8:offset + 8 + length]
        if kind == b'JSON':
            gltf = json.loads(chunk)
        elif kind == b'BIN\x00':
            binary = chunk
        offset += 8 + length
    return gltf, binary


def _accessor(gltf, binary, index):
    accessor = gltf['accessors'][index]
    view = gltf['bufferViews'][accessor['bufferView']]
    width = _COMPONENTS[accessor['type']]
    code = _FORMATS[accessor['componentType']]
    stride = view.get('byteStride') or width * struct.calcsize(code)
    start = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
    rows = [struct.unpack_from('<' + code * width, binary, start + stride * i) for i in range(accessor['count'])]
    return [row[0] for row in rows] if width == 1 else rows


def _image(gltf, binary, texture):
    image = gltf['images'][gltf['textures'][texture['index']]['source']]
    view = gltf['bufferViews'][image['bufferView']]
    start = view.get('byteOffset', 0)
    return binary[start:start + view['byteLength']]


def part_from_glb(path):
    """(the payload part, {map: PNG bytes}) of a fitted model with one mesh and one material."""
    gltf, binary = read_glb(path)
    meshes = gltf['meshes']
    if len(meshes) != 1 or len(meshes[0]['primitives']) != 1:
        raise ValueError(f'{path}: expected one mesh with one primitive (a fit writes one)')
    primitive = meshes[0]['primitives'][0]
    for node in gltf.get('nodes', []):
        if any(key in node for key in ('matrix', 'rotation', 'scale', 'translation')):
            raise ValueError(f'{path}: a node carries a transform; the fit bakes it into the vertices')
    positions = _accessor(gltf, binary, primitive['attributes']['POSITION'])
    uvs = _accessor(gltf, binary, primitive['attributes']['TEXCOORD_0'])
    triangles = _accessor(gltf, binary, primitive['indices'])
    # The fit's own smooth normals (welded across UV seams), in the same axis swap as the positions: the payload
    # splits its vertices at every seam, and normals the import computed from them broke at each one (#4194).
    normals = _accessor(gltf, binary, primitive['attributes']['NORMAL'])
    part = {'vertices': [[round(x * 100, 4), round(z * 100, 4), round(y * 100, 4)] for x, y, z in positions],
            'triangles': list(triangles), 'colors': [[1, 1, 1, 1]] * len(positions),
            'uvs': [[round(u, 6), round(v, 6)] for u, v in uvs],
            'normals': [[round(x, 5), round(z, 5), round(y, 5)] for x, y, z in normals]}
    material = gltf['materials'][primitive['material']]
    maps = {}
    for name, keys in _MAPS.items():
        node = material
        for key in keys:
            node = node.get(key) if node else None
        if not node:
            raise ValueError(f'{path}: the material has no {name} map')
        maps[name] = _image(gltf, binary, node)
    return part, maps


def part_from_item_payload(directory):
    """(the payload part, {map: PNG bytes}) of an accepted portable-item payload (ue/SourceArt/Mattekar/Items/<slug>/,
    mattekar-authored-item-4: its detail LOD), for a placed prop that draws the item already accepted for its model
    (the knife from weapons batch 03). Its vertices are UE centimetres in the same Setup frame (payload_coords.py)
    with runtime UVs and corner order, as a placed prop's are; metallic and roughness merge into one map."""
    import io  # noqa: PLC0415
    from PIL import Image  # noqa: PLC0415
    directory = Path(directory)
    document = json.loads((directory / 'mesh.json').read_text(encoding='utf-8'))
    lod = document['lods'][0]
    part = {'vertices': [row[0:3] for row in lod['vertices']], 'triangles': list(lod['indices']),
            'colors': [[1, 1, 1, 1]] * len(lod['vertices']), 'uvs': [row[6:8] for row in lod['vertices']],
            'normals': [row[3:6] for row in lod['vertices']]}
    roughness = Image.open(directory / 'roughness.png').convert('L')
    metallic = Image.open(directory / 'metallic.png').convert('L').resize(roughness.size)
    mr = Image.merge('RGB', (Image.new('L', roughness.size, 255), roughness, metallic))
    out = io.BytesIO()
    mr.save(out, format='PNG')
    return part, {'base': (directory / 'base-color.png').read_bytes(), 'normal': (directory / 'normal.png').read_bytes(),
                  'mr': out.getvalue()}


def maps_from_baked(directory):
    """{map: PNG bytes} from a fitted run's baked/ maps (finish.py may have rewritten them since the fit embedded its
    own in aligned.glb): base colour and normal as they are, metallic and roughness merged."""
    import io  # noqa: PLC0415
    from PIL import Image  # noqa: PLC0415
    directory = Path(directory)
    roughness = Image.open(directory / 'roughness.png').convert('L')
    metallic = Image.open(directory / 'metallic.png').convert('L').resize(roughness.size)
    out = io.BytesIO()
    Image.merge('RGB', (Image.new('L', roughness.size, 255), roughness, metallic)).save(out, format='PNG')
    base = io.BytesIO()
    Image.open(directory / 'base_color.png').convert('RGB').save(base, format='PNG')
    return {'base': base.getvalue(), 'normal': (directory / 'normal.png').read_bytes(), 'mr': out.getvalue()}


def _map_normals(part, linear):
    """Carry a part's normals through the linear map its vertices took (row vectors: v' = v @ linear). Normals
    take the inverse transpose, renormalised, so a stretched or sheared surface still faces the right way."""
    if 'normals' not in part:
        return
    import numpy as np  # noqa: PLC0415
    normals = np.asarray(part['normals'], dtype=np.float64) @ np.linalg.inv(np.asarray(linear, dtype=np.float64)).T
    normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-12)
    part['normals'] = np.round(normals, 5).tolist()


def match_height(part, height_cm):
    """Stretch a part vertically about its own bottom to height_cm. The upright fit scales uniformly to retail's long
    horizontal span, so a table's height follows the concept's proportions; tableware settles on the retail top
    (0.92 m for every table), and a top that stands higher would swallow it."""
    heights = [vertex[2] for vertex in part['vertices']]
    bottom, top = min(heights), max(heights)
    factor = height_cm / max(top - bottom, 1e-6)
    part['vertices'] = [[x, y, round(bottom + (z - bottom) * factor, 4)] for x, y, z in part['vertices']]
    _map_normals(part, [[1, 0, 0], [0, 1, 0], [0, 0, factor]])
    return part


def retail_box(gltf_path):
    """(min, max) of a retail Setup export (datpipe glTF, metres, Y up) in the payload frame: UE cm, (x, z, y)."""
    gltf = json.loads(Path(gltf_path).read_text(encoding='utf-8'))
    low, high = [float('inf')] * 3, [float('-inf')] * 3
    for mesh in gltf['meshes']:
        for primitive in mesh['primitives']:
            accessor = gltf['accessors'][primitive['attributes']['POSITION']]
            low = [min(a, b) for a, b in zip(low, accessor['min'])]
            high = [max(a, b) for a, b in zip(high, accessor['max'])]
    return [low[0] * 100, low[2] * 100, low[1] * 100], [high[0] * 100, high[2] * 100, high[1] * 100]


def lean_of(vertices, band=0.05, share=0.5):
    """(lean per cm of height along x and y, bottom): what straighten takes out."""
    heights = [vertex[2] for vertex in vertices]
    bottom, top = min(heights), max(heights)
    span = max(top - bottom, 1e-6)

    def extent(low, high):
        rows = [vertex for vertex in vertices if low <= vertex[2] <= high]
        return [(min(v[axis] for v in rows), max(v[axis] for v in rows)) for axis in (0, 1)]

    foot = extent(bottom, bottom + band * span)
    head = extent(top - band * span, top)
    lean = [(sum(head[axis]) - sum(foot[axis])) / 2 / span
            if foot[axis][1] - foot[axis][0] >= share * (head[axis][1] - head[axis][0]) else 0.0 for axis in (0, 1)]
    return lean, bottom


def straighten(vertices, band=0.05, share=0.5):
    """Take a lean out of a box piece: shear it so the middle of its top footprint stands over the middle of its
    bottom one. A town-made Meshy case leans a few cm (the bookcase, 5 cm over its height), and two stacked
    copies then step at the joint where retail's straight cases meet flush. Only along an axis where the feet span
    at least share of the top: a dock section stands on two pillars under one edge, and the middle of those is not
    a lean."""
    lean, bottom = lean_of(vertices, band, share)
    return [[x - lean[0] * (z - bottom), y - lean[1] * (z - bottom), z] for x, y, z in vertices]


def body_heights(vertices, slice_cm=0.5, share=0.5):
    """(bottom, top): the lowest and highest half-cm slices whose vertices span at least half the piece along x or
    y, so a rail running across it or a pair of pillars under one edge counts and a lone corner bracket or nail head
    does not."""
    need = [share * (max(v[axis] for v in vertices) - min(v[axis] for v in vertices)) for axis in (0, 1)]
    ordered = sorted(vertices, key=lambda vertex: vertex[2])

    def first_wide(rows):
        for start in range(len(rows)):
            band = list(itertools.takewhile(
                lambda vertex: abs(vertex[2] - rows[start][2]) <= slice_cm, itertools.islice(rows, start, None)))
            if any(max(v[axis] for v in band) - min(v[axis] for v in band) >= need[axis] for axis in (0, 1)):
                return rows[start][2]
        return rows[0][2]

    return first_wide(ordered), first_wide(ordered[::-1])


def square_turn(points, step=0.25):
    """The turn (degrees, within +-45) that squares a footprint up: the smallest bounding rectangle of its outline.
    The outline, not the vertex spread, so a densely meshed pillar does not pull the axis, and within 45 degrees, so
    the fit's own orientation (which side is long) stands."""
    import math  # noqa: PLC0415
    hull = []
    for chain in (sorted(set(points)), sorted(set(points), reverse=True)):  # Andrew's monotone chain
        half = []
        for point in chain:
            while len(half) >= 2 and ((half[-1][0] - half[-2][0]) * (point[1] - half[-2][1]) -
                                      (half[-1][1] - half[-2][1]) * (point[0] - half[-2][0])) <= 0:
                half.pop()
            half.append(point)
        hull += half[:-1]

    def area(degrees):
        cos, sin = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
        xs = [cos * x - sin * y for x, y in hull]
        ys = [sin * x + cos * y for x, y in hull]
        return (max(xs) - min(xs)) * (max(ys) - min(ys))

    return min((index * step - 45 for index in range(int(90 / step))), key=lambda degrees: (area(degrees), abs(degrees)))


def untwist(part, band_cm=3.0, least=40):
    """Square each height band of a part up about the vertical and centre it over the part's axis, for a Meshy piece
    that twists along its height (the batch-16 sandstone bench: its plinth sat 3 degrees one way, its seat 2.5 the
    other, its body 5 cm off centre). Each band of band_cm with at least `least` vertices gives a turn (square_turn)
    and a centre (its squared outline's middle); the turns are smoothed with their neighbours' median, and every
    vertex takes the turn and centre interpolated at its height. Normals take the map's inverse transpose."""
    import math  # noqa: PLC0415
    import numpy as np  # noqa: PLC0415
    vertices = np.array(part['vertices'], dtype=float)
    normals = np.array(part['normals'], dtype=float)
    heights = vertices[:, 2]
    middles, turns, centres = [], [], []
    bottom = heights.min()
    while bottom < heights.max():
        band = vertices[(heights >= bottom) & (heights < bottom + band_cm)]
        if len(band) >= least:
            turn = square_turn([(round(x, 1), round(y, 1)) for x, y, _ in band])
            cos, sin = math.cos(math.radians(turn)), math.sin(math.radians(turn))
            xs, ys = cos * band[:, 0] - sin * band[:, 1], sin * band[:, 0] + cos * band[:, 1]
            middles.append(bottom + band_cm / 2)
            turns.append(turn)
            centres.append(((xs.min() + xs.max()) / 2, (ys.min() + ys.max()) / 2))
        bottom += band_cm
    if not middles:
        return part
    turns = [float(np.median(turns[max(0, index - 1):index + 2])) for index in range(len(turns))]
    turn_at = lambda z: np.radians(np.interp(z, middles, turns))  # noqa: E731
    centre_x_at = lambda z: np.interp(z, middles, [centre[0] for centre in centres])  # noqa: E731
    centre_y_at = lambda z: np.interp(z, middles, [centre[1] for centre in centres])  # noqa: E731
    angle = turn_at(heights)
    cos, sin = np.cos(angle), np.sin(angle)
    x, y = vertices[:, 0], vertices[:, 1]
    turned_x, turned_y = cos * x - sin * y, sin * x + cos * y
    # The map is (x, y, z) -> (R(z) (x, y) - c(z), z): its Jacobian is [[R, b], [0, 1]] with
    # b = R'(z) (x, y) - c'(z), so a normal takes the inverse transpose [[R, 0], [-(R^T b)^T, 1]] -- turned about the
    # vertical, and tilted by how fast the turn and centre change at its height.
    step = 0.5
    rate = (turn_at(heights + step) - turn_at(heights - step)) / (2 * step)
    slide_x = (centre_x_at(heights + step) - centre_x_at(heights - step)) / (2 * step)
    slide_y = (centre_y_at(heights + step) - centre_y_at(heights - step)) / (2 * step)
    b_x, b_y = -rate * turned_y - slide_x, rate * turned_x - slide_y
    vertices[:, 0], vertices[:, 1] = turned_x - centre_x_at(heights), turned_y - centre_y_at(heights)
    nx, ny, nz = normals[:, 0].copy(), normals[:, 1].copy(), normals[:, 2].copy()
    normals[:, 0], normals[:, 1] = cos * nx - sin * ny, sin * nx + cos * ny
    normals[:, 2] = nz - (b_x * normals[:, 0] + b_y * normals[:, 1])
    normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-12)
    part['vertices'] = np.round(vertices, 4).tolist()
    part['normals'] = np.round(normals, 5).tolist()
    return part


def match_box(part, low, high):
    """Square a part up about the vertical (the few degrees a Meshy piece sits off its axes) and stretch it onto a
    retail box. For a box-shaped piece that stands against a wall (the bookcase): the upright fit centres the model
    and keeps its proportions, so a deeper Meshy case sank its back into the wall and turned a few degrees."""
    import math  # noqa: PLC0415
    turn = math.radians(square_turn([(round(x, 1), round(y, 1)) for x, y, _ in part['vertices']]))
    cos, sin = math.cos(turn), math.sin(turn)
    turned = [[cos * x - sin * y, sin * x + cos * y, z] for x, y, z in part['vertices']]
    lean, _ = lean_of(turned)
    turned = straighten(turned)
    current = [[min(v[axis] for v in turned) for axis in range(3)], [max(v[axis] for v in turned) for axis in range(3)]]
    # Height by where the case's rails run, not by the few bracket tips that poke past them: stacked copies meet
    # rail to rail (the bookcase's rails stopped 1 cm short of its tips at each end, leaving a gap between copies).
    current[0][2], current[1][2] = body_heights(turned)
    scale = [(high[axis] - low[axis]) / max(current[1][axis] - current[0][axis], 1e-6) for axis in range(3)]
    part['vertices'] = [[round(low[axis] + (vertex[axis] - current[0][axis]) * scale[axis], 4) for axis in range(3)]
                        for vertex in turned]
    # The same turn, shear and stretch for the normals (row vectors: v' = v @ linear).
    import numpy as np  # noqa: PLC0415
    rotation = np.array([[cos, sin, 0], [-sin, cos, 0], [0, 0, 1]])
    shear = np.array([[1, 0, 0], [0, 1, 0], [-lean[0], -lean[1], 1]])
    _map_normals(part, rotation @ shear @ np.diag(scale))
    return part


def match_footprint(part, low, high):
    """Stretch a part across onto a retail box's footprint (x and y), keeping its height. The upright fit scales a
    prop by its height, so a round Meshy body that is wider than retail's (the decanter, 1.37x) overhung the cabinets
    it stands on; centred on retail's footprint, as the fit centres it."""
    current = [(min(v[axis] for v in part['vertices']), max(v[axis] for v in part['vertices'])) for axis in (0, 1)]
    scale = [(high[axis] - low[axis]) / max(current[axis][1] - current[axis][0], 1e-6) for axis in (0, 1)]
    part['vertices'] = [[round((low[axis] + high[axis]) / 2 + (vertex[axis] - sum(current[axis]) / 2) * scale[axis], 4)
                         for axis in (0, 1)] + [vertex[2]] for vertex in part['vertices']]
    _map_normals(part, [[scale[0], 0, 0], [0, scale[1], 0], [0, 0, 1]])
    return part


def write_payload(glb, out_dir, part_name, item_directory=None, baked=None, height_cm=None, box=None,
                  footprint=None, twisted=False):
    """Write <part>.json and its three maps into out_dir, from a fitted model (its maps from baked/ when given) or
    (item_directory) an accepted item payload, untwisted first when twisted, stretched to height_cm or onto box
    ((min, max)) when given, and across onto footprint's ((min, max)) when given; returns the file names written."""
    part, maps = part_from_item_payload(item_directory) if item_directory else part_from_glb(glb)
    if twisted:
        part = untwist(part)
    if box:
        part = match_box(part, *box)
    elif height_cm:
        part = match_height(part, height_cm)
    if footprint:
        part = match_footprint(part, *footprint)
    if baked and not item_directory:
        maps = maps_from_baked(baked)
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    payload = {'schema': 'mattekar.authored-prop.v1', 'spdx_license': 'MIT', 'parts': {part_name: part}}
    written = [f'{part_name}.json']
    write_json_atomic(out_dir / written[0], payload, encoding='ascii')
    for name, png in maps.items():
        written.append(f'{part_name}-{name}.png')
        (out_dir / written[-1]).write_bytes(png)
    return written
