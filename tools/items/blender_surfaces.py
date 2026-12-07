# The retail Setup's triangles and their surfaces, as Blender imports the datpipe glTF export (so the Setup frame:
# Blender coordinates are AC coordinates, payload_coords). Runs inside Blender; surface_tags.tag consumes it.
import re

import bpy
import numpy as np

SURFACE_MATERIAL = re.compile(r'surface_(0x[0-9A-Fa-f]{8})')


def retail_triangles(path):
    """(triangles (T, 3, 3) in Blender space, surface id per triangle (T,)) of a Setup export. Clears the scene."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    triangles, surfaces = [], []
    for ob in [o for o in bpy.data.objects if o.type == 'MESH']:
        mesh = ob.data
        mesh.transform(ob.matrix_world)
        mesh.calc_loop_triangles()
        ids = [int(match.group(1), 16) if m and (match := SURFACE_MATERIAL.match(m.name)) else 0
               for m in mesh.materials]
        for tri in mesh.loop_triangles:
            surface = ids[tri.material_index] if tri.material_index < len(ids) else 0
            if not surface:
                raise SystemExit(f'{ob.name} in {path} has a triangle on no retail surface')
            triangles.append([tuple(mesh.vertices[v].co) for v in tri.vertices])
            surfaces.append(surface)
    if not triangles:
        raise SystemExit(f'{path} has no triangles')
    return np.array(triangles, dtype=np.float64), np.array(surfaces, dtype=np.int64)
