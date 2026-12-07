"""Rebuild a generated item's prong head in Blender (talons.py plans it; pipeline.py's talons stage runs it).

    blender -b -P blender_talons.py -- measure <model.glb> <cut> <retail.gltf> <gem surfaces,comma-separated> [end]
    blender -b -P blender_talons.py -- wedge <in.glb> <out.glb> <count> [cut] [angle] [end]

Each prints one TALONS {json} line. measure compares the generated head with retail's; wedge keeps the
360/count degree wedge of the head around its best prong (beyond the round collar at cut) and copies it count
times about the shaft. A cut of '' measures it; after a wedge the collar is no longer quite round, so later steps
take the wedge's cut. end is wide (default: the prong head is the wider end) or narrow (a spear's talon cap).
"""
import json
import math
import sys
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.items import talons  # noqa: E402


def load(path):
    """The model's one mesh object, transforms applied."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    if len(meshes) > 1:
        bpy.ops.object.select_all(action='DESELECT')
        for o in meshes:
            o.select_set(True)
        bpy.context.view_layer.objects.active = meshes[0]
        bpy.ops.object.join()
    ob = meshes[0]
    ob.data.transform(ob.matrix_world)
    ob.matrix_world = Matrix.Identity(4)
    return ob


def vertices(ob):
    co = np.empty(len(ob.data.vertices) * 3)
    ob.data.vertices.foreach_get('co', co)
    return co.reshape(-1, 3)


def save(ob, bm, path):
    bm.normal_update()
    bm.to_mesh(ob.data)
    bm.free()
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB')


def report(**values):
    print('TALONS ' + json.dumps(values))


def measure(model, cut, retail, gems, narrow=False):
    """The generated and retail heads' profiles, and where retail's gem sits, all in their own shaft frames (the head
    at the narrow end when narrow is set)."""
    ob = load(model)
    points = vertices(ob)
    cut, frame = collar(points, cut, narrow)
    out = {'cut': round(cut, 3), 'best_prong': round(talons.best_prong(frame, points, cut), 1),
           'generated': talons.profile(frame, points)}
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(retail))
    body, crystal = [], []
    weights = [(a, b) for a in np.linspace(0, 1, 24) for b in np.linspace(0, 1, 24) if a + b <= 1]
    for o in bpy.data.objects:
        if o.type != 'MESH':
            continue
        m = np.array(o.matrix_world)
        co = np.array([m[:3, :3] @ np.array(v.co) + m[:3, 3] for v in o.data.vertices])
        for p in o.data.polygons:
            name = o.data.materials[p.material_index].name if o.data.materials else ''
            ring = co[list(p.vertices)]
            for i in range(1, len(ring) - 1):  # dense samples, so a low-poly retail mesh has a profile
                a, b, c = ring[0], ring[i], ring[i + 1]
                samples = [a + s * (b - a) + t * (c - a) for s, t in weights]
                (crystal if any(g.lower() in name.lower() for g in gems) else body).extend(samples)
    body = np.array(body)
    retail_frame = talons.Frame(body, narrow=narrow)
    out['retail'] = talons.profile(retail_frame, body)
    if crystal:
        f, r, _ = retail_frame.cylinder(np.array(crystal))
        out['retail_gem'] = [round(float(f.min()), 3), round(float(f.max()), 3), round(float(r.max()), 3)]
    report(**out)


def wedge(source, target, count, cut=None, angle=None, narrow=False):
    ob = load(source)
    points = vertices(ob)
    cut, frame = collar(points, cut, narrow)
    angle = talons.best_prong(frame, points, cut) if angle is None else angle
    half = 180.0 / count
    centre, axis = Vector(frame.centre), Vector(frame.axis)
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    planes = [(Vector(frame.point(cut, 0, 0)), axis)]
    for edge in (angle - half, angle + half):
        planes.append((centre, axis.cross(Vector(frame.direction(edge))).normalized()))
    for co, normal in planes:
        bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=co, plane_no=normal,
                               dist=1e-6)

    def in_wedge(face):
        f, _, theta = frame.cylinder(np.array([face.calc_center_median()[:]]))
        if f[0] <= cut:
            return None  # shaft, kept
        return bool(abs((theta[0] - angle + 180) % 360 - 180) < half)  # a numpy bool is never 'is False'
    bmesh.ops.delete(bm, geom=[fa for fa in bm.faces if in_wedge(fa) is False], context='FACES')
    piece = [fa for fa in bm.faces if in_wedge(fa)]
    for k in range(1, count):
        copy = bmesh.ops.duplicate(bm, geom=piece)['geom']
        bmesh.ops.rotate(bm, verts=[e for e in copy if isinstance(e, bmesh.types.BMVert)], cent=centre,
                         matrix=Matrix.Rotation(math.radians(360.0 * k / count), 3, axis))
    # Weld the seams: the vertices on a cut plane or on a copy's edge plane.
    edges = [axis.cross(Vector(frame.direction(angle + half + 360.0 * k / count))).normalized() for k in range(count)]
    tolerance = 1e-4 * frame.length
    seam = [v for v in bm.verts if abs((v.co - planes[0][0]).dot(axis)) < tolerance
            or any(abs((v.co - centre).dot(n)) < tolerance for n in edges)]
    before = len(bm.verts)
    bmesh.ops.remove_doubles(bm, verts=seam, dist=0.001 * frame.length)
    report(cut=round(cut, 3), angle=round(angle, 1), count=count, welded=before - len(bm.verts),
           end='narrow' if narrow else 'wide')
    save(ob, bm, target)


def collar(points, cut, narrow=False):
    """The cut (measured when None) and the shaft frame centred on its collar."""
    cut = talons.find_cut(talons.Frame(points, narrow=narrow), points) if cut is None else cut
    return cut, talons.Frame(points, ring=cut, narrow=narrow)


def main():
    argv = sys.argv[sys.argv.index('--') + 1:]
    op = argv[0]
    if op == 'measure':
        measure(argv[1], float(argv[2]) if argv[2] else None, argv[3], [g for g in argv[4].split(',') if g],
                argv[5:6] == ['narrow'])
    elif op == 'wedge':
        extra = [float(a) if a else None for a in argv[4:6]] + [None, None]
        wedge(argv[1], argv[2], int(argv[3]), extra[0], extra[1], argv[6:7] == ['narrow'])
    else:
        raise SystemExit(f'unknown op {op}')


main()
