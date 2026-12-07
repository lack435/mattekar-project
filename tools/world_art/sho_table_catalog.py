"""Accepted low Sho timber table, selected by its complete native Setup."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Sho/LowTable'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/LowTable'
MESH_PATH=ASSET_ROOT+'/SM_LowTable.SM_LowTable'
MATERIAL_PATH=ASSET_ROOT+'/M_LowTable'
IDENTITY=0x020003BA
TEXTURES={pin:'/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/T_bench_wood_'+name
          for pin,name in [('Plate','base'),('Relief','relief'),('Rough','roughness')]}


def validate_source(source=SOURCE):
    source=Path(source)
    payload=json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema')!='mattekar.sho-low-table.v1' or payload.get('native_identity')!='020003BA'
            or payload.get('spdx_license')!='MIT' or payload.get('provenance')!='ProjectAuthored'
            or payload.get('generated_collision')!='None'
            or payload.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or set(payload.get('files',{}))!={'table.mesh.json','wood.hlsl','reuse.json'}):
        raise ValueError('Invalid table identity/license/files')
    for name,digest in payload['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Table payload hash mismatch: '+name)
    if json.loads((source/'reuse.json').read_bytes())!=TEXTURES:
        raise ValueError('Unexpected shared table textures')
    data=json.loads((source/'table.mesh.json').read_bytes())
    sizes=data.get('screen_sizes',[])
    if (data.get('source_id')!='020003BA' or data.get('coordinate_system')!='UE-local-centimetres'
            or len(data.get('lods',[]))!=3 or sizes!=payload.get('screen_sizes')
            or len(sizes)!=3 or sizes[0]!=1 or any(not math.isfinite(v) or not 0<v<=1 for v in sizes)
            or any(a<=b for a,b in zip(sizes,sizes[1:]))):
        raise ValueError('Invalid table geometry identity/LODs')
    previous=5001
    for level,expected in zip(data['lods'],payload.get('triangles',[]),strict=True):
        vertices,indices=level['vertices'],level['triangles']
        if (not vertices or not indices or len(vertices)>10000 or len(indices)!=expected*3
                or not 0<expected<previous or any(type(i)!=int or not 0<=i<len(vertices) for i in indices)):
            raise ValueError('Invalid table topology/budget')
        previous=expected
        for name,width in [('vertices',3),('uvs',2),('colors',4)]:
            if len(level[name])!=len(vertices) or any(len(row)!=width or not all(math.isfinite(v) for v in row) for row in level[name]):
                raise ValueError('Invalid table vertex channel: '+name)
        low=[min(p[i] for p in vertices) for i in range(3)]
        high=[max(p[i] for p in vertices) for i in range(3)]
        if low[0]<-91.1 or high[0]>91.1 or low[1]<-40.1 or high[1]>40.1 or abs(low[2])>.01 or abs(high[2]-42)>.01:
            raise ValueError('Table escaped its native envelope/support plane')
        volume=0
        for i in range(0,len(indices),3):
            a,b,c=[vertices[j] for j in indices[i:i+3]]
            u,v=[b[j]-a[j] for j in range(3)],[c[j]-a[j] for j in range(3)]
            cross=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]]
            if sum(x*x for x in cross)<1.e-12:
                raise ValueError('Degenerate table triangle')
            volume+=sum(a[j]*cross[j] for j in range(3))/6
        if volume>=0:
            raise ValueError('Table requires clockwise front faces')
        if any(not 0<=r<=1 or g not in (0,1) or b not in (0,1) or a!=1 for r,g,b,a in level['colors']):
            raise ValueError('Invalid table material channels')
    return payload,data


def build_specs():
    payload,_=validate_source(SOURCE)
    digest=hashlib.sha256(json.dumps(payload,sort_keys=True,separators=(',',':')).encode('ascii')).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    record=catalog.RecordSpec(payload_key=project('sho-low-table-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(IDENTITY)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),
        bundle_key=project('sho-low-table-for-020003ba'),source_hash=digest,authoring_hash=digest,
        recipe_id='mattekar-sho-low-table-v1',recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
    bundle=catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,family_mask=1<<int(record.family),
        members=(catalog.BundleMemberSpec(record.core_id()),),recipe_id=record.recipe_id,recipe_revision=1)
    return (record,),(bundle,)
