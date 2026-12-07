"""Validated authored vent inputs and its permanent World Art setup route."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/VolcanicVent'
ROOT='/Game/Mattekar/Rendition/WorldArt/VolcanicVent'
ASSET='volcanic-vent'
MESH_PATH=f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
CONTRACT='WorldArtSetupMeshV1'
RECIPE='mattekar-volcanic-vent-v1'


def content_digest(path):
    data=path.read_bytes()
    if data.splitlines()[:1]==[b'version https://git-lfs.github.com/spec/v1']:
        for line in data.decode('ascii').splitlines():
            if line.startswith('oid sha256:'):
                value=line.removeprefix('oid sha256:')
                if len(value)==64 and all(c in '0123456789abcdef' for c in value):return value
        raise ValueError('Invalid vent LFS pointer: '+path.name)
    return hashlib.sha256(data).hexdigest()


def validate_source(source=SOURCE):
    source=Path(source).resolve();record=json.loads((source/'payload.json').read_bytes())
    if (record.get('schema')!='mattekar.volcanic-vent.v1' or record.get('asset_id')!=ASSET
            or record.get('target_setup')!='02000840' or record.get('provenance')!='ProjectAuthored'
            or record.get('spdx_license')!='MIT' or record.get('generated_collision')!='None'
            or record.get('coordinate_system')!='BlenderZUpRightHanded' or record.get('units')!='meters'):
        raise ValueError('Invalid volcanic vent identity, license or collision contract')
    names=[ASSET+('-lod'+str(level) if level else '')+'.glb' for level in range(4)]
    expected=set(names)|{'rock.hlsl','lava.hlsl','vent-crust-surface.png'}
    if set(record.get('files',{}))!=expected or len(record.get('lods',[]))!=4:
        raise ValueError('Incomplete volcanic vent payload')
    for name,digest in record['files'].items():
        if content_digest(source/name)!=digest:raise ValueError('Vent source hash mismatch: '+name)
    screens=record['screen_sizes']
    if (len(screens)!=4 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
            or any(a<=b for a,b in zip(screens,screens[1:]))):
        raise ValueError('Invalid vent LOD switch sizes')
    previous=24001
    for level,(name,lod,budget) in enumerate(zip(names,record['lods'],(24000,12000,5000,1600))):
        count=lod['triangles'];sections=lod['material_triangles']
        if (lod['file']!=name or lod['sha256']!=record['files'][name] or type(count)!=int
                or not 0<count<previous or count>budget or len(sections)!=2
                or any(type(v)!=int or v<=0 for v in sections) or sum(sections)!=count):
            raise ValueError('Invalid vent LOD geometry/section budget: '+str(level))
        previous=count
    return record


def build_specs(source=SOURCE):
    validate_source(source)
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    def lineage(role):
        return hashlib.sha256('\0'.join((RECIPE,CONTRACT,MESH_PATH,role)).encode('ascii')).digest()
    record=catalog.RecordSpec(payload_key=project('volcanic-vent-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                   catalog.AssetIdentity.did32(0x02000840)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),bundle_key=project(ASSET),
        source_hash=lineage('source-v1'),authoring_hash=lineage('authoring-v1'),
        recipe_id=RECIPE,recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
        license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract=CONTRACT,provides_contract_revision=1)
    bundle=catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
        family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=RECIPE,recipe_revision=1)
    return (record,),(bundle,)
