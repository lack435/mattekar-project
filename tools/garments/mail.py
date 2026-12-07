"""Mark where a worn payload is mail (ADR 0056, #4485): its mail.png, which the shared PBR master reads as MailMask
and draws interlocked rings over (ue/Tools/build_creature_pilot_material.py). Armour concepts and Meshy models keep
mail as a plain panel; this tells the material which panel.

`mask` takes the triangles whose centre lies in any --box (min and max on x, y and z, in the payload's own frame and
centimetres: a piece's GfxObj frame, a garment's rest pose), paints their UV footprint white, grows it a few texels
over seams, and writes mail.png beside the payload's maps. An item-format payload (a piece) writes one per level,
since each level has its own unwrap; a garment's coarse level reuses the detail maps and so the detail mask. `bounds`
prints the payload's extent to choose boxes from; `clear` removes the masks. Run `ac.WornReload` to see a change.

    py -m tools.garments.mail bounds --payload out/worn-clothing/payload/celdon-girth-r2
    py -m tools.garments.mail mask --payload out/worn-clothing/payload/celdon-girth-r2 --box -25,25,-20,20,-12,-2
    py -m tools.garments.mail clear --payload out/worn-clothing/payload/celdon-girth-r2
"""
import argparse
import json
import struct
import sys
import zlib
from pathlib import Path

MASK = 'mail.png'
ITEM_FORMAT = 'mattekar-authored-item-'
# Vertex row layouts: (x, y, z) at 0-2 in both; the UV at 6-7 (item) or 10-11 (creature-format garment).
ITEM_UV, CREATURE_UV = 6, 10
GROW = 3


def levels(payload):
    """(directory, vertices, indices, uv column) for each level of the payload that has its own maps."""
    payload = Path(payload)
    mesh = json.loads((payload / 'mesh.json').read_text(encoding='utf-8'))
    if str(mesh.get('format', '')).startswith(ITEM_FORMAT):
        return [(payload if lod == 0 else payload / f'lod{lod}', level['vertices'], level['indices'], ITEM_UV)
                for lod, level in enumerate(mesh['lods'])]
    return [(payload, mesh['vertices'], mesh['indices'], CREATURE_UV)]


def bounds(payload):
    """Each level's extent: ((min x, max x), (min y, max y), (min z, max z))."""
    return [tuple((min(v[axis] for v in vertices), max(v[axis] for v in vertices)) for axis in range(3))
            for _, vertices, _, _ in levels(payload)]


def selected(vertices, indices, boxes):
    """The triangles (as index triples) whose centre lies in any box (x0, x1, y0, y1, z0, z1)."""
    chosen = []
    for corner in range(0, len(indices) - 2, 3):
        triangle = indices[corner:corner + 3]
        centre = [sum(vertices[i][axis] for i in triangle) / 3 for axis in range(3)]
        if any(all(box[2 * axis] <= centre[axis] <= box[2 * axis + 1] for axis in range(3)) for box in boxes):
            chosen.append(triangle)
    return chosen


def rasterise(vertices, triangles, uv, size):
    """A size x size coverage grid (row-major, 1 covered) of the triangles' UV footprint, grown GROW texels."""
    grid = bytearray(size * size)
    for triangle in triangles:
        points = [(vertices[i][uv] * size, vertices[i][uv + 1] * size) for i in triangle]
        (ax, ay), (bx, by), (cx, cy) = points
        area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
        x0, x1 = max(int(min(ax, bx, cx)), 0), min(int(max(ax, bx, cx)) + 1, size - 1)
        y0, y1 = max(int(min(ay, by, cy)), 0), min(int(max(ay, by, cy)) + 1, size - 1)
        if abs(area) < 1e-9:
            for x, y in points:
                if 0 <= int(x) < size and 0 <= int(y) < size:
                    grid[int(y) * size + int(x)] = 1
            continue
        for y in range(y0, y1 + 1):
            py = y + 0.5
            for x in range(x0, x1 + 1):
                px = x + 0.5
                w0 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / area
                w1 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / area
                if w0 >= -1e-6 and w1 >= -1e-6 and 1 - w0 - w1 >= -1e-6:
                    grid[y * size + x] = 1
    for _ in range(GROW):
        grown = bytearray(grid)
        for y in range(size):
            row = y * size
            for x in range(size):
                if not grid[row + x] and ((x > 0 and grid[row + x - 1]) or (x + 1 < size and grid[row + x + 1]) or
                                          (y > 0 and grid[row - size + x]) or (y + 1 < size and grid[row + size + x])):
                    grown[row + x] = 1
        grid = grown
    return grid


def png(grid, size):
    """An 8-bit greyscale PNG of a coverage grid (255 covered)."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = b''.join(b'\x00' + bytes(255 if value else 0 for value in grid[y * size:(y + 1) * size]) for y in range(size))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', size, size, 8, 0, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def mask(payload, boxes, size=1024):
    """Write each level's mail.png; returns [(path, triangles marked, texels covered)]."""
    written = []
    for directory, vertices, indices, uv in levels(payload):
        triangles = selected(vertices, indices, boxes)
        if not triangles:
            raise ValueError(f'no triangle of {directory} has its centre in the boxes: see `bounds`')
        grid = rasterise(vertices, triangles, uv, size)
        directory.mkdir(parents=True, exist_ok=True)
        (directory / MASK).write_bytes(png(grid, size))
        written.append(((directory / MASK).as_posix(), len(triangles), sum(grid)))
    return written


def clear(payload):
    removed = [path for path in Path(payload).glob(f'**/{MASK}') if path.is_file()]
    for path in removed:
        path.unlink()
    return [path.as_posix() for path in removed]


def _box(text):
    values = [float(value) for value in text.split(',')]
    if len(values) != 6 or any(values[2 * axis] > values[2 * axis + 1] for axis in range(3)):
        raise argparse.ArgumentTypeError('a box is x0,x1,y0,y1,z0,z1 with each min at most its max')
    return values


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=['bounds', 'mask', 'clear'])
    parser.add_argument('--payload', type=Path, required=True)
    parser.add_argument('--box', type=_box, action='append', default=[])
    parser.add_argument('--size', type=int, default=1024, help='mask edge in texels')
    args = parser.parse_args(argv)
    try:
        if args.command == 'bounds':
            print(json.dumps(bounds(args.payload)))
        elif args.command == 'mask':
            if not args.box:
                parser.error('mask needs at least one --box')
            print(json.dumps(mask(args.payload, args.box, args.size)))
        else:
            print(json.dumps({'removed': clear(args.payload)}))
    except (OSError, ValueError, KeyError) as error:
        print(f'garment mail: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
