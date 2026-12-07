"""Validate the self-contained stone-trim payload before any saved asset changes."""
import hashlib
import json
import math
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/AluvianStoneTrim'
SMITH_ROOT=ROOT.with_name('AluvianSmithTrim')
FLETCHER_ROOT=ROOT.with_name('AluvianFletcherTrim')
MAGE_ROOT=ROOT.with_name('AluvianMageTrim')
STORE_ROOT=ROOT.with_name('AluvianStoreQuoins')


def load(root=ROOT,*,source_model='0x01000827'):
    root=Path(root)
    prefix={'0x01000827':'Tailor','0x01000C1E':'Smith','0x01000830':'Fletcher',
            '0x0100082E':'Mage','0x01000A2B':'Store'}.get(source_model)
    manifest=json.loads((root/'payload.json').read_text(encoding='ascii'))
    if (not prefix or manifest['schema']!='mattekar.aluvian-stone-trim.v1' or
            manifest['spdx_license']!='MIT' or manifest['source_model']!=source_model):
        raise ValueError('Unsupported Aluvian stone-trim payload')
    raw=(root/'trim.mesh.json').read_bytes()
    if hashlib.sha256(raw).hexdigest()!=manifest['sha256']:
        raise ValueError('Aluvian stone-trim hash mismatch')
    parts=json.loads(raw)
    roles=(('Quoins','Mortar') if prefix=='Store' else
           ('Quoins','Plinth','Mortar','Frames') if prefix in ('Fletcher','Mage') else ('Quoins','Plinth','Mortar'))
    if set(parts)!={prefix+role for role in roles}:
        raise ValueError('Unexpected stone-trim parts')
    if prefix=='Fletcher' and hashlib.sha256((root/'head.hlsl').read_bytes()).hexdigest()!=manifest.get('head_sha256'):
        raise ValueError('Fletcher head shader hash mismatch')
    if prefix=='Mage':
        for name in ('head','brace'):
            if hashlib.sha256((root/(name+'.hlsl')).read_bytes()).hexdigest()!=manifest.get(name+'_sha256'):
                raise ValueError('Mage '+name+' shader hash mismatch')
    for name,data in parts.items():
        count=len(data['vertices'])
        indices=data['triangles']
        if not 0<count<=45000 or not indices or len(indices)%3 or len(indices)>45000:
            raise ValueError('Invalid geometry budget: '+name)
        if any(type(i)!=int or not 0<=i<count for i in indices):
            raise ValueError('Invalid indices: '+name)
        for channel,width in (('vertices',3),('colors',4),('uvs',2)):
            if len(data[channel])!=count or any(len(row)!=width or
                    any(not math.isfinite(v) for v in row) for row in data[channel]):
                raise ValueError('Invalid vertex channel: '+name)
        for start in range(0,len(indices),3):
            a,b,c=(data['vertices'][i] for i in indices[start:start+3])
            u,v=([p[j]-a[j] for j in range(3)] for p in (b,c))
            cross=(u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])
            if sum(x*x for x in cross)<=1e-10:
                raise ValueError('Degenerate triangle: '+name)
    return parts


if __name__=='__main__':
    print('ALUVIAN_STONE_VALIDATED',{name:len(data['triangles'])//3 for name,data in load().items()})
