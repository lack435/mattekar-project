"""Measure an authored GLB LOD chain before it reaches the engine.

    py -m tools.lod.glb_chain <base> [--screens 1,.45,.22,.10] [--budget-px 2] [--json out.json]

<base> names the chain without extension: <base>.glb is LOD0 and <base>-lod1.glb, -lod2 ...
follow, the layout art-lab exports and ue/SourceArt keep. Screen sizes come from --screens,
else from <base>.provenance.json (lod.screen_sizes). Prints each swap: where it happens now,
how far the surface moves there at 4K, the pixels that flip on its silhouette, and where the
pixel budget would put it (docs/lod-audit.md).
"""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
from tools.lod import metrics  # noqa: E402
from tools.lod.audit import changed_text, coverage_text  # noqa: E402
from ue.Tools.manifest_io import write_json_atomic  # noqa: E402

COMPONENTS = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}
WIDTHS = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def _chunks(data):
    offset = 12
    document, binary = None, b''
    while offset + 8 <= len(data):
        length, kind = np.frombuffer(data, dtype='<u4', count=2, offset=offset)
        chunk = data[offset + 8:offset + 8 + int(length)]
        if kind == 0x4E4F534A:
            document = json.loads(chunk)
        elif kind == 0x004E4942:
            binary = chunk
        offset += 8 + int(length)
    if document is None:
        raise ValueError('not a GLB file')
    return document, binary


def _accessor(document, binary, index):
    accessor = document['accessors'][index]
    view = document['bufferViews'][accessor['bufferView']]
    dtype = np.dtype(COMPONENTS[accessor['componentType']]).newbyteorder('<')
    width = WIDTHS[accessor['type']]
    start = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
    stride = view.get('byteStride') or dtype.itemsize * width
    rows = np.lib.stride_tricks.as_strided(
        np.frombuffer(binary, dtype=np.uint8, offset=start), shape=(accessor['count'], dtype.itemsize * width),
        strides=(stride, 1))
    return np.frombuffer(rows.copy().tobytes(), dtype=dtype).reshape(accessor['count'], width)


def _local_matrix(node):
    if 'matrix' in node:
        return np.array(node['matrix'], dtype=np.float64).reshape(4, 4).T
    x, y, z, w = node.get('rotation', (0.0, 0.0, 0.0, 1.0))
    rotation = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    matrix = np.eye(4)
    matrix[:3, :3] = rotation * np.array(node.get('scale', (1.0, 1.0, 1.0)))
    matrix[:3, 3] = node.get('translation', (0.0, 0.0, 0.0))
    return matrix


def load_glb(path):
    """A GLB's triangles in Unreal space: centimetres, Z up (glTF is metres, Y up)."""
    document, binary = _chunks(Path(path).read_bytes())
    scene = document['scenes'][document.get('scene', 0)]
    found = []

    def visit(index, parent):
        node = document['nodes'][index]
        world = parent @ _local_matrix(node)
        if 'mesh' in node:
            for primitive in document['meshes'][node['mesh']]['primitives']:
                if primitive.get('mode', 4) != 4:
                    continue
                positions = _accessor(document, binary, primitive['attributes']['POSITION']).astype(np.float64)
                positions = positions @ world[:3, :3].T + world[:3, 3]
                indices = _accessor(document, binary, primitive['indices']).reshape(-1, 3).astype(np.int64)
                found.append(positions[indices])
        for child in node.get('children', ()):
            visit(child, world)

    for root in scene['nodes']:
        visit(root, np.eye(4))
    if not found:
        raise ValueError('%s has no triangles' % path)
    gltf = np.concatenate(found)
    return np.stack((gltf[..., 0], -gltf[..., 2], gltf[..., 1]), axis=-1) * 100.0


def chain_paths(base):
    base = Path(base)
    paths = [base.with_name(base.name + '.glb')]
    level = 1
    while base.with_name('%s-lod%d.glb' % (base.name, level)).is_file():
        paths.append(base.with_name('%s-lod%d.glb' % (base.name, level)))
        level += 1
    missing = [path for path in paths if not path.is_file()]
    if missing:
        raise FileNotFoundError(', '.join(str(path) for path in missing))
    return paths


def provenance_screens(base):
    path = Path(base).with_name(Path(base).name + '.provenance.json')
    if not path.is_file():
        return None
    return (json.loads(path.read_text(encoding='utf-8')).get('lod') or {}).get('screen_sizes')


def measure(base, screens=None, budget_px=metrics.lod_budget.BUDGET_PX, samples=metrics.AUDIT_SAMPLES,
            radius_cm=None):
    paths = chain_paths(base)
    screens = screens or provenance_screens(base)
    if not screens:
        raise ValueError('no screen sizes: pass --screens or keep a provenance lod.screen_sizes beside the chain')
    report = metrics.analyse_chain([load_glb(path) for path in paths], screens, radius_cm=radius_cm,
                                   budget_px=budget_px, samples=samples)
    report.update(chain=[str(path) for path in paths], screen_sizes=list(screens))
    return report


def describe(report):
    lines = ['radius %.0f cm, triangles %s, area vs LOD0 %s' % (
        report['radius_cm'], report['triangles'], [round(ratio * 100) for ratio in report['area_ratio']])]
    def silhouette(value):
        return 'silhouette %s px changed, coverage %s%%' % (changed_text(value), coverage_text(value))

    for swap in report['swaps']:
        where = '%5.1f m' % swap['distance_m']
        lines.append('  LOD%d->LOD%d at %s (%4.1f m on Medium): surface %4.1f px, %s | %.0f px budget: '
                     '%5.1f m, %s' % (
                         swap['level'] - 1, swap['level'], where, swap['medium_m'],
                         swap['move_px'], silhouette(swap['silhouette_now']), report['budget_px'],
                         swap['budget_distance_m'], silhouette(swap['silhouette_at_budget'])))
    return '\n'.join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('base')
    parser.add_argument('--screens', help='comma-separated thresholds, LOD0 first')
    parser.add_argument('--budget-px', type=float, default=metrics.lod_budget.BUDGET_PX)
    parser.add_argument('--radius-cm', type=float,
                        help="the saved mesh's bounds radius when its import adds a bounds extension: every "
                             'copy swaps by it (default: the geometry\'s own, right for an unpadded mesh)')
    parser.add_argument('--json', type=Path, help='also write the report here')
    args = parser.parse_args(argv)
    screens = [float(value) for value in args.screens.split(',')] if args.screens else None
    report = measure(args.base, screens, args.budget_px, radius_cm=args.radius_cm)
    print(describe(report))
    if args.json:
        write_json_atomic(str(args.json), report, indent=1, encoding='utf-8')
    return 0


if __name__ == '__main__':
    sys.exit(main())
