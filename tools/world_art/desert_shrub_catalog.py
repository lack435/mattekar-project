"""Approved giant desert shrub and its native World Art setup bindings."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/DesertShrubs'
ASSET = 'giant-desert-shrub'
MESH_PATH = f'/Game/Mattekar/Rendition/WorldArt/DesertShrubs/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
SETUPS = (0x020002F6, 0x02001C35)
RECIPE = 'mattekar-giant-desert-shrub-v1'
CONTRACT = 'WorldArtSetupMeshV1'


def validate_source(source=SOURCE):
    base = None
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        if (record['asset_id']!=name or record['provenance']!='ProjectAuthored'
                or record['spdx_license']!='MIT'
                or {int(value,16) for value in record['target_setups']}!=set(SETUPS)
                or record['integration']['generated_collision']!='None'):
            raise ValueError('Invalid giant shrub payload identity/license: '+name)
        for suffix,key in (('.glb','export'),('.mesh.json','promotion')):
            if hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest()!=record[key]['sha256']:
                raise ValueError('Giant shrub payload hash mismatch: '+name+suffix)
        if level==0:
            base = record
    for filename,digest in ((base['needle_atlas']['file'],base['needle_atlas']['sha256']),
                            (base['leaf_surface']['normal_file'],base['leaf_surface']['normal_sha256'])):
        if hashlib.sha256((source/filename).read_bytes()).hexdigest()!=digest:
            raise ValueError('Giant shrub leaf map hash mismatch: '+filename)
    return base


def build_specs():
    validate_source()
    records,bundles = [],[]
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    def lineage(role):
        return hashlib.sha256('\0'.join((RECIPE,CONTRACT,MESH_PATH,role)).encode('ascii')).digest()
    for setup in SETUPS:
        bundle_slug = ASSET if setup==SETUPS[0] else f'{ASSET}-for-{setup:08x}'
        record = catalog.RecordSpec(
            payload_key=project(ASSET+'-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(setup)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(MESH_PATH,),bundle_key=project(bundle_slug),
            source_hash=lineage('source-v1'),authoring_hash=lineage('authoring-v1'),
            recipe_id=RECIPE,recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract=CONTRACT,provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1 << int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
