"""Import the static timber bridge family from its public GLBs outside PIE."""
import hashlib
import json
from pathlib import Path
import struct
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_cottage_props import promote, require, save, set_reduced_lods
from import_earth_tunnel import texture
from material_graph_edit import require_no_play_session
from timber_bridge_materials import shader

ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge'
PARTS = {'Oak': 'oak', 'Iron': 'iron', 'Hemp': 'hemp', 'Oak crosscut': 'cut', 'Weathered treads': 'tread'}


def import_module(path, materials):
    # These exports contain one identity-transform mesh with tightly packed accessors.
    data = path.read_bytes()
    json_size, = struct.unpack_from('<I', data, 12)
    document = json.loads(data[20:20 + json_size])
    binary = memoryview(data)[28 + json_size:]

    def attribute(index):
        accessor = document['accessors'][index]
        view = document['bufferViews'][accessor['bufferView']]
        start = view['byteOffset']
        width = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3}[accessor['type']]
        component = {5126: 'f', 5123: 'H'}[accessor['componentType']]
        return struct.iter_unpack('<' + component * width, binary[start:start + view['byteLength']])

    alternate = document['extras']['finish'] == 'weathered'
    seen = set()
    for primitive in document['meshes'][0]['primitives']:
        part = PARTS[document['materials'][primitive['material']]['name']]
        attr = primitive['attributes']
        positions = [unreal.Vector(x * 100, z * 100, y * 100) for x, y, z in attribute(attr['POSITION'])]
        indices = [i for i, in attribute(primitive['indices'])]
        # Restore the rope tiling and tint that the portable glTF bakes into UV and COLOR_0.
        uv_scale, tint_scale = (4, 1 / 1.65) if part == 'hemp' else (1, 1)
        uvs = [unreal.Vector2D(u * uv_scale, v) for u, v in attribute(attr['TEXCOORD_0'])]
        colors = attribute(attr['COLOR_0'])
        if part == 'oak':
            colors = ((r, wear, b) for (r, _, b), (wear,) in zip(colors, attribute(attr['_TREAD_WEAR']), strict=True))
        vertex_colors = [unreal.LinearColor(r * tint_scale, g * tint_scale, b * tint_scale, 1)
                         for r, g, b in colors]
        target = ROOT + 'SM_' + path.stem + '_' + part
        if unreal.EditorAssetLibrary.does_asset_exist(target):
            require(target)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            positions, indices, vertex_colors, uvs, materials[alternate][part], target)
        if not mesh:
            raise RuntimeError('Cannot build ' + target)
        set_reduced_lods(mesh, ((1, 1), (.6, .3), (.3, .12), (.12, .04)))
        dungeon_lod.apply(mesh)
        save(mesh)
        seen.add(part)
    if seen != set(PARTS.values()):
        raise ValueError('Incomplete bridge module: ' + path.name)


def build():
    require_no_play_session('Importing timber bridges')
    manifest = json.loads((SOURCE / 'provenance.json').read_text())
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Payload mismatch: ' + name)
    textures = {name: texture(SOURCE, ROOT, 'T_' + Path(name).stem.replace('-', '_'), name,
                              normal=name.endswith('-normal.png'))
                for name in ('aged-treads.png', 'aged-treads-normal.png', 'timber-crosscut.png', 'hemp-fibres.png')}
    materials = {False: {}, True: {}}
    for alternate, palette in materials.items():
        for part in PARTS.values():
            if alternate and part in ('iron', 'hemp'):
                palette[part] = materials[False][part]
            else:
                path = ROOT + 'M_bridge_' + part + ('_weathered' if alternate else '')
                palette[part] = promote(shader(part, textures, alternate), path)
    for name in manifest['files']:
        if name.endswith('.glb'):
            import_module(SOURCE / name, materials)


if __name__ == '__main__':
    build()
