"""Public white-barked palm payload and native Setup/direct-GfxObj routes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/BeachPalm'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/BeachPalm'
MESH_PATH=ASSET_ROOT+'/SM_BeachPalm.SM_BeachPalm'
RECIPE='mattekar-white-barked-palm-v1'
IDENTITIES={0x020004B1,0x01000D37}


def validate_source(source=SOURCE):
    manifest=json.loads((source/'payload.json').read_bytes())
    if (manifest.get('schema')!='mattekar.beach-palm-payload.v1'
            or manifest.get('spdx_license')!='MIT' or manifest.get('provenance')!='ProjectAuthored'
            or set(manifest.get('files',{}))!={'palm.mesh.json','palm.hlsl'}):
        raise ValueError('Invalid palm payload identity/license/files')
    for name,digest in manifest['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Palm payload hash mismatch: '+name)
    data=json.loads((source/'palm.mesh.json').read_bytes())
    if (data.get('schema')!='mattekar.beach-palm.v1' or data.get('spdx_license')!='MIT'
            or data.get('provenance')!='ProjectAuthored' or data.get('generated_collision')!='None'
            or data.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or {int(value,16) for value in data.get('native_identities',[])}!=IDENTITIES
            or len(data.get('lods',[]))!=5):
        raise ValueError('Invalid palm geometry identity/license/routes')
    screens=data.get('screen_sizes',[])
    if (len(screens)!=5 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
            or any(a<=b for a,b in zip(screens,screens[1:]))):
        raise ValueError('Invalid palm LOD screen sizes')
    previous=20001
    for geometry in data['lods']:
        points,indices=geometry['vertices'],geometry['triangles']
        if (not points or not indices or len(indices)%3 or not 0<len(indices)//3<previous
                or len(points)>20000 or any(type(i)!=int or not 0<=i<len(points) for i in indices)):
            raise ValueError('Invalid palm topology/budget')
        previous=len(indices)//3
        for channel,width in (('vertices',3),('colors',4),('uvs',2)):
            if len(geometry[channel])!=len(points) or any(len(p)!=width or any(not math.isfinite(v) for v in p) for p in geometry[channel]):
                raise ValueError('Invalid palm vertex channel '+channel)
        for point,color,uv in zip(points,geometry['colors'],geometry['uvs']):
            if uv[0]<2:
                height=max(0,min(1,(point[2]-250)/575))
                if color[3]!=0 or math.hypot(*point[:2])+6*height*height*(3-2*height)>=40:
                    raise ValueError('Palm moving trunk escaped native collision')
    if previous>=600:
        raise ValueError('Palm distant LOD exceeds budget')
    return data


def build_specs():
    data=validate_source()
    source_hash=hashlib.sha256((SOURCE/'payload.json').read_bytes()).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    records,bundles=[],[]
    for identity in data['native_identities']:
        model=int(identity,16)
        kind=catalog.AssetKind.GFX_OBJ if model>>24==1 else catalog.AssetKind.SETUP
        record=catalog.RecordSpec(payload_key=project('white-barked-palm-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(model)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),bundle_key=project('palm-for-'+identity.lower()),
            source_hash=source_hash,authoring_hash=source_hash,recipe_id=RECIPE,recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,provides_contract='WorldArtSetupMeshV1',
            provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
