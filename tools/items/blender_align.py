# Align a generated item mesh onto its retail mesh, in the retail Setup's own frame, so the client's
# placement and attachment frames seat it exactly where the retail item sat.
#   blender -b --factory-startup -P align.py -- <retail.gltf> <generated.glb> <run_dir> [wield|blade|axe|prop|upright|worn]
#       [detail_budget] [budget] [roll_degrees] [corner_degrees] [gem_surfaces] [part_fit]
#       [brightness_strength] [roughness_scale] [surface=strength,...] [gem_scale] [surface=metallic,...]
#       [gem_offset x,y,z] [spin_degrees] [gem_in_setting] [surface=darken,...] [detail_map]
# Steps: PCA-orient the generated mesh onto the retail principal axes, try the 8 sign flips, scale the long
# axis to the retail length exactly (wield) or to the retail extent (prop), then refine translation by
# nearest-point fitting to area-sampled retail surface points. Then two LODs, each decimated from the full
# mesh with its own fresh unwrap and the full mesh's maps baked onto it (blender_bake.py): the detail LOD the
# game shows up close (<run_dir>/aligned.glb, maps in baked/) and the budget LOD it shows everywhere else
# (aligned-lod1.glb, baked-lod1/). A blade is a wielded item whose blade is rebuilt clean (blade_rebuild.py)
# and joined to the decimated hilt; the generated mesh stays whole as the bake source. An axe is a wielded item
# whose head is rebuilt the same way beside its socket. gem_surfaces (comma-separated surface ids) names the
# retail crystals the fit adds as clean faceted gems (gems.py) instead of taking Meshy's; each gem's faces carry a
# material named 'gem 0x<surface>' in the GLB, so the payload records them for the recolour. An id:N entry takes
# only piece N of a surface the crystal shares with other parts; that gem stays untagged. part_fit (1) fits each
# separate generated part to the retail parts it replaces along the item's length, so a floating part keeps the
# retail gap. brightness_strength is how far the bake darkens parts brighter than retail (0.5 halfway, 1 to
# Classic's brightness), and a surface=strength list overrides it for single retail surfaces; roughness_scale
# multiplies the baked roughness (below 1 for glossy stone). gem_scale shrinks each gem about its centre so it
# floats clear of a generated setting bulkier than retail's; Meshy's faces are cleared only inside the smaller gem.
# A surface=metallic list sets the baked metallic of the parts nearest those retail surfaces (stone Meshy painted
# metallic, near-black in game), and a surface=factor list multiplies those parts' baked base colour (stone that
# reads near white once it is no longer metallic, which the brightness match leaves when it is near retail's). gem_offset (metres, the retail frame) moves every gem from the retail crystal's
# place, for a generated setting that sits off it (a talon cage off-centre, blades reaching further than retail's).
# Reports fit metrics as JSON.
import bpy
import bmesh
import json
import math
import os
import random
import sys
import numpy as np
from mathutils import Matrix, Vector
from mathutils.kdtree import KDTree

argv = sys.argv[sys.argv.index('--') + 1:]
retail_path, generated_path, run_dir = argv[:3]
kind = argv[3] if len(argv) > 3 else 'wield'
detail_budget = int(argv[4]) if len(argv) > 4 else 12000
budget = int(argv[5]) if len(argv) > 5 else 3000
roll_degrees = float(argv[6]) if len(argv) > 6 else 0.0
corner_degrees = float(argv[7]) if len(argv) > 7 else 12.0
# A gem spec is a surface id (every crystal on that surface) or id:N (piece N of a surface the crystal shares).
gem_specs = [(f'surface_0x{int(s.split(":")[0], 16):08X}', int(s.split(':')[1]) if ':' in s else None)
             for s in argv[8].split(',') if s] if len(argv) > 8 else []
# Surfaces that are all crystal: the recolour and the brightness match leave these to their gems.
gem_surfaces = [surface for surface, piece in gem_specs if piece is None]
part_fit = len(argv) > 9 and argv[9] == '1'
brightness_strength = float(argv[10]) if len(argv) > 10 else 0.5
roughness_scale = float(argv[11]) if len(argv) > 11 else 1.0
surface_strength = {f'surface_0x{int(s, 16):08X}': float(v)
                    for s, v in (pair.split('=') for pair in argv[12].split(',') if pair)} if len(argv) > 12 else {}
gem_scale = float(argv[13]) if len(argv) > 13 else 1.0
surface_metallic = {f'surface_0x{int(s, 16):08X}': float(v)
                    for s, v in (pair.split('=') for pair in argv[14].split(',') if pair)} if len(argv) > 14 else {}
# (triangle budget, map size, GLB, maps directory) per LOD, detail first.
gem_offset = np.array([float(v) for v in argv[15].split(',')]) if len(argv) > 15 and argv[15] else np.zeros(3)
spin_degrees = float(argv[16]) if len(argv) > 16 else 0.0
gem_in_setting = len(argv) > 17 and argv[17] == '1'
surface_darken = {f'surface_0x{int(s, 16):08X}': float(v)
                  for s, v in (pair.split('=') for pair in argv[18].split(',') if pair)} if len(argv) > 18 else {}
# The detail LOD's map edge: 1024 by default; a large prop seen up close takes more (the 1.2 m gatestone smeared
# at 1024, where Meshy painted 4096).
detail_map = int(argv[19]) if len(argv) > 19 and argv[19] else 1024
LODS = ((detail_budget, detail_map, 'aligned.glb', 'baked'), (budget, 512, 'aligned-lod1.glb', 'baked-lod1'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import blender_bake  # noqa: E402

bpy.ops.wm.read_factory_settings(use_empty=True)


def import_joined(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    meshes = [o for o in bpy.data.objects if o not in before and o.type == 'MESH']
    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    ob = bpy.context.view_layer.objects.active
    for o in [o for o in bpy.data.objects if o not in before and o != ob]:
        bpy.data.objects.remove(o)
    ob.select_set(True)
    bpy.ops.object.parent_clear(type='CLEAR_KEEP_TRANSFORM')
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    return ob


def surface_samples(ob, count=6000, seed=1):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    tris = [[v.co.copy() for v in f.verts] for f in bm.faces]
    bm.free()
    areas = [((b - a).cross(c - a)).length * 0.5 for a, b, c in tris]
    total = sum(areas) or 1.0
    rng = random.Random(seed)
    points = []
    for (a, b, c), area in zip(tris, areas):
        for _ in range(max(1, round(count * area / total))):
            u, v = rng.random(), rng.random()
            if u + v > 1:
                u, v = 1 - u, 1 - v
            points.append(a + (b - a) * u + (c - a) * v)
    return points


def pca(points):
    n = len(points)
    mean = sum(points, Vector()) / n
    cov = [[0.0] * 3 for _ in range(3)]
    for p in points:
        d = p - mean
        for i in range(3):
            for j in range(3):
                cov[i][j] += d[i] * d[j] / n
    # power iteration with deflation: three principal axes, largest variance first
    axes = []
    m = Matrix(cov)
    for _ in range(3):
        v = Vector((1.0, 0.7, 0.3))
        for _ in range(200):
            for a in axes:
                v -= a * v.dot(a)
            v = (m @ v)
            if v.length < 1e-12:
                v = Vector((0, 0, 1))
                break
            v.normalize()
        axes.append(v)
    return mean, axes


def kd(points):
    tree = KDTree(len(points))
    for i, p in enumerate(points):
        tree.insert(p, i)
    tree.balance()
    return tree


def chamfer(a_points, a_tree, b_points, b_tree):
    ab = sum(b_tree.find(p)[2] for p in a_points) / len(a_points)
    ba = sum(a_tree.find(p)[2] for p in b_points) / len(b_points)
    return ab, ba


retail = import_joined(retail_path)
generated = import_joined(generated_path)


def gem_selection(specs):
    """[(retail polygon indices, triangles, surface id, closing triangles)]: each retail crystal the fit replaces
    with a gem. A spec with a piece picks one crystal out of a surface it shares with other parts (the Taulandoi's
    claw, collar and crystal share one texture); that gem's surface id is 0, so the payload leaves it untagged and the
    recolour treats it like any other texel, while the rest of its surface keeps its own range. Closing triangles are
    another surface's faces that close an open crystal (gems.closing_triangles); their polygons count as the crystal's,
    so the alignment leaves them out and the gem bakes their colour. So do the faces inside the crystal's bounds that
    connect to them (gems.enclosed_triangles), though the gem is built without them. In a generated setting
    (gem_in_setting) they stay in the returned polygons, out of the part fit, but the gem bakes its colour from the
    crystal's own polygons alone (gem_colour_faces)."""
    import gems
    mesh = retail.data
    mesh.calc_loop_triangles()
    names = [m.name.split('.')[0] if m else '' for m in mesh.materials]
    every = np.array([[tuple(mesh.vertices[v].co) for v in t.vertices] for t in mesh.loop_triangles])
    out = []
    for surface, piece in specs:
        indices = {i for i, name in enumerate(names) if name == surface}
        if not indices:
            raise SystemExit(f'the retail Setup has no surface {surface}')
        loops = [t for t in mesh.loop_triangles if t.material_index in indices]
        triangles = np.array([[tuple(mesh.vertices[v].co) for v in t.vertices] for t in loops])
        groups = gems.crystal_groups(triangles)
        surface_id = int(surface.split('_')[1], 16)
        if piece is not None:
            if not 0 <= piece < len(groups):
                listing = '; '.join(
                    f'{k}: {len(group)} triangles, {np.ptp(triangles[group].reshape(-1, 3), axis=0).max():.3f} m, '
                    f'{"open" if gems.is_open(triangles[group]) else "closed"}' for k, group in enumerate(groups))
                raise SystemExit(f'{surface} has no piece {piece}; its pieces are {listing}')
            groups, surface_id = [groups[piece]], 0
        for group in groups:
            polygons = {loops[i].polygon_index for i in group}
            rest = [i for i, t in enumerate(mesh.loop_triangles) if t.polygon_index not in polygons]
            local = gems.closing_triangles(triangles[group], every[rest])
            closing = [rest[i] for i in local]
            surfaces = [mesh.loop_triangles[i].material_index for i in rest]
            enclosed = [rest[i] for i in gems.enclosed_triangles(triangles[group], every[rest], local, surfaces)]
            # With a generated setting the closing faces (the Noble Sceptre's gold strips, painted on the crystal)
            # still shape the gem and stay out of the part fit, but are no colour source, or the gem would draw
            # retail's setting inside the generated one.
            gem_colour_faces.append(set(polygons))
            polygons |= {mesh.loop_triangles[i].polygon_index for i in closing + enclosed}
            out.append((polygons, triangles[group], surface_id, every[closing]))
    return out


# Each selected crystal's own polygons, without the faces that close it: the colour source of a gem in a generated
# setting (gem_in_setting), in gem_selection's order.
gem_colour_faces = []


def without_faces(ob, faces):
    """A copy of ob without the polygons whose indices are in faces."""
    copy = ob.copy()
    copy.data = ob.data.copy()
    bpy.context.scene.collection.objects.link(copy)
    bm = bmesh.new()
    bm.from_mesh(copy.data)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index in faces], context='FACES')
    bm.to_mesh(copy.data)
    bm.free()
    return copy


gem_crystals = gem_selection(gem_specs) if gem_specs else []
gem_faces = set().union(*(faces for faces, _, _, _ in gem_crystals))
# The generated mesh is aligned to the retail item without the crystals the fit will add as gems: it was generated
# without them, and scaling it to a length that includes a crystal at one end would stretch it into the gem's place.
# The exception is a setting generated empty that still reaches round its crystal (the Noble Sceptre's strip cage):
# without the crystal the rest of the item is shorter than the generated one, so it fitted squeezed and end over end.
retail_points = surface_samples(without_faces(retail, gem_faces) if gem_faces and not gem_in_setting else retail)
retail_tree = kd(retail_points)
r_mean, r_axes = pca(retail_points)
g_points0 = surface_samples(generated, 4000, 2)
g_mean, g_axes = pca(g_points0)


def extent_along(points, mean, axis):
    values = [(p - mean).dot(axis) for p in points]
    return min(values), max(values)


r_lo, r_hi = extent_along(retail_points, r_mean, r_axes[0])

# Candidates: the generated long axis (or, when the two largest extents are close, as on a crossbow whose bow and
# stock are about equally long, the second axis) maps onto the retail long axis, in each direction. Either short
# axis may map onto the retail second axis: a plank whose generated section is nearly square (its nails no longer
# set its width) otherwise lands turned a quarter turn about its length. The generated third axis may also map onto
# the retail long axis: on a squat item the extents are close and their order can differ between the two (the
# Buadren drum's axis is its shortest generated axis but retail's longest), which otherwise left it tilted 45 deg.
# The scale makes the mapped axis span the retail length; the chamfer picks the candidate.
def place_candidate(rot, candidate_scale):
    """(chamfer score, offset) of the generated mesh turned by rot and scaled, centred on the retail long-axis span
    and slid onto the retail surface by nearest-point means."""
    pts = [r_mean + rot @ ((p - g_mean) * candidate_scale) for p in g_points0]
    # centre on the retail long-axis span, then refine translation by nearest-point means. The span, not
    # the centroid: a leaf blade or axe head pulls the centroid along the axis, and nearest-point means
    # barely slide a thin item along its own length, so an off-centre start can make the reversed flip
    # score better.
    along = [(p - r_mean).dot(r_axes[0]) for p in pts]
    offset = r_axes[0] * ((r_lo + r_hi) - (min(along) + max(along))) * 0.5
    for _ in range(12):
        moved = [p + offset for p in pts]
        delta = sum((retail_points[retail_tree.find(p)[1]] - p for p in moved), Vector()) / len(moved)
        offset += delta
        if delta.length < 1e-5:
            break
    moved = [p + offset for p in pts]
    return chamfer(moved, kd(moved), retail_points, retail_tree), offset


best = None
# An upright prop (a mug, a bottle, a loaf on its base) is generated standing as it is drawn, and stands that way
# in the world: only turns about the vertical are tried, so it cannot land on its side or upside down (the ewer
# did, under the free search). A prop drawn in another pose than retail's (grapes hanging, lying in retail) uses
# 'prop'. The scale makes its span along the retail long axis match retail's.
# A worn piece (ADR 0056, tools/garments/piece.py) is generated standing and facing front, as it is worn, and the
# part frame of a human body is the body's own frame turned about the vertical: its orientation is known, not
# searched (a near-symmetric hip piece scores alike turned a quarter, and the free search chose that). Only the yaw
# given by --roll (the part frame's facing) is tried.
if kind in ('upright', 'worn'):
    for yaw in (range(0, 360, 10) if kind == 'upright' else (0,)):
        rot = Matrix.Rotation(math.radians(yaw), 3, 'Z')
        g_lo, g_hi = extent_along([rot @ (p - g_mean) for p in g_points0], Vector(), r_axes[0])
        candidate_scale = (r_hi - r_lo) / max(1e-9, g_hi - g_lo)
        score, offset = place_candidate(rot, candidate_scale)
        if best is None or sum(score) < sum(best[0]):
            best = (score, rot, offset, candidate_scale)
for first, second in ((0, 1), (1, 0), (0, 2), (2, 0), (2, 1)) if kind not in ('upright', 'worn') else ():
    third = 3 - first - second
    g_lo, g_hi = extent_along(g_points0, g_mean, g_axes[first])
    candidate_scale = (r_hi - r_lo) / max(1e-9, g_hi - g_lo)
    for sx in (1, -1):
        for sy in (1, -1):
            src = Matrix((g_axes[first] * sx, g_axes[second] * sy, g_axes[third]))  # rows: generated axes
            dst = Matrix((r_axes[0], r_axes[1], r_axes[2])).transposed()     # columns: retail axes
            rot = dst @ src
            # The PCA bases come out with either handedness (and swapping two axes flips it), so flip the
            # third axis whenever the result would mirror the mesh: a reflection inverts its faces.
            if rot.determinant() < 0:
                src[2] = -g_axes[third]
                rot = dst @ src
            score, offset = place_candidate(rot, candidate_scale)
            if best is None or sum(score) < sum(best[0]):
                best = (score, rot, offset, candidate_scale)

score, rot, offset, scale = best
# A manual turn about the retail long axis, for an item whose two orientations score alike (a board's nails
# pointing either way); the refinement below then settles it. An upright prop turns about the vertical, so it stays
# standing: retail's long axis leans wherever its mass is uneven (a lectern's sloped top and broad plinth), and a
# turn about that axis tipped the lectern over.
if roll_degrees:
    roll_axis = Vector((0.0, 0.0, 1.0)) if kind in ('upright', 'worn') else r_axes[0]
    rot = Matrix.Rotation(math.radians(roll_degrees), 3, roll_axis) @ rot
# A manual turn about the retail third axis, the face normal of a flat item. A round or many-sided shield (the
# Doppelganger's, the Aegis) scores alike at every turn about it, since the shape alone cannot place its painted
# sigil or set stones; the fit then lands at an arbitrary turn.
if spin_degrees:
    rot = Matrix.Rotation(math.radians(spin_degrees), 3, r_axes[2]) @ rot
transform = Matrix.Translation(r_mean + offset) @ rot.to_4x4() @ Matrix.Scale(scale, 4) @ Matrix.Translation(-g_mean)
generated.data.transform(transform)
generated.matrix_world = Matrix.Identity(4)

# Rigid ICP refinement (rotation + translation, scale locked): PCA axes are skewed by uneven mass such as
# an axe head, so pull the surfaces together. Trim the worst 25% of correspondences each pass so new
# ornament that has no retail counterpart does not drag the fit.
# A wielded item is seated by the hand at the Setup origin, so its fit is weighted toward the
# origin (the grip); a prop is weighted evenly.
length_m = max(max(p[i] for p in retail_points) - min(p[i] for p in retail_points) for i in range(3))
sigma = 0.3 * length_m
for _ in range(40):
    g_pts = np.array([tuple(p) for p in surface_samples(generated, 3000, 4)])
    pairs = [retail_tree.find(Vector(p)) for p in g_pts]
    targets = np.array([tuple(retail_points[i]) for _, i, _ in pairs])
    dists = np.array([d for _, _, d in pairs])
    keep = dists <= np.quantile(dists, 0.75)
    src, dst = g_pts[keep], targets[keep]
    if kind in ('wield', 'blade', 'axe'):
        w = np.exp(-(np.linalg.norm(dst, axis=1) / sigma) ** 2)
    else:
        w = np.ones(len(src))
    w = w / w.sum()
    cs, cd = (src * w[:, None]).sum(0), (dst * w[:, None]).sum(0)
    u, _, vt = np.linalg.svd(((src - cs) * w[:, None]).T @ (dst - cd))
    fix = np.diag([1.0, 1.0, np.sign(np.linalg.det(vt.T @ u.T))])
    r = vt.T @ fix @ u.T
    if kind in ('upright', 'worn'):  # keep it standing: only the turn about the vertical survives
        yaw = math.atan2(r[1, 0], r[0, 0])
        r = np.array([[math.cos(yaw), -math.sin(yaw), 0.0], [math.sin(yaw), math.cos(yaw), 0.0], [0.0, 0.0, 1.0]])
    t = cd - r @ cs
    step = Matrix.Translation(Vector(t)) @ Matrix([list(row) for row in r]).to_4x4()
    generated.data.transform(step)
    if np.linalg.norm(t) < 1e-5 and abs(np.trace(r) - 3) < 1e-7:
        break

# A prop stands on its base: the best overall fit can leave it hovering or sunk into the table when its parts
# differ from retail's (the grapes' new leaves sat it 8 cm low), so its lowest point goes where retail's is.
if kind in ('prop', 'upright'):
    floor = min(p.z for p in retail_points)
    generated.data.transform(Matrix.Translation((0.0, 0.0, floor - min(v.co.z for v in generated.data.vertices))))

def flatten_blade_faces(ob, iterations=6):
    """Smooth a blade's broad faces across its thickness only. Meshy leaves blade faces wavy (the face its
    concept views did not show most of all), and polished steel shows every wave; moving vertices only along
    the blade normal flattens them without moving the outline. Only large connected regions facing along the
    normal are touched, so a grip, pommel or guard keeps its shape."""
    samples = surface_samples(ob, 8000, 5)
    mean, axes = pca(samples)
    normal = axes[2].normalized()
    offsets = sorted((p - mean).dot(normal) for p in samples)
    origin = mean + normal * offsets[len(offsets) // 2]
    first = axes[0].normalized()
    to_blade = Matrix((first, normal.cross(first).normalized(), normal)).to_4x4() @ Matrix.Translation(-origin)
    ob.data.transform(to_blade)
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    bm.normal_update()
    total = sum(f.calc_area() for f in bm.faces) or 1.0
    facing = {f for f in bm.faces if abs(f.normal.z) > 0.6}
    seen, chosen = set(), set()
    for start in facing:
        if start in seen:
            continue
        seen.add(start)
        stack, part = [start], []
        while stack:
            face = stack.pop()
            part.append(face)
            for edge in face.edges:
                for other in edge.link_faces:
                    if other in facing and other not in seen:
                        seen.add(other)
                        stack.append(other)
        if sum(f.calc_area() for f in part) / total > 0.05:
            chosen.update(part)
    verts = list({v for f in chosen for v in f.verts})
    for _ in range(iterations):
        bmesh.ops.smooth_vert(bm, verts=verts, factor=0.5, use_axis_x=False, use_axis_y=False, use_axis_z=True)
    bm.to_mesh(ob.data)
    bm.free()
    ob.data.transform(to_blade.inverted())


def mesh_triangles(ob):
    mesh = ob.data
    mesh.calc_loop_triangles()
    points = np.array([tuple(v.co) for v in mesh.vertices])
    return points[np.array([tuple(t.vertices) for t in mesh.loop_triangles])]


def close_cut(bm, cut):
    """Close the socket an axe head leaves open when it is taken away (the two grew as one surface): fill each
    boundary loop lying mostly on the cut plane, a shoulder the rebuilt head runs into. Where the head's top or
    bottom contour meets the cut, the loop strays a little past the plane."""
    seen = set()
    for start in [e for e in bm.edges if e.is_boundary]:
        if start in seen:
            continue
        seen.add(start)
        stack, loop = [start], []
        while stack:
            edge = stack.pop()
            loop.append(edge)
            for vert in edge.verts:
                for other in vert.link_edges:
                    if other.is_boundary and other not in seen:
                        seen.add(other)
                        stack.append(other)
        on_plane = sum(all(abs(v.co.x - cut) < 1e-5 for v in e.verts) for e in loop)
        if on_plane > 0.5 * len(loop):
            filled = bmesh.ops.holes_fill(bm, edges=loop, sides=0)['faces']
            bmesh.ops.triangulate(bm, faces=filled)


def split_blade(ob, frame, blade):
    """Split a copy of the generated mesh at the blade's cut plane (its top, or an axe head's cut beside the
    socket) into the hilt and Meshy's own blade. The blade is every face blade_rebuild.in_blade claims, and every
    spike that would float once those are gone (a piece lying wholly past the cut; a quillon tip below it stays,
    joined to its guard). Everything else keeps its exact position. The blade part is the bake source for the
    rebuilt blade, so its colour never comes from the hilt beside it."""
    to_blade = Matrix([list(row) for row in frame]).to_4x4()
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bm.transform(to_blade)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    plane_co, plane_no = blade_rebuild.cut_plane(blade)
    bmesh.ops.bisect_plane(bm, geom=list(bm.verts) + list(bm.edges) + list(bm.faces), dist=1e-7,
                           plane_co=plane_co, plane_no=plane_no)
    # Welding and bisecting leave element indices stale; the sets below index faces by position.
    bm.faces.index_update()
    bm.faces.ensure_lookup_table()
    centres = np.array([tuple(f.calc_center_median()) for f in bm.faces])
    drop = set(np.flatnonzero(blade_rebuild.in_blade(centres, blade)).tolist())
    seen = set(drop)
    for start in bm.faces:
        if start.index in seen:
            continue
        seen.add(start.index)
        stack, part = [start], []
        while stack:
            face = stack.pop()
            part.append(face.index)
            for edge in face.edges:
                for other in edge.link_faces:
                    if other.index not in seen:
                        seen.add(other.index)
                        stack.append(other)
        # A spike stands out past the cut; a separate piece between the cut and the top (a langet) is the hilt's.
        points = np.array([tuple(v.co) for i in part for v in bm.faces[i].verts])
        if blade_rebuild.past_cut(points, blade, -1e-6).all():
            drop.update(part)
    # The bake source stops short of the cut: a collar's underside lies on it, and would colour the blade's top.
    near = blade_rebuild.past_cut(centres, blade, 0.005 * blade['length'])
    source = {i for i in drop if near[i]}
    parts = []
    for keep, close in ((set(range(len(bm.faces))) - drop, blade['kind'] == 'axe'), (source, False)):
        copy = bm.copy()
        copy.faces.index_update()
        copy.faces.ensure_lookup_table()
        bmesh.ops.delete(copy, geom=[f for f in copy.faces if f.index not in keep], context='FACES')
        if close:
            close_cut(copy, blade['cut'])
        copy.transform(to_blade.inverted())
        part = ob.copy()
        part.data = ob.data.copy()
        copy.to_mesh(part.data)
        copy.free()
        bpy.context.scene.collection.objects.link(part)
        parts.append(part)
    bm.free()
    return parts


def blade_object(frame, blade, tri_budget):
    vertices, faces = blade_rebuild.build(blade, tri_budget)
    mesh = bpy.data.meshes.new('rebuilt blade')
    mesh.from_pydata([tuple(v) for v in vertices @ frame], [], [tuple(int(i) for i in f) for f in faces])
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    # Tag the blade's faces, and the cap closing its top (the faces round its last vertex), so the bake can find
    # them once the blade is joined to the hilt: a join does not keep polygon order.
    part = np.ones(len(mesh.polygons), dtype=bool)
    cap = np.array([blade['hidden_top'] and len(vertices) - 1 in p.vertices for p in mesh.polygons], dtype=bool)
    for name, values in (('rebuilt_blade', part), ('rebuilt_cap', cap)):
        mesh.attributes.new(name, 'BOOLEAN', 'FACE').data.foreach_set('value', values)
    ob = bpy.data.objects.new('rebuilt blade', mesh)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def retail_gems(crystals):
    """([(vertices, faces, surface id per face)], [centre]): a clean gem for each selected retail crystal, scaled by
    gem_scale about its centre and moved by gem_offset. A crystal closed by another surface's faces keeps its retail
    facets; those faces' surface id is 0, so the payload leaves them untagged and they recolour by the Classic part
    nearest them, as the rest of their surface does. In a generated setting (gem_in_setting) they are crystal: they
    take the crystal's surface id and recolour with it."""
    import gems
    out, centres = [], []
    for _, triangles, surface_id, closing in crystals:
        if len(closing):
            vertices, faces = gems.faceted(np.concatenate([triangles, closing]))
            # Generated-setting closing faces are crystal in the gem, so they recolour with it.
            surfaces = [surface_id] * len(triangles) + [surface_id if gem_in_setting else 0] * len(closing)
        else:
            vertices, faces = gems.build(triangles)
            surfaces = [surface_id] * len(faces)
        centres.append(gems.centre(vertices))
        out.append(((gems.scaled(vertices, gem_scale) if gem_scale != 1.0 else vertices) + gem_offset, faces, surfaces))
    return out, centres


def crystal_source(crystals, centres):
    """A copy of the retail mesh with only its crystals: the gems bake their colour from it, so they keep the
    retail crystal's gradient. Each crystal's faces shrink with its own gem, about that gem's centre, and move with
    it, or the bake rays from a smaller or moved gem would miss them."""
    import gems
    shrunk = retail.copy()
    shrunk.data = retail.data.copy()
    bpy.context.scene.collection.objects.link(shrunk)
    mesh = shrunk.data
    if gem_scale != 1.0 or gem_offset.any():
        coords = np.zeros(len(mesh.vertices) * 3)
        mesh.vertices.foreach_get('co', coords)
        coords = coords.reshape(-1, 3)
        for (polygons, _, _, _), middle in zip(crystals, centres):
            corners = sorted({v for p in polygons for v in mesh.polygons[p].vertices})
            coords[corners] = gems.scaled(coords[corners], gem_scale, middle) + gem_offset
        mesh.vertices.foreach_set('co', coords.ravel())
        mesh.update()
    faces = set().union(*(gem_colour_faces if gem_in_setting else (polygons for polygons, _, _, _ in crystals)))
    source = without_faces(shrunk, set(range(len(mesh.polygons))) - faces)
    bpy.data.objects.remove(shrunk)
    bpy.data.meshes.remove(mesh)
    return source


def clear_gems(ob, gem_parts, margin):
    """Delete the generated faces whose centre lies inside a gem's place (grown by margin): the gem replaces
    whatever Meshy made there. A face that only crosses the gem's surface stays: its inner part is hidden by the
    opaque gem, and such faces are the setting that holds it (a claw's talons), which deleting would hole."""
    import gems
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    centres = np.array([tuple(f.calc_center_median()) for f in bm.faces])
    inside = np.zeros(len(centres), dtype=bool)
    for vertices, _, _ in gem_parts:
        inside |= gems.inside(centres, vertices, margin)
    bmesh.ops.delete(bm, geom=[f for f, flag in zip(bm.faces, inside) if flag], context='FACES')
    bm.to_mesh(ob.data)
    bm.free()
    return int(inside.sum())


def add_gems(low, gem_parts):
    """Join the gems into a LOD, flat-shaded so their facets read, their faces tagged in the 'gem' attribute and
    the retail surface each replaces in 'gem_surface'. The slits a retail-faceted gem keeps are filled, untagged."""
    for vertices, faces, surfaces in gem_parts:
        mesh = bpy.data.meshes.new('gem')
        mesh.from_pydata([tuple(v) for v in vertices], [], [tuple(int(i) for i in f) for f in faces])
        mesh.attributes.new('gem_surface', 'INT', 'FACE').data.foreach_set('value', list(surfaces))
        bm = bmesh.new()
        bm.from_mesh(mesh)
        # A fill copies a neighbour's attributes, so clear its surface: a slit in the crown is not crystal.
        layer = bm.faces.layers.int['gem_surface']
        for face in bmesh.ops.holes_fill(bm, edges=bm.edges, sides=0)['faces']:
            face[layer] = 0
        bmesh.ops.triangulate(bm, faces=bm.faces)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(mesh)
        bm.free()
        mesh.attributes.new('gem', 'BOOLEAN', 'FACE').data.foreach_set('value', [True] * len(mesh.polygons))
        gem = bpy.data.objects.new('gem', mesh)
        bpy.context.scene.collection.objects.link(gem)
        bpy.ops.object.select_all(action='DESELECT')
        gem.select_set(True)
        low.select_set(True)
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.join()
    flags = polygon_values(low, 'gem')
    for polygon, flag in zip(low.data.polygons, flags):
        if flag:
            polygon.use_smooth = False


def polygon_values(low, name):
    """A boolean face attribute of the LOD as an array (all False where the attribute is absent)."""
    values = np.zeros(len(low.data.polygons), dtype=bool)
    if name in low.data.attributes:
        low.data.attributes[name].data.foreach_get('value', values)
    return values


def loose_parts(ob, skip_faces=(), by_surface=False):
    """The mesh's separate pieces (faces joined through shared, welded corners) as arrays of vertex positions,
    leaving out the polygons whose indices are in skip_faces. by_surface also splits a piece where its surface
    changes, for retail meshes whose parts are welded together (the Assault Axe's end crystal on its haft)."""
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.index in skip_faces], context='FACES')
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    seen, parts = set(), []
    for start in bm.faces:
        if start.index in seen:
            continue
        stack, faces = [start], []
        seen.add(start.index)
        while stack:
            face = stack.pop()
            faces.append(face)
            for vert in face.verts:
                for other in vert.link_faces:
                    if other.index not in seen and (not by_surface or other.material_index == start.material_index):
                        seen.add(other.index)
                        stack.append(other)
        parts.append((len(faces), np.array([tuple(v.co) for v in {v for f in faces for v in f.verts}])))
    bm.free()
    return parts


def fit_parts(ob, axis):
    """Fit each sizeable separate piece of the generated mesh to the retail parts it replaces, along the item's
    length only: a floating blade that Meshy drew longer or shorter than retail, closing or widening the retail
    gap, gets the retail parts' extent. Each retail part (a connected run of one surface, since retail welds an end
    crystal onto its haft) goes to the generated piece nearest it, small ones included: a part nearest a small piece
    (an end crystal, a pommel cap) stays out of every target, so the big piece beside it is not stretched over it. If a sizeable piece gets none, nothing is fitted, and a piece that
    would stretch outside 0.8-1.25 times stays as it is. Returns a report per sizeable piece."""
    from mathutils.kdtree import KDTree as Tree
    total = sum(len(p.vertices) - 2 for p in ob.data.polygons)
    parts = loose_parts(ob)
    # Only pieces over 5% of the faces are fitted (smaller ones are Meshy specks or small floating details).
    sizeable = [faces > 0.05 * total for faces, _ in parts]
    if sum(sizeable) < 2:
        return []
    retail_pieces = [points for _, points in loose_parts(retail, gem_faces, by_surface=True)]
    all_trees = []
    for _, points in parts:
        tree = Tree(len(points))
        for i, point in enumerate(points):
            tree.insert(point, i)
        tree.balance()
        all_trees.append(tree)
    axis = np.array(axis)
    all_targets = [[] for _ in parts]
    for points in retail_pieces:
        distances = [np.mean([tree.find(point)[2] for point in points]) for tree in all_trees]
        all_targets[int(np.argmin(distances))].append(points @ axis)
    # A retail part nearest a small piece is that piece's, which stays where Meshy put it: giving the part to the
    # next nearest sizeable piece instead would stretch that piece through the small one.
    pieces = [points for (_, points), keep in zip(parts, sizeable) if keep]
    trees = [tree for tree, keep in zip(all_trees, sizeable) if keep]
    targets = [target for target, keep in zip(all_targets, sizeable) if keep]
    # Every piece needs retail parts of its own; when one does not (Meshy split a solid part in two), which
    # piece the retail part belongs to is ambiguous, and fitting one fragment alone would tear the item.
    if not all(targets):
        return [{'skipped': 'a generated piece matches no retail part'}]
    mesh = ob.data
    coords = np.array([tuple(v.co) for v in mesh.vertices])
    along = coords @ axis
    report = []
    for points, tree, target in zip(pieces, trees, targets):
        if not target:
            continue
        lo, hi = float(np.min([t.min() for t in target])), float(np.max([t.max() for t in target]))
        g = points @ axis
        g_lo, g_hi = float(g.min()), float(g.max())
        scale = (hi - lo) / max(g_hi - g_lo, 1e-9)
        if not 0.8 <= scale <= 1.25:
            report.append({'skipped_scale': round(scale, 3)})
            continue
        # The piece's own vertices: the mesh's corners that lie on it (UV seams split them, so match by position).
        own = np.array([tree.find(c)[2] < 1e-6 for c in coords])
        coords[own] += np.outer(lo + scale * (along[own] - g_lo) - along[own], axis)
        report.append({'scale': round(scale, 3), 'shift_m': round(lo - g_lo, 4)})
    mesh.vertices.foreach_set('co', coords.ravel())
    mesh.update()
    return report


part_report = fit_parts(generated, tuple(r_axes[0])) if part_fit else []
gem_parts, gem_centres = retail_gems(gem_crystals)
gem_source = crystal_source(gem_crystals, gem_centres) if gem_parts else None
gems_cleared = clear_gems(generated, gem_parts, 0.003 * max(
    max(v.co[i] for v in generated.data.vertices) - min(v.co[i] for v in generated.data.vertices)
    for i in range(3))) if gem_parts else 0


# A blade or axe head is rebuilt from its measurements (blade_rebuild.py); the generated mesh stays whole as the
# bake source. A mesh that does not measure as one keeps its generated blade with the broad faces flattened.
blade, hilt, blade_source, blade_note = None, None, None, None
if kind in ('blade', 'axe'):
    import blade_rebuild
    triangles = mesh_triangles(generated)
    measure_frame, plan = ((blade_rebuild.axe_frame, blade_rebuild.plan_axe) if kind == 'axe' else
                           (blade_rebuild.blade_frame, blade_rebuild.plan))
    try:
        frame = measure_frame(triangles)
        blade = plan(triangles @ frame.T, math.radians(corner_degrees))
        hilt, blade_source = split_blade(generated, frame, blade)
    except blade_rebuild.BladeRebuildError as error:
        blade_note = str(error)
        flatten_blade_faces(generated)


def make_lod(full, tri_budget, weighted=True):
    """A decimated, smooth-shaded copy of the full mesh, which stays to bake from."""
    low = full.copy()
    low.data = full.data.copy()
    bpy.context.scene.collection.objects.link(low)
    # glTF splits vertices along every UV seam, which leaves the mesh full of open edges that decimation pulls
    # apart (torn bands, jagged edges). Weld them first.
    bm = bmesh.new()
    bm.from_mesh(low.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    bm.to_mesh(low.data)
    bm.free()
    bpy.ops.object.select_all(action='DESELECT')
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    tris = sum(len(p.vertices) - 2 for p in low.data.polygons)
    if tris > tri_budget:
        mod = low.modifiers.new('decimate', 'DECIMATE')
        mod.ratio = tri_budget / tris
        bpy.ops.object.modifier_apply(modifier=mod.name)
    # Meshy marks scattered faces flat and carries custom normals; after decimation they show as single bright
    # facets in a smooth blade's reflection. Drop them and shade smooth, keeping only genuinely hard edges.
    if low.data.has_custom_normals:
        bpy.ops.mesh.customdata_custom_splitnormals_clear()
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(60), keep_sharp_edges=False)
    if not weighted:
        return low
    # Weight vertex normals by face area: after decimation, long thin triangles otherwise bend a flat face's
    # normals into streaks that a glossy surface shows; broad faces stay flat and creases turn cleanly.
    weighted = low.modifiers.new('weighted_normal', 'WEIGHTED_NORMAL')
    weighted.mode = 'FACE_AREA'
    weighted.weight = 50
    weighted.keep_sharp = True
    bpy.ops.object.modifier_apply(modifier=weighted.name)
    return low


def tag_gem_materials(low):
    """Give each gem's faces a copy of the baked material named 'gem 0x<surface>' (the retail surface it replaces):
    the GLB carries no face attributes, and blender_export_payload.py reads the gem triangles back from these."""
    if 'gem_surface' not in low.data.attributes:
        return
    surfaces = np.zeros(len(low.data.polygons), dtype=np.int32)
    low.data.attributes['gem_surface'].data.foreach_get('value', surfaces)
    for surface_id in sorted(set(surfaces.tolist()) - {0}):
        material = low.data.materials[0].copy()
        material.name = f'gem 0x{surface_id:08X}'
        low.data.materials.append(material)
        slot = len(low.data.materials) - 1
        for polygon, value in zip(low.data.polygons, surfaces):
            if value == surface_id:
                polygon.material_index = slot


def remove_lod(low):
    """Drop a written LOD with its baked materials and images to release their memory."""
    materials = [m for m in low.data.materials if m]
    images = {n.image for m in materials for n in m.node_tree.nodes if n.type == 'TEX_IMAGE' and n.image}
    mesh = low.data
    bpy.data.objects.remove(low)
    bpy.data.meshes.remove(mesh)
    for material in materials:
        bpy.data.materials.remove(material)
    for image in images:
        bpy.data.images.remove(image)


tris_before = sum(len(p.vertices) - 2 for p in generated.data.polygons)
r_ext = [max(p[i] for p in retail_points) - min(p[i] for p in retail_points) for i in range(3)]
length = max(r_ext)
report = {'kind': kind, 'retail_extent_m': [round(x, 4) for x in r_ext], 'tris_before': tris_before, 'lods': []}
if blade:
    report['blade_rebuild'] = blade_rebuild.report(blade)
elif blade_note:
    report['blade_rebuild'] = {'skipped': blade_note}
if part_fit:
    report['part_fit'] = part_report
if gem_parts:
    import gems
    corners = np.zeros(len(generated.data.vertices) * 3)
    generated.data.vertices.foreach_get('co', corners)
    corners = corners.reshape(-1, 3)
    gaps = []
    for vertices, _, _ in gem_parts:
        reach = float(np.ptp(vertices, axis=0).max())
        near = corners[np.all((corners > vertices.min(axis=0) - reach) & (corners < vertices.max(axis=0) + reach), axis=1)]
        gap = gems.clearance(near, vertices)
        gaps.append(None if gap is None else round(1000 * gap, 1))
    # The gap from each gem to the nearest generated corner left round it: what --gem-scale is chosen by.
    report['gems'] = {'count': len(gem_parts), 'generated_faces_cleared': gems_cleared, 'clearance_mm': gaps}


def rebuilt_lod(tri_budget):
    """The hilt decimated to its share with a blade built for this LOD joined in. Plain angle-smoothed normals:
    the rebuilt blade's rows are even, so area weighting has no streaks to fix (the card-107 finish)."""
    blade_tris = int(0.3 * tri_budget)
    low = make_lod(hilt, tri_budget - blade_tris, weighted=False)
    new_blade = blade_object(frame, blade, blade_tris)
    bpy.ops.object.select_all(action='DESELECT')
    new_blade.select_set(True)
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    bpy.ops.object.join()
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(60), keep_sharp_edges=False)
    return low


# A model Meshy remeshed to the detail budget and textured itself keeps its own UV layout on the detail LOD,
# undecimated: Meshy's islands cover far more of the map than a fresh unwrap (#4194). Its remesh lands a little
# over the budget at times (12,006 for 12,000), so a quarter over still counts.
generated_tris = sum(len(p.vertices) - 2 for p in generated.data.polygons)
for lod, (tri_budget, map_size, glb, maps) in enumerate(LODS):
    keep_uv = (lod == 0 and not blade and not gem_parts and generated_tris <= 1.25 * tri_budget
               and len(generated.data.uv_layers) > 0)
    low = rebuilt_lod(tri_budget) if blade else make_lod(generated, generated_tris if keep_uv else tri_budget)
    if gem_parts:
        add_gems(low, gem_parts)
    # The tags are read after the last join: a join does not keep polygon order.
    gem_polygons = polygon_values(low, 'gem')
    fills = [(gem_polygons, gem_source, 0.12, 0.0)] if gem_parts else []
    part = ((blade_source, polygon_values(low, 'rebuilt_blade'), polygon_values(low, 'rebuilt_cap')) if blade
            else None)
    if lod == 0:
        # Fit metrics on the detail LOD, the closest to the generated surface.
        g_final = surface_samples(low, 4000, 3)
        ab, ba = chamfer(g_final, kd(g_final), retail_points, retail_tree)
        g_ext = [max(p[i] for p in g_final) - min(p[i] for p in g_final) for i in range(3)]
        report.update({
            'generated_extent_m': [round(x, 4) for x in g_ext],
            'extent_ratio': [round(g / r, 3) if r > 1e-6 else None for g, r in zip(g_ext, r_ext)],
            'mean_dist_generated_to_retail_pct_len': round(100 * ab / length, 2),
            'mean_dist_retail_to_generated_pct_len': round(100 * ba / length, 2),
        })
    maps_dir = os.path.join(run_dir, maps)
    base_color = blender_bake.bake(generated, low, map_size, maps_dir, length, part, fills, keep_uv)
    if gem_in_setting and gem_parts:
        # A gem inside a generated setting takes one flat colour, the median of its baked crystal colour: its
        # retail facets do not match the generated setting, and the texels no ray reached filled from the item
        # round them (the Noble Sceptre's showed the shaft's verdigris).
        pixels = np.array(base_color.pixels[:], dtype=np.float32).reshape(map_size, map_size, 4)
        mask = blender_bake._polygon_mask(low.data, gem_polygons, map_size, grow=1)
        pixels[mask, :3] = np.median(pixels[mask, :3], axis=0)
        base_color.pixels[:] = pixels.ravel()
        base_color.save()
    brightness =blender_bake.match_brightness(low, retail, base_color, skip_surfaces=set(gem_surfaces),
                                               keep=gem_polygons, strength=brightness_strength,
                                               surface_strength=surface_strength)
    lod_report = {'brightness': brightness}
    if surface_darken:
        lod_report['darken'] = blender_bake.darken_surfaces(low, retail, base_color, surface_darken,
                                                            skip_surfaces=set(gem_surfaces), keep=gem_polygons)
    if roughness_scale != 1.0:
        lod_report['roughness'] = blender_bake.scale_roughness(low, roughness_scale)
    if surface_metallic:
        lod_report['metallic'] = blender_bake.set_surface_metallic(low, retail, surface_metallic,
                                                                   skip_surfaces=set(gem_surfaces), keep=gem_polygons)
    tag_gem_materials(low)
    bpy.ops.object.select_all(action='DESELECT')
    low.select_set(True)
    bpy.ops.export_scene.gltf(filepath=os.path.join(run_dir, glb), export_format='GLB', use_selection=True)
    report['lods'].append({'tris': sum(len(p.vertices) - 2 for p in low.data.polygons), 'budget': tri_budget,
                           'map_size': map_size, 'kept_uv': keep_uv, **lod_report})
    remove_lod(low)
print('ALIGN_REPORT ' + json.dumps(report))
