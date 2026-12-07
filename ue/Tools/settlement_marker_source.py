"""The accepted marker payload, exported from the authored V7 Blender source."""
import hashlib
import json
import math
from pathlib import Path

from settlement_marker_mesh import split_footing, unreal_indices

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/SettlementPortalMarker'
ROOT = '/Game/Mattekar/Rendition/WorldArt/SettlementPortalMarker'
BRONZE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Town/pedestal.hlsl'


def validate_source():
    record = json.loads((SOURCE / 'payload.json').read_bytes())
    if (record['schema'] != 'mattekar.settlement-portal-marker.v1'
            or record['native_identity'] != '02000BA5' or record['spdx_license'] != 'MIT'
            or record['generated_collision'] != 'None'
            or record['source_winding'] != 'right-handed-outward'):
        raise ValueError('Wrong settlement marker payload')
    expected = {f'{part}-lod{lod}.mesh.json' for part in ('column', 'statue') for lod in range(4)}
    if set(record['files']) != expected:
        raise ValueError('Incomplete settlement marker payload')
    for name, digest in record['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Marker payload changed: ' + name)
    if hashlib.sha256(BRONZE.read_bytes()).hexdigest() != record['bronze_sha256']:
        raise ValueError('Marker bronze recipe changed')
    parts = {'Column': [], 'Figure': []}
    for lod in range(4):
        data = []
        for part in ('column', 'statue'):
            mesh = json.loads((SOURCE / f'{part}-lod{lod}.mesh.json').read_bytes())
            if (mesh['schema'] != 'mattekar.authored-static-mesh.v1'
                    or mesh['native_identity'] != '02000BA5' or mesh['spdx_license'] != 'MIT'):
                raise ValueError('Wrong marker mesh identity/license')
            count = len(mesh['vertices'])
            for channel, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
                if len(mesh[channel]) != count or any(len(row) != width or
                        any(not math.isfinite(value) for value in row) for row in mesh[channel]):
                    raise ValueError('Invalid marker vertex channel')
            if not mesh['triangles'] or any(len(row) != 3 or any(type(index) != int or
                    not 0 <= index < count for index in row) for row in mesh['triangles']):
                raise ValueError('Invalid marker triangles')
            data.append(mesh)
        column, figure = split_footing(*data)
        for name, mesh in (('Column', column), ('Figure', figure)):
            mesh['triangles'] = unreal_indices(mesh['triangles'])
            parts[name].append(mesh)
    return record, parts
