# Render retail vs remastered item meshes with identical cameras and outdoor HDRI lighting.
#   blender -b --factory-startup -P compare_render.py -- <out_prefix> <label=path> [<label=path> ...]
# Cameras come from the first mesh's bounds, so every model is framed identically.
import bpy
import math
import os
import sys
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from view_axes import view_axes  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
prefix = argv[0]
os.makedirs(os.path.dirname(prefix), exist_ok=True)
items = [a.split('=', 1) for a in argv[1:]]


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    try:
        sc.render.engine = 'BLENDER_EEVEE'
    except TypeError:
        sc.render.engine = 'BLENDER_EEVEE_NEXT'
    sc.render.resolution_x = sc.render.resolution_y = 900
    sc.render.film_transparent = True
    sc.view_settings.view_transform = 'Standard'
    world = bpy.data.worlds.new('w')
    sc.world = world
    world.use_nodes = True
    nt = world.node_tree
    env = nt.nodes.new('ShaderNodeTexEnvironment')
    env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), '5.2', 'datafiles',
                                                  'studiolights', 'world', 'forest.exr'))
    nt.links.new(env.outputs[0], nt.nodes['Background'].inputs[0])
    nt.nodes['Background'].inputs[1].default_value = 0.9
    sun = bpy.data.lights.new('sun', 'SUN')
    sun.energy = 3.0
    sun_ob = bpy.data.objects.new('sun', sun)
    sc.collection.objects.link(sun_ob)
    sun_ob.rotation_euler = (math.radians(50), 0, math.radians(30))
    return sc


def load(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    meshes = [o for o in bpy.data.objects if o not in before and o.type == 'MESH']
    for m in bpy.data.materials:
        m.use_backface_culling = False
    return meshes


def bounds(meshes):
    pts = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    lo = Vector([min(p[i] for p in pts) for i in range(3)])
    hi = Vector([max(p[i] for p in pts) for i in range(3)])
    return lo, hi


frame = None
for label, path in items:
    sc = reset()
    meshes = load(path)
    if frame is None:
        frame = bounds(meshes)
    lo, hi = frame
    centre, ext = (lo + hi) / 2, hi - lo
    ax, thin, mid = view_axes(ext)
    cam = bpy.data.cameras.new('c')
    cam.type = 'ORTHO'
    cam.ortho_scale = max(ext) * 1.08
    co = bpy.data.objects.new('c', cam)
    sc.collection.objects.link(co)
    sc.camera = co
    up = Vector((0, 0, 0))
    up[ax] = 1

    def view(direction, scale_factor=1.0, focus=None):
        f_centre = focus if focus is not None else centre
        cam.ortho_scale = max(ext) * 1.08 * scale_factor
        co.location = f_centre + direction.normalized() * 10
        f = (f_centre - co.location).normalized()
        r = f.cross(up).normalized()
        u = r.cross(f)
        co.rotation_euler = Matrix((r, u, -f)).transposed().to_euler()

    d_front = Vector((0, 0, 0)); d_front[thin] = 1
    d_edge = Vector((0, 0, 0)); d_edge[mid] = 1
    d_tq = d_front.copy(); d_tq[mid] = 0.8; d_tq[ax] = 0.25
    head = centre.copy(); head[ax] = lo[ax] + ext[ax] * 0.25
    for name, args in (('front', (d_front,)), ('threequarter', (d_tq,)), ('edge', (d_edge,)),
                       ('detail', (d_tq, 0.45, head))):
        view(*args)
        sc.render.filepath = f'{prefix}_{label}_{name}.png'
        bpy.ops.render.render(write_still=True)
