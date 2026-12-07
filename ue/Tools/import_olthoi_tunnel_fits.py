"""Fit the authored Olthoi tunnel kit to alternate passage envelopes."""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import import_olthoi_tunnel as tunnel
import import_olthoi_tunnel_floor as floor
from import_cottage_props import save
from import_olthoi_hive import geometry
from material_graph_edit import require_no_play_session


def slope(x, y, z):
    # The straight carrier scales the arm's [302,500] cm span to 200 cm.
    # Each bay loses 120 cm, with vertical end rings at every joint.
    return x, y, z - (y - 302.) * 120. / 198.


def compact(x, y, z):
    # Same portal sectors as AcOlthoiCompactJunction::Point, which seats the
    # veins and light organs on the saved surfaces. End rings keep their width.
    outer, inner = 433.5, 266.67
    h = max(0., min(375., z))
    if h <= 210.:
        width = 230. + (266.667 - 230.) * h / 210.
    elif h <= 310.:
        width = 266.667 + (230.29 - 266.667) * (h - 210.) / 100.
    else:
        width = 230.29 + (145. - 230.29) * (h - 310.) / 65.
    if y * outer <= abs(x) * width:
        return x * inner / outer, y, z
    if abs(x) * outer <= y * width:
        return x, y * inner / outer, z
    total = (abs(x) + y) * (inner + width) / (outer + width)
    delta = (abs(x) - y) * (inner - width) / (outer - width)
    return math.copysign(.5 * (total + delta), x), .5 * (total - delta), z


def diagonal_level(level, part, bays):
    # Map each cross section between the X and Y portal rings. The outer wall
    # has a longer run and needs more ribs than the inner wall.
    result = {key: [] for key in ('vertices', 'triangles', 'colors', 'uvs')}
    wall = part in ('left', 'right')
    if wall:
        length = math.sqrt(2.) * (500. + (-266.67 if part == 'left' else 266.67))
    for bay in range(bays):
        offset = len(result['vertices'])
        for x, y, z in level['vertices']:
            t = (bay + (y - 302.) / 198.) / bays
            result['vertices'].append(((1. - t) * x - t * 500., (t - 1.) * 500. + t * x, z))
        result['triangles'].extend(offset + i for i in level['triangles'])
        result['colors'].extend(level['colors'])
        if wall:
            station = bay if part == 'left' else bays - 1 - bay
            result['uvs'].extend(((station + u) * length / (198. * bays), v) for u, v in level['uvs'])
        else:
            result['uvs'].extend(level['uvs'])
    return result


def save_piece(name, role, levels):
    repeat = {'wall': 60, 'bed': 132, 'roof': 4, 'floor': 160}[role]
    material = unreal.load_asset(tunnel.ROOT + 'M_' + role)
    if not material:
        raise RuntimeError('Missing tunnel finish ' + role)
    mesh = geometry(name, levels, material, None, root=tunnel.ROOT, projected_repeat_centimeters=repeat)
    if role == 'floor':
        floor.finish_floor_mesh(mesh)
    print('TUNNEL_FIT_SAVED', mesh.get_name(), mesh.get_num_lods(), flush=True)
    return mesh


def build_family(source, family, fit=None):
    architecture, floors = tunnel.payload(), floor.payload()['profiles']

    def fitted(part, role, levels):
        first = 0
        if fit is None:
            bays = 2 if part == 'left' else 4
            # Keep all the ribs but fit each combined surface in the tunnel mesh
            # budget. Use the finest authored level that fits the full run.
            first = next(i for i, level in enumerate(levels) if len(level['vertices']) * bays <= 20000
                         and len(level['triangles']) * bays <= 150000)
            levels = [diagonal_level(levels[min(first + i, 3)], part, bays) for i in range(4)]
        else:
            for level in levels:
                level['vertices'] = [fit(*point) for point in level['vertices']]
        mesh = save_piece(family + '_' + part, role, levels)
        if first:
            editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
            for lod in range(4 - first, 4):
                reduction = editor.get_lod_reduction_settings(mesh, lod)
                reduction.base_lod_model = lod
                reduction.percent_triangles = .5 ** (first + lod - 3)
                reduction.silhouette_importance = unreal.MeshFeatureImportance.HIGHEST
                reduction.vertex_color_importance = unreal.MeshFeatureImportance.HIGHEST
                editor.set_lod_reduction_settings(mesh, lod, reduction)
            save(mesh)

    for piece in architecture[source]:
        levels = json.loads((tunnel.SOURCE / 'Meshes' / (piece['name'] + '.json')).read_bytes())['levels']
        if piece['role'] == 'bed':
            levels = [tunnel.split_roof_caps(level) for level in levels]
        fitted(piece['part'], piece['role'], levels)
    for part in floors[source]:
        levels = json.loads((floor.SOURCE / (source + '_' + part + '.mesh.json')).read_bytes())
        fitted('floor_' + part, 'floor', levels)


def build_diagonal():
    require_no_play_session('Build the diagonal tunnel pieces')
    build_family('arm_y', 'diagonal')


def build():
    require_no_play_session('Build the fitted tunnel pieces')
    build_family('arm_y', 'slope_y', slope)
    build_family('junction', 'compact_junction', compact)
    build_diagonal()
    print('TUNNEL_FITS_READY')


if __name__ == '__main__':
    build()
