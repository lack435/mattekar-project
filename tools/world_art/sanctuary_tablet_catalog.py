"""Accepted Sanctuary tablet: exact native setup route and public source payload."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/SanctuaryTablet'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryTablet'
MESH_PATH=ASSET_ROOT+'/SM_Tablet.SM_Tablet'
MATERIAL_PATH=ASSET_ROOT+'/M_Stone'
STONE_TEXTURE='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone'
IDENTITY=0x02000417


def validate_source(source=None):
    source=Path(source) if source is not None else SOURCE
    metadata=json.loads((source/'payload.json').read_bytes())
    if (metadata.get('schema')!='mattekar.sanctuary-tablet-payload.v1'
            or metadata.get('native_identity')!='02000417'
            or metadata.get('provenance')!='ProjectAuthored' or metadata.get('spdx_license')!='MIT'
            or metadata.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or metadata.get('generated_collision')!='None'
            or metadata.get('material_texture')!=STONE_TEXTURE
            or set(metadata.get('files',{}))!={'tablet.mesh.json','stone.hlsl'}):
        raise ValueError('Invalid Sanctuary tablet payload identity/license/files')
    for name,digest in metadata['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Sanctuary tablet payload hash mismatch: '+name)
    data=json.loads((source/'tablet.mesh.json').read_bytes())
    if (data.get('schema')!='mattekar.sanctuary-tablet.v1'
            or data.get('native_identity')!='02000417'
            or data.get('provenance')!='ProjectAuthored' or data.get('spdx_license')!='MIT'
            or len(data.get('lods',[]))!=4):
        raise ValueError('Invalid Sanctuary tablet geometry identity/license/LODs')
    previous=30001
    for geometry in data['lods']:
        points,indices=geometry['vertices'],geometry['triangles']
        if (not points or len(points)>20000 or not indices or len(indices)%3
                or not 0<len(indices)//3<previous
                or any(type(i) is not int or not 0<=i<len(points) for i in indices)):
            raise ValueError('Invalid Sanctuary tablet topology/budget')
        previous=len(indices)//3
        for name,width in [('vertices',3),('colors',4),('uvs',2)]:
            if len(geometry[name])!=len(points) or any(
                    len(row)!=width or any(not math.isfinite(v) for v in row) for row in geometry[name]):
                raise ValueError('Invalid Sanctuary tablet vertex channel: '+name)
        if any(not 0<=value<=1 for color in geometry['colors'] for value in color):
            raise ValueError('Invalid Sanctuary tablet retention mask')
    if previous>2500:
        raise ValueError('Sanctuary tablet distant LOD exceeds budget')
    return data


def build_specs():
    validate_source()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    digest=hashlib.sha256((SOURCE/'payload.json').read_text(encoding='ascii').encode('ascii')).digest()
    record=catalog.RecordSpec(
        payload_key=project('sanctuary-tablet-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                    catalog.AssetIdentity.did32(IDENTITY)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),
        bundle_key=project('sanctuary-tablet-for-02000417'),source_hash=digest,authoring_hash=digest,
        recipe_id='mattekar-sanctuary-tablet-v1',recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
    bundle=catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
                              family_mask=1<<int(record.family),
                              members=(catalog.BundleMemberSpec(record.core_id()),),
                              recipe_id=record.recipe_id,recipe_revision=1)
    return (record,),(bundle,)
