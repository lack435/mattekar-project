"""Cohesive authored cactus family and native World Art setup bindings."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/DesertCacti'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/DesertCacti'
SETUPS = {'small': 0x0200032B, 'medium': 0x02000247, 'tall': 0x0200032C}
RECIPE = 'mattekar-desert-cactus-family-v1'
CONTRACT = 'WorldArtSetupMeshV1'


def mesh_path(size):
    asset = 'desert-cactus-'+size
    return f'{ASSET_ROOT}/{asset}/StaticMeshes/{asset}.{asset}'


def validate_source(source=SOURCE):
    records = {}
    for size, setup in SETUPS.items():
        for level in range(4):
            asset = 'desert-cactus-'+size+('-lod'+str(level) if level else '')
            record = json.loads((source/(asset+'.provenance.json')).read_bytes())
            if (record['asset_id'] != asset or int(record['target_setup'], 16) != setup
                    or record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT'
                    or record['integration']['generated_collision'] != 'None'):
                raise ValueError('Invalid cactus payload identity/license: '+asset)
            for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
                if hashlib.sha256((source/(asset+suffix)).read_bytes()).hexdigest() != record[key]['sha256']:
                    raise ValueError('Cactus payload hash mismatch: '+asset+suffix)
            if level == 0:
                records[size] = record
    for name in ('cactus-skin-fields', 'cactus-cork-normal'):
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        if (record['asset_id'] != name or record['provenance'] != 'ProjectAuthored'
                or record['spdx_license'] != 'MIT' or record['repeat_height_m'] != 4):
            raise ValueError('Invalid cactus skin identity/license: '+name)
        if hashlib.sha256((source/(name+'.png')).read_bytes()).hexdigest() != record['export']['sha256']:
            raise ValueError('Cactus skin hash mismatch: '+name)
    return records


def build_specs():
    records, bundles = [], []
    for size, provenance in validate_source().items():
        asset, path = provenance['asset_id'], mesh_path(size)
        def project(slug):
            return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                    catalog.AssetIdentity.project_slug(slug))
        def lineage(role):
            return hashlib.sha256('\0'.join((RECIPE, CONTRACT, path, role)).encode('ascii')).digest()
        record = catalog.RecordSpec(
            payload_key=project(asset+'-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(SETUPS[size])),
            family=catalog.PresentationFamily.WORLD_ART, rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh', paths=(path,), bundle_key=project(asset),
            source_hash=lineage('source-v1'), authoring_hash=lineage('authoring-v1'),
            recipe_id=RECIPE, recipe_revision=1, provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT', relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract=CONTRACT, provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key, rendition=catalog.Rendition.REMASTERED,
            family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
            members=(catalog.BundleMemberSpec(record.core_id()),), recipe_id=RECIPE, recipe_revision=1))
    return tuple(records), tuple(bundles)
