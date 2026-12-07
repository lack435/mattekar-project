"""Fit the accepted cottage stone bed to the shared window opening frames."""
import hashlib
import json
from pathlib import Path

from holtburg_tavern_exterior_geometry import empty

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/CottageProps'


def cottage_sill():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    raw = (SOURCE / 'cottage.json').read_bytes()
    if hashlib.sha256(raw).hexdigest() != manifest['files']['cottage.json']:
        raise ValueError('Cottage sill payload hash mismatch')
    return json.loads(raw)['parts']['sill']


def without_stone(data):
    """Remove the old bed and corbels, including the flat inner reveal."""
    indices = data['triangles']
    triangles = [index for start in range(0, len(indices), 3)
                 if not .25 < data['colors'][indices[start]][3] < .75
                 for index in indices[start:start+3]]
    keep = sorted(set(triangles))
    remap = {old: new for new, old in enumerate(keep)}
    result = {key: [data[key][i] for i in keep] for key in ('vertices', 'colors', 'uvs')}
    result['triangles'] = [remap[i] for i in triangles]
    return result


def fit(template, width, wall_depth=14):
    """Reuse authored geometry; keep physical UV scale after fitting its width.

    Cottage local -X faces out; surround local -Y faces out. Preserve the
    projecting lip and fit the corbels to the host wall plane, shortening the
    concealed rear extension to the shared 38 cm reveal. Source opening and
    collision remain untouched.
    """
    data = empty()
    for x, y, z in template['vertices']:
        depth = x + 439
        depth = (-16 + (depth+16)*(wall_depth+16)/30 if depth <= 14 else
                 wall_depth + (depth-14)*(38-wall_depth)/52.3)
        across = 240-y
        if abs(across) <= 55:
            across *= width/110
        else:
            across = (1 if across > 0 else -1) * (width/2 + abs(across)-55)
        data['vertices'].append((across, depth, z-100))
    data['triangles'] = list(template['triangles'])
    data['colors'] = list(template['colors'])
    data['uvs'] = [None] * len(data['vertices'])
    for start in range(0, len(data['triangles']), 3):
        indices = data['triangles'][start:start+3]
        a, b, c = [data['vertices'][i] for i in indices]
        u = [b[i]-a[i] for i in range(3)]
        v = [c[i]-a[i] for i in range(3)]
        normal = (u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0])
        axis = max(range(3), key=lambda i: abs(normal[i]))
        for i in indices:
            x, y, z = data['vertices'][i]
            # Match the accepted shader's vertical-face atlas offset (.75 m).
            data['uvs'][i] = ((width/2+x)/100, y/100) if axis == 2 else (
                (y/100, 1+z/100) if axis == 0 else ((width/2+x)/100, 1+z/100))
    return data
