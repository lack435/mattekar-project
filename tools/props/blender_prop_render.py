# Reference renders of a placed prop: the retail Setup and the current Remastered prop, from the same cameras.
#   blender -b --factory-startup -P blender_prop_render.py -- <out dir> <name> <source> [resolution [facing]]
# <source> is datpipe's setup_<id>.gltf (AC metres, Z up) or an authored prop's mattekar-authored-prop.v1 JSON
# (UE centimetres in the same Setup frame, Y reflected for Unreal). Unlit base colour (texture, or vertex colour
# for an authored prop), orthographic, transparent background, one scale for every view. A prop stands on its
# base, so Z is up and the views circle it: front, left, a three-quarter view from above (the way a prop on a
# table is seen, and the view the concept is drawn in) and top. <facing> (degrees about Z, default 0) is where the
# prop's own front is: every view turns with it, for a Setup whose front is not on -Y (the wall fountain, whose
# standard views looked at it from behind its wall). Writes <out dir>/<name>_<view>.png and <out dir>/<name>.json
# (extent and scale).
import json
import math
import os
import sys

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ue', 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

argv = sys.argv[sys.argv.index('--') + 1:]
out, name, source = os.path.abspath(argv[0]), argv[1], argv[2]
resolution = int(argv[3]) if len(argv) > 3 else 1024
facing = float(argv[4]) if len(argv) > 4 else 0.0
os.makedirs(out, exist_ok=True)

# Azimuth (degrees about Z, 0 looking along +Y) and elevation for each view.
VIEWS = {'front': (0, 0), 'left': (90, 0), 'threequarter': (35, 28), 'top': (0, 89.9)}

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
shading = scene.display.shading
shading.light = 'FLAT'
shading.show_object_outline = False
scene.render.resolution_x = scene.render.resolution_y = resolution
scene.render.film_transparent = True
scene.view_settings.view_transform = 'Standard'


def load_authored(path):
    """An authored prop's parts as one mesh with a vertex colour attribute, back in AC metres."""
    with open(path, encoding='utf-8') as handle:
        parts = json.load(handle)['parts']
    vertices, faces, colours = [], [], []
    for part in parts.values():
        base = len(vertices)
        vertices += [(x / 100.0, -y / 100.0, z / 100.0) for x, y, z in part['vertices']]
        triangles = part['triangles']
        # The Y reflection turns every triangle over; swap two corners to keep it facing out.
        faces += [(base + triangles[i], base + triangles[i + 2], base + triangles[i + 1])
                  for i in range(0, len(triangles), 3)]
        colours += [tuple(c[:3]) + (1.0,) for c in part.get('colors') or [[0.6, 0.6, 0.6, 1]] * len(part['vertices'])]
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    attribute = mesh.color_attributes.new('colour', 'FLOAT_COLOR', 'POINT')
    for index, colour in enumerate(colours):
        attribute.data[index].color = colour
    scene.collection.objects.link(bpy.data.objects.new(name, mesh))
    shading.color_type = 'VERTEX'


if source.lower().endswith('.json'):
    load_authored(source)
else:
    bpy.ops.import_scene.gltf(filepath=source)
    shading.color_type = 'TEXTURE'
    # The glTF importer turns AC's Z-up positions into Blender's frame as if they were Y-up; undo that so Z is up.
    for root in [o for o in scene.objects if o.parent is None]:
        root.matrix_world = Matrix.Identity(4)
    bpy.context.view_layer.update()
for material in bpy.data.materials:
    material.use_backface_culling = False

meshes = [o for o in scene.objects if o.type == 'MESH']
corners = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
low = Vector([min(c[i] for c in corners) for i in range(3)])
high = Vector([max(c[i] for c in corners) for i in range(3)])
centre, extent = (low + high) / 2, high - low
scale = extent.length * 1.08
camera = bpy.data.cameras.new('camera')
camera.type = 'ORTHO'
camera.ortho_scale = scale
camera_object = bpy.data.objects.new('camera', camera)
scene.collection.objects.link(camera_object)
scene.camera = camera_object
for view, (azimuth, elevation) in VIEWS.items():
    a, e = math.radians(azimuth + facing), math.radians(elevation)
    direction = Vector((-math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)))
    camera_object.location = centre + direction * 10.0
    forward = -direction
    # Up is +Z, except looking straight down, where it is +Y.
    right = forward.cross(Vector((0, 0, 1)) if elevation < 89 else Vector((0, 1, 0))).normalized()
    camera_object.rotation_euler = Matrix((right, right.cross(forward), -forward)).transposed().to_euler()
    scene.render.filepath = os.path.join(out, f'{name}_{view}.png')
    bpy.ops.render.render(write_still=True)
write_json_atomic(os.path.join(out, f'{name}.json'),
                  {'source': os.path.basename(source), 'extent_m': [round(x, 4) for x in extent],
                   'm_per_px': scale / resolution, 'views': list(VIEWS)}, indent=1, encoding='utf-8')
