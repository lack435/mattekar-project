# Neutral item reference renders for image generation and the identity check.
#   blender -b --factory-startup -P blender_ref_render.py -- <work dir> <setup ids, comma-separated> [resolution]
# Unlit base colour, orthographic, transparent background, one shared scale across views. Views: front (the
# broad face), back, left and right (edge-on), and a three-quarter view. Writes <work dir>/refs/.
import json
import os
import sys

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ue', 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402
from view_axes import view_axes  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
work, setups = argv[0], argv[1].split(',')
resolution = int(argv[2]) if len(argv) > 2 else 1024
out = os.path.join(work, 'refs')
os.makedirs(out, exist_ok=True)


def axis(index, sign=1.0):
    vector = Vector((0.0, 0.0, 0.0))
    vector[index] = sign
    return vector


for setup in setups:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'BLENDER_WORKBENCH'
    shading = scene.display.shading
    shading.light = 'FLAT'
    shading.color_type = 'TEXTURE'
    shading.show_object_outline = False
    scene.render.resolution_x = scene.render.resolution_y = resolution
    scene.render.film_transparent = True
    scene.view_settings.view_transform = 'Standard'
    gltf = os.path.join(work, f'setup_{setup}.gltf')
    bpy.ops.import_scene.gltf(filepath=gltf)
    meshes = [o for o in scene.objects if o.type == 'MESH']
    # Workbench ignores the importer's alpha-clip nodes, so a masked surface (feather tufts, a knapped edge)
    # rendered its clear texels as solid white. It does honour an image's own straight alpha. Alpha mode
    # belongs to the image, which the importer shares with any opaque surface using the same texture, so a
    # masked surface gets its own copy.
    with open(gltf, encoding='utf-8') as handle:
        masked = {entry.get('name') for entry in json.load(handle).get('materials', [])
                  if entry.get('alphaMode', 'OPAQUE') != 'OPAQUE'}
    for material in bpy.data.materials:
        material.use_backface_culling = False
        if material.name in masked and material.node_tree:
            for node in material.node_tree.nodes:
                if node.bl_idname == 'ShaderNodeTexImage' and node.image:
                    node.image = node.image.copy()
                    node.image.alpha_mode = 'STRAIGHT'
    corners = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    low = Vector([min(c[i] for c in corners) for i in range(3)])
    high = Vector([max(c[i] for c in corners) for i in range(3)])
    centre, extent = (low + high) / 2, high - low
    long_axis, thin_axis, mid_axis = view_axes(extent)
    # The bounding sphere's diameter: a three-quarter view of a squat item projects wider than its
    # largest extent.
    scale = extent.length * 1.08
    camera = bpy.data.cameras.new('camera')
    camera.type = 'ORTHO'
    camera.ortho_scale = scale
    camera_object = bpy.data.objects.new('camera', camera)
    scene.collection.objects.link(camera_object)
    scene.camera = camera_object
    up = axis(long_axis)
    views = {
        'front': axis(thin_axis),
        'back': axis(thin_axis, -1.0),
        'left': axis(mid_axis),
        'right': axis(mid_axis, -1.0),
        'threequarter': (axis(thin_axis) + axis(mid_axis) * 0.8 + axis(long_axis) * 0.25).normalized(),
    }
    for name, direction in views.items():
        camera_object.location = centre + direction * 10.0
        forward = (centre - camera_object.location).normalized()
        right = forward.cross(up).normalized()
        camera_object.rotation_euler = Matrix((right, right.cross(forward), -forward)).transposed().to_euler()
        scene.render.filepath = os.path.join(out, f'{setup}_{name}.png')
        bpy.ops.render.render(write_still=True)
    write_json_atomic(os.path.join(out, f'{setup}.json'),
                      {'setup': setup, 'extent_m': [round(x, 4) for x in extent], 'long_axis': 'xyz'[long_axis],
                       'm_per_px': scale / resolution, 'views': list(views)}, indent=1, encoding='utf-8')
