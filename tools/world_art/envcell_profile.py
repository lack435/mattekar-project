"""Print the scalar profile of installed dungeon cells as C++ initialisers for a fitted kit.

    python -m tools.world_art.envcell_profile room_shell=0x019E0114 room_roof=0x019E0115

A fitted dungeon kit (ADR 0010 domain code under AcDungeonDressing) recognises a cell by
its whole analytic shell, never by its shape id: every planar face's actual finish, plane
and area, the shell's bounds and its openings. This reads those measurements from the
player's own exports (landblock_envcells.bin and landblock_envcell_portals.bin under
ue/Content/AcAssets) and prints them in the form AcEnvCellProfile::FProfile takes. The
numbers are fit measurements only; no native mesh, UV or texture data is read or printed.
"""
import argparse
import struct
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
DEFAULT_ASSETS = REPO / "ue" / "Content" / "AcAssets"
# AcEnvCellProfile::Matches takes a patch for a face within these of its normal and plane distance.
NORMAL_TOLERANCE = .0001
DISTANCE_TOLERANCE = .001


def read_cells(data: bytes) -> dict[int, tuple[int, tuple[int, ...]]]:
    """Full cell id -> (shape key, actual surface ids) from ACEC v5."""
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACEC" or version != 5:
        raise ValueError("not an ACEC v5 EnvCell export")
    cells = {}
    for block in range(count):
        word, size, offset, _ = struct.unpack_from("<HIQB", data, 12 + 15 * block)
        for _ in range(size):
            index, shape = struct.unpack_from("<HI", data, offset)
            statics, visible = struct.unpack_from("<HH", data, offset + 34)
            offset += 39 + 40 * statics + 2 * visible
            surfaces = struct.unpack_from("<H", data, offset)[0]
            cells[(word << 16) | index] = (shape, struct.unpack_from(f"<{surfaces}I", data, offset + 2))
            offset += 2 + 4 * surfaces
    return cells


def read_cell_frames(data: bytes, wanted) -> dict[int, tuple[tuple[float, ...], tuple[float, ...]]]:
    """Full cell id -> (landblock-local position, rotation w x y z) from ACEC v5, for the wanted cells."""
    magic, version, count = struct.unpack_from("<4sII", data)
    if magic != b"ACEC" or version != 5:
        raise ValueError("not an ACEC v5 EnvCell export")
    wanted = set(wanted)
    words = {cell >> 16 for cell in wanted}
    frames = {}
    for block in range(count):
        word, size, offset, _ = struct.unpack_from("<HIQB", data, 12 + 15 * block)
        if word not in words:
            continue
        for _ in range(size):
            index = struct.unpack_from("<H", data, offset)[0]
            values = struct.unpack_from("<7f", data, offset + 6)
            if (word << 16) | index in wanted:
                frames[(word << 16) | index] = (values[:3], values[3:])
            statics, visible = struct.unpack_from("<HH", data, offset + 34)
            offset += 39 + 40 * statics + 2 * visible
            offset += 2 + 4 * struct.unpack_from("<H", data, offset)[0]
    return frames


def read_portals(data: bytes, *, include_neighbors=False):
    """(shape key -> {polygon id: (min, max)}, shape key -> patches, full cell id -> polygon ids) from ACEP v5
    or v6 (v6 follows each polygon's box with its plane, which these tools do not use).

    A patch is (surface slot, inward normal, plane distance, outline points), AC metres.
    With include_neighbors, each opening is (polygon id, full neighboring cell id)."""
    magic, version, shapes, blocks = struct.unpack_from("<4sIII", data)
    if magic != b"ACEP" or version not in (5, 6):
        raise ValueError("not an ACEP v5 or v6 portal export")
    polygon_bytes = 26 if version == 5 else 42
    cursor = 16
    boxes, patches = {}, {}
    for _ in range(shapes):
        shape, polygons = struct.unpack_from("<IH", data, cursor)
        cursor += 6
        boxes[shape] = {}
        for _ in range(polygons):
            polygon, *box = struct.unpack_from("<H6f", data, cursor)
            boxes[shape][polygon] = (tuple(box[:3]), tuple(box[3:]))
            cursor += polygon_bytes
        arch = data[cursor]
        cursor += 1
        if arch:
            cursor += 34
            for _ in range(2):
                cursor += 1 + 2 * data[cursor]
        regions = data[cursor]
        cursor += 1
        for _ in range(regions):
            cursor += 8 + 8 * data[cursor + 7]
        cursor += 1
        cursor += 1 + 2 * data[cursor]
        cursor += 1 + 2 * data[cursor]
        count = struct.unpack_from("<H", data, cursor)[0]
        cursor += 2
        patches[shape] = []
        for _ in range(count):
            slot, nx, ny, nz, distance, points = struct.unpack_from("<H4fB", data, cursor)
            cursor += 19
            outline = [struct.unpack_from("<2f", data, cursor + 8 * point) for point in range(points)]
            cursor += 8 * points
            patches[shape].append((slot, (nx, ny, nz), distance, outline))
    openings = {}
    for block in range(blocks):
        word, count, offset = struct.unpack_from("<HIQ", data, cursor + 14 * block)
        for _ in range(count):
            index, portals = struct.unpack_from("<HB", data, offset)
            connections = [struct.unpack_from("<HH", data, offset + 3 + 4 * portal) for portal in range(portals)]
            openings[(word << 16) | index] = ([(polygon,(word << 16) | other) for polygon,other in connections]
                                              if include_neighbors else [polygon for polygon,_ in connections])
            offset += 3 + 4 * portals
    return boxes, patches, openings


def along(normal):
    """The patch frame's U axis, as datpipe's EnvCellPatches.Along and AcEnvCellPatch::Along have it."""
    x, y, z = normal
    if abs(z) > .999:
        u = (1 - x * x, -y * x, -z * x)
    else:
        u = (-y, x, 0.)
    length = sum(c * c for c in u) ** .5
    return tuple(c / length for c in u)


def profile(shape_patches, surfaces, shape_boxes, polygons):
    """(bounds low, bounds high, faces, openings): faces are (finish, normal, distance, area) summed
    over the patches on one plane with one finish; bounds are in the shell's own frame, y negated."""
    faces: list[list] = []
    low, high = [float("inf")] * 3, [float("-inf")] * 3
    for slot, normal, distance, outline in shape_patches:
        u = along(normal)
        v = (normal[1] * u[2] - normal[2] * u[1], normal[2] * u[0] - normal[0] * u[2], normal[0] * u[1] - normal[1] * u[0])
        area = 0.
        for index, (a, b) in enumerate(outline):
            c, d = outline[(index + 1) % len(outline)]
            area += (a * d - b * c) * .5
            point = [normal[axis] * distance + u[axis] * a + v[axis] * b for axis in range(3)]
            point[1] = -point[1]
            low = [min(low[axis], point[axis]) for axis in range(3)]
            high = [max(high[axis], point[axis]) for axis in range(3)]
        for face in faces:
            apart = max(max(abs(a - b) for a, b in zip(face[1], normal)) / NORMAL_TOLERANCE,
                        abs(face[2] - distance) / DISTANCE_TOLERANCE)
            if face[0] == surfaces[slot] and apart < .5:
                face[3] += area
                break
            if face[0] == surfaces[slot] and apart < 1.5:
                raise ValueError("two faces of one finish lie too close for the matcher to tell apart")
        else:
            faces.append([surfaces[slot], normal, distance, area])
    openings = [shape_boxes[polygon] for polygon in polygons if polygon in shape_boxes]
    return low, high, [tuple(face) for face in faces], openings


def number(value: float) -> str:
    text = f"{value:.8f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def vector(values) -> str:
    return "FVector(" + ",".join(number(v) for v in values) + ")"


def initialiser(name: str, low, high, faces, openings) -> str:
    lines = [f'\t{{TEXT("{name}"),FBox({vector(low)},{vector(high)}),']
    rows = [f"{{0x{finish:08X},{vector(normal)},{number(distance)},{number(area)}}}" for finish, normal, distance, area in faces]
    lines.append("\t\t{" + ",\n\t\t ".join(rows) + "},")
    lines.append("\t\t{" + ",".join(f"FBox({vector(a)},{vector(b)})" for a, b in openings) + "}},")
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("cells", nargs="+", help="name=0xLLLLCCCC, one per profile")
    parser.add_argument("--assets", type=Path, default=DEFAULT_ASSETS, help="runtime placement exports")
    args = parser.parse_args()
    cells = read_cells((args.assets / "landblock_envcells.bin").read_bytes())
    boxes, patches, openings = read_portals((args.assets / "landblock_envcell_portals.bin").read_bytes())
    for item in args.cells:
        name, _, cell = item.partition("=")
        shape, surfaces = cells[int(cell, 16)]
        print(initialiser(name, *profile(patches[shape], surfaces, boxes[shape], openings.get(int(cell, 16), []))))


if __name__ == "__main__":
    main()
