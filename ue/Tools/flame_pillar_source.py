"""Validate the self-contained, accepted public flame-pillar payload."""
import hashlib
import json
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/FlamePillar'
ROOT = '/Game/Mattekar/Rendition/WorldArt/FlamePillar'


def validate_source():
    from preview_flame_pillar import validate
    record = json.loads((SOURCE / 'payload.json').read_bytes())
    if (record['schema'] != 'mattekar.flame-pillar.payload.v1'
            or record['native_identity'] != '02000BBF' or record['spdx_license'] != 'MIT'
            or record['generated_collision'] != 'None' or record['part'] != 0
            or record['source_winding'] != 'unreal-clockwise'):
        raise ValueError('Wrong flame-pillar payload')
    if set(record['files']) != {'flame-pillar.mesh.json', 'flame-pillar.hlsl'}:
        raise ValueError('Incomplete flame-pillar payload')
    for name, digest in record['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Flame-pillar payload changed: ' + name)
    data = validate(SOURCE)
    if [len(lod['triangles']) // 3 for lod in data['lods']] != record['triangles']:
        raise ValueError('Flame-pillar topology changed')
    return record, data
