"""Accepted deadwood payload validation and World Art setup bindings."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / (
    'ue/SourceArt/Mattekar/Rendition/WorldArt/VolcanicDeadwood')
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/VolcanicDeadwood'
RECIPE_ID = 'mattekar-volcanic-dead-trees-v1'
CONTRACT = 'WorldArtSetupMeshV1'
SETUPS = {'weathered-snag': 0x02000847, 'burnt-sapling': 0x020004C7}


def mesh_path(size):
    name = 'volcanic_' + size.replace('-', '_')
    return f'{ASSET_ROOT}/{name}.{name}'


def _lineage_hash(recipe, path, role):
    """A record's stable authoring lineage (ADR 0028): its recipe, contract, runtime path and role. The
    exact payload bytes stay pinned in the provenance file, so a re-export does not re-key its Base record."""
    return hashlib.sha256('\0'.join((recipe, CONTRACT, path, role)).encode('ascii')).digest()


def validate_source(source=SOURCE):
    """Check the exact import inputs before asset creation or catalog publication."""
    records = {}
    for size in SETUPS:
        asset = 'volcanic-' + size
        record = json.loads((source / (asset + '.provenance.json')).read_bytes())
        if (record['asset_id'] != asset or record['status'] != 'integrated'
                or record['provenance'] != 'ProjectAuthored'
                or record['spdx_license'] != 'MIT' or not record['authors']
                or record['integration']['generated_collision'] != 'None'):
            raise ValueError('Invalid deadwood provenance: ' + asset)
        for entry in (record['promotion'], record['export'], record['preview_import'],
                      *record['textures'].values()):
            path = source / Path(entry['relative_path']).name
            if hashlib.sha256(path.read_bytes()).hexdigest() != entry['sha256']:
                raise ValueError('Deadwood payload hash mismatch: ' + path.name)
        records[size] = record
    return records


def build_specs(source=SOURCE):
    records, bundles = [], []
    for size, provenance in validate_source(source).items():
        asset = provenance['asset_id']
        def project(slug):
            return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                    catalog.AssetIdentity.project_slug(slug))
        bundle_key = project(asset)
        record = catalog.RecordSpec(
            payload_key=project(asset + '-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(SETUPS[size])),
            family=catalog.PresentationFamily.WORLD_ART,
            rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh', paths=(mesh_path(size),),
            bundle_key=bundle_key,
            source_hash=_lineage_hash(RECIPE_ID, mesh_path(size), 'source-v1'),
            authoring_hash=_lineage_hash(RECIPE_ID, mesh_path(size), 'authoring-v1'),
            recipe_id=RECIPE_ID, recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract=CONTRACT, provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(
            key=bundle_key, rendition=catalog.Rendition.REMASTERED,
            family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=record.recipe_id, recipe_revision=record.recipe_revision))
    return tuple(records), tuple(bundles)
