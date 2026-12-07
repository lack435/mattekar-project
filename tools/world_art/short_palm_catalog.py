"""Self-contained short/slender palm payloads and native visual routes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt'
ROOT='/Game/Mattekar/Rendition/WorldArt/BeachPalm/'
FAMILIES=(
    dict(name='SmallPalm',folder='SmallPalm',shader='palm.hlsl',identities=('020004B2','010014BB'),radius=50,height=200),
    dict(name='SlenderPalmBanded',folder='SlenderPalm',shader='banded.hlsl',identities=('020004BC','010014E5'),radius=12.5,height=150),
    dict(name='SlenderPalmBrown',folder='SlenderPalm',shader='brown.hlsl',identities=('020004BB','010009F1'),radius=12.5,height=150),
)


def mesh_path(family):
    return ROOT+family['folder']+'/SM_'+family['name']+'.SM_'+family['name']


def material_path(family):
    return ROOT+family['folder']+'/M_'+family['name']


def validate_source(family,source=SOURCE):
    folder=source/family['folder'];manifest=json.loads((folder/'payload.json').read_bytes())
    files={'palm.mesh.json','palm.hlsl'} if family['folder']=='SmallPalm' else {'palm.mesh.json','banded.hlsl','brown.hlsl'}
    if (manifest.get('schema')!='mattekar.short-palm-payload.v1' or manifest.get('spdx_license')!='MIT'
            or manifest.get('provenance')!='ProjectAuthored' or set(manifest.get('files',{}))!=files):
        raise ValueError('Invalid short palm payload identity/license/files')
    for name,digest in manifest['files'].items():
        if hashlib.sha256((folder/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Short palm payload hash mismatch: '+name)
    data=json.loads((folder/'palm.mesh.json').read_bytes())
    expected={identity for f in FAMILIES if f['folder']==family['folder'] for identity in f['identities']}
    if (data.get('schema')!='mattekar.short-palm-runtime.v1' or data.get('spdx_license')!='MIT'
            or data.get('provenance')!='ProjectAuthored' or data.get('generated_collision')!='None'
            or data.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or set(data.get('native_identities',[]))!=expected or len(data.get('lods',[]))!=5):
        raise ValueError('Invalid short palm geometry identity/license/routes')
    screens=data.get('screen_sizes',[])
    if (len(screens)!=5 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
            or any(a<=b for a,b in zip(screens,screens[1:]))):
        raise ValueError('Invalid short palm screen sizes')
    previous=16001
    for geometry in data['lods']:
        points,indices=geometry['vertices'],geometry['triangles']
        if (not points or not indices or len(indices)%3 or not 0<len(indices)//3<previous
                or len(points)>16000 or any(type(i)!=int or not 0<=i<len(points) for i in indices)):
            raise ValueError('Invalid short palm topology/budget')
        previous=len(indices)//3
        for channel,width in (('vertices',3),('colors',4),('uvs',2)):
            if len(geometry[channel])!=len(points) or any(len(p)!=width or any(not math.isfinite(v) for v in p) for p in geometry[channel]):
                raise ValueError('Invalid short palm channel '+channel)
        for point,color,uv in zip(points,geometry['colors'],geometry['uvs']):
            if any(not 0<=v<=1 for v in color):raise ValueError('Invalid short palm color/flexibility')
            if uv[0]<2 or uv[0]>=6:
                if color[3]!=0 or math.hypot(*point[:2])>=family['radius'] or point[2]>family['height']:
                    raise ValueError('Short palm wood escaped native collision')
        if min(p[2] for p in points)>=-10:raise ValueError('Short palm roots must be buried')
    if previous>=500:raise ValueError('Short palm distant budget')
    return data


def build_specs():
    records,bundles=[],[]
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    for family in FAMILIES:
        validate_source(family)
        digest=hashlib.sha256((SOURCE/family['folder']/'payload.json').read_bytes()).digest()
        for identity in family['identities']:
            model=int(identity,16);kind=catalog.AssetKind.GFX_OBJ if model>>24==1 else catalog.AssetKind.SETUP
            record=catalog.RecordSpec(payload_key=project(family['name'].lower()+'-payload'),
                target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(model)),
                family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
                expected_class='/Script/Engine.StaticMesh',paths=(mesh_path(family),),
                bundle_key=project('short-palm-for-'+identity.lower()),source_hash=digest,authoring_hash=digest,
                recipe_id='mattekar-short-palms-v1',recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
                license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
                provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
            records.append(record)
            bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
                family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
                recipe_id=record.recipe_id,recipe_revision=1))
    return tuple(records),tuple(bundles)
