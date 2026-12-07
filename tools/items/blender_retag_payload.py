# Rewrite a payload written before item-4 (or retag an item-4 one) in place: the same mesh, with each triangle's
# retail surface (surface_tags.tag; an item-3 gem keeps its crystal's). No refit or bake: the payload already sits in
# the Setup frame, so its triangles are compared with the retail export directly.
#   blender -b --factory-startup -P blender_retag_payload.py -- <mesh.json> <setup.gltf>
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ue', 'Tools'))
import blender_surfaces  # noqa: E402
import payload_coords  # noqa: E402
import surface_tags  # noqa: E402
from manifest_io import write_json_atomic  # noqa: E402

import numpy as np  # noqa: E402

mesh_path, retail_path = sys.argv[sys.argv.index('--') + 1:][:2]
retail, retail_surfaces = blender_surfaces.retail_triangles(retail_path)
# Into the payload's UE frame (payload_coords: a scale and a reflection, so nearest stays nearest).
retail = np.array([[payload_coords.ue_position(corner) for corner in triangle] for triangle in retail])
with open(mesh_path, encoding='utf-8') as handle:
    document = json.load(handle)
surfaces = []
for lod in document['lods']:
    gems = surface_tags.payload_gems(lod)
    if 'surfaces' in lod:
        # A retag keeps only the gems' tags: the fit's gem material is gone, so an item-4 payload is retagged from
        # an item-3 copy or refit, never from itself.
        raise SystemExit(f'{mesh_path} is already item-4')
    surfaces.append(surface_tags.tag(surface_tags.payload_centres(lod), retail, retail_surfaces, gems).tolist())
retagged = payload_coords.with_surfaces(document, surfaces)
write_json_atomic(mesh_path, retagged, encoding='utf-8')
print('PAYLOAD ' + json.dumps({'format': retagged['format'],
                               'lods': [{'triangles': len(lod['indices']) // 3,
                                         'surfaces': {s['surface']: len(s['triangles']) for s in lod['surfaces']}}
                                        for lod in retagged['lods']]}))
