"""Accepted glazed Sho urn, selected by its complete native Setup."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Sho/GlazedUrn'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/GlazedUrn'
MESH_PATH=ASSET_ROOT+'/SM_GlazedUrn.SM_GlazedUrn'
MATERIAL_PATH=ASSET_ROOT+'/M_GlazedUrn'
IDENTITY=0x02000293
TEXTURES={pin:ASSET_ROOT+'/'+name for pin,name in [('Plate','T_Glaze'),('Relief','T_Grain'),('Rough','T_Roughness')]}


def validate_source(source=SOURCE):
    source=Path(source)
    payload=json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema')!='mattekar.sho-glazed-urn.v1' or payload.get('native_identity')!='02000293'
            or payload.get('spdx_license')!='MIT' or payload.get('provenance')!='ProjectAuthored'
            or payload.get('generated_collision')!='None'
            or payload.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or set(payload.get('files',{}))!={'vase.mesh.json','glaze.hlsl','glaze.png','glaze-normal.png','glaze-roughness.png'}):
        raise ValueError('Invalid urn identity/license/files')
    for name,digest in payload['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Urn payload hash mismatch: '+name)
    data=json.loads((source/'vase.mesh.json').read_bytes())
    sizes=data.get('screen_sizes',[])
    if (data.get('source_id')!='02000293' or data.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or len(data.get('lods',[]))!=3 or sizes!=payload.get('screen_sizes')
            or len(sizes)!=3 or sizes[0]!=1 or any(not math.isfinite(v) or not 0<v<=1 for v in sizes)
            or any(a<=b for a,b in zip(sizes,sizes[1:]))):
        raise ValueError('Invalid urn geometry identity/LODs')
    previous=8001
    for level,expected in zip(data['lods'],payload.get('triangles',[]),strict=True):
        vertices,indices=level['vertices'],level['triangles']
        if (not vertices or not indices or len(vertices)>10000 or len(indices)!=expected*3
                or not 0<expected<previous or any(type(i)!=int or not 0<=i<len(vertices) for i in indices)):
            raise ValueError('Invalid urn topology/budget')
        previous=expected
        for name,width in [('vertices',3),('uvs',2),('colors',4)]:
            if len(level[name])!=len(vertices) or any(len(row)!=width or not all(math.isfinite(v) for v in row) for row in level[name]):
                raise ValueError('Invalid urn vertex channel: '+name)
        low=min(p[2] for p in vertices)
        high=max(p[2] for p in vertices)
        if any(abs(x)>42.1 or abs(y)>36.65 for x,y,z in vertices) or abs(low+69.55)>.001 or abs(high-69.55)>.001:
            raise ValueError('Urn escaped its accepted envelope/support plane')
        volume=0
        for i in range(0,len(indices),3):
            a,b,c=[vertices[j] for j in indices[i:i+3]]
            u,v=[b[j]-a[j] for j in range(3)],[c[j]-a[j] for j in range(3)]
            cross=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]]
            if sum(x*x for x in cross)<1.e-12:
                raise ValueError('Degenerate urn triangle')
            volume+=sum(a[j]*cross[j] for j in range(3))/6
        if volume>=0:
            raise ValueError('Urn requires clockwise front faces')
        if any(not 0<=r<=1 or g!=0 or b!=0 or a!=1 for r,g,b,a in level['colors']):
            raise ValueError('Invalid urn material channels')
    return payload,data


def build_specs():
    payload,_=validate_source(SOURCE)
    digest=hashlib.sha256(json.dumps(payload,sort_keys=True,separators=(',',':')).encode('ascii')).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    record=catalog.RecordSpec(payload_key=project('sho-glazed-urn-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(IDENTITY)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),
        bundle_key=project('sho-glazed-urn-for-02000293'),source_hash=digest,authoring_hash=digest,
        recipe_id='mattekar-sho-glazed-urn-v1',recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
    bundle=catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,family_mask=1<<int(record.family),
        members=(catalog.BundleMemberSpec(record.core_id()),),recipe_id=record.recipe_id,recipe_revision=1)
    return (record,),(bundle,)
