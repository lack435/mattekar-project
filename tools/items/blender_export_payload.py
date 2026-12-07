# Write an item's aligned LODs (in the Setup export's Blender frame) as a mattekar-authored-item-4 mesh.json: each
# triangle names the retail surface it stands in for (surface_tags.tag): a gem the fit added (faces on a material
# named 'gem 0x<surface>', blender_align.py) its crystal's, every other triangle the nearest retail surface.
#   blender -b --factory-startup -P blender_export_payload.py -- <mesh.json> <detail.glb> <budget.glb> <setup.gltf>
import json
import os
import re
import sys

import bpy
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ue', 'Tools'))
import blender_surfaces  # noqa: E402
import payload_coords  # noqa: E402
import surface_tags  # noqa: E402
from manifest_io import write_json_atomic  # noqa: E402


GEM_MATERIAL = re.compile(r'gem (0x[0-9A-Fa-f]{8})')


def triangles_of(path):
    """Every triangle of a GLB's meshes as three (position, normal, uv) corners in Blender space, and the retail
    surface id each triangle's gem replaces (0 for an ordinary triangle)."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    triangles, surfaces = [], []
    for ob in [o for o in bpy.data.objects if o.type == 'MESH']:
        mesh = ob.data
        mesh.transform(ob.matrix_world)
        mesh.calc_loop_triangles()
        if not mesh.uv_layers.active:
            raise SystemExit(f'{ob.name} in {path} has no UVs')
        uvs = mesh.uv_layers.active.data
        normals = mesh.corner_normals
        gem_of = [int(match.group(1), 16) if m and (match := GEM_MATERIAL.match(m.name)) else 0
                  for m in mesh.materials]
        for tri in mesh.loop_triangles:
            triangles.append([(tuple(mesh.vertices[mesh.loops[l].vertex_index].co),
                               tuple(normals[l].vector.normalized()), tuple(uvs[l].uv)) for l in tri.loops])
            surfaces.append(gem_of[tri.material_index] if tri.material_index < len(gem_of) else 0)
    return triangles, surfaces


def tagged(triangles, gems, retail, retail_surfaces):
    centres = np.array([[corner[0] for corner in triangle] for triangle in triangles], dtype=np.float64).mean(axis=1)
    return surface_tags.tag(centres, retail, retail_surfaces, gems).tolist()


out_path, detail_path, budget_path, retail_path = sys.argv[sys.argv.index('--') + 1:][:4]
retail, retail_surfaces = blender_surfaces.retail_triangles(retail_path)
detail, detail_gems = triangles_of(detail_path)
budget, budget_gems = triangles_of(budget_path)
document = payload_coords.build_payload(detail, budget, tagged(detail, detail_gems, retail, retail_surfaces),
                                        tagged(budget, budget_gems, retail, retail_surfaces))
write_json_atomic(out_path, document, encoding='utf-8')
print('PAYLOAD ' + json.dumps({'format': document['format'],
                               'lods': [{'vertices': len(lod['vertices']), 'triangles': len(lod['indices']) // 3,
                                         'surfaces': {s['surface']: len(s['triangles']) for s in lod['surfaces']}}
                                        for lod in document['lods']]}))
