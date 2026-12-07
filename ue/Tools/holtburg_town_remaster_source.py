"""Validate the self-contained town payload before touching saved assets."""
import hashlib
import json
import math
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/TownRemaster'


def validate(root=ROOT):
    root=Path(root).resolve()
    data=json.loads((root/'payload.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.town-remaster.v1' or data['spdx_license']!='MIT':
        raise ValueError('Unsupported town payload')
    for name,digest in data['files'].items():
        path=(root/name).resolve()
        if not path.is_relative_to(root):raise ValueError('Payload path escapes root: '+name)
        if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:raise ValueError('Payload hash mismatch: '+name)
        if path.parent.name!='Props':continue
        prop=json.loads(path.read_text(encoding='ascii'))
        if prop['schema']!='mattekar.town-prop.v1' or prop['spdx_license']!='MIT':raise ValueError(name)
        mesh=prop['mesh'];count=len(mesh['vertices']);indices=mesh['triangles']
        if not count or not indices or len(indices)%3 or len(indices)>18000:raise ValueError('Invalid geometry: '+name)
        if any(type(i)!=int or not 0<=i<count for i in indices):raise ValueError('Invalid indices: '+name)
        for channel,width in [('vertices',3),('colors',4),('uvs',2)]:
            if len(mesh[channel])!=count:raise ValueError('Channel count: '+name)
            if any(len(row)!=width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                raise ValueError('Invalid vertex data: '+name)
    listed={name for name in data['files'] if name.startswith('Props/')}
    actual={'Props/'+path.name for path in (root/'Props').glob('*.json')}
    if listed!=actual:raise ValueError('Unlisted or missing prop payload')
    return root


if __name__=='__main__':print('Validated',validate())
