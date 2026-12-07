"""Accepted crystalline pillar payload validation and World Art setup bindings."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / (
    'ue/SourceArt/Mattekar/Rendition/WorldArt/VolcanicCrystallinePillars')
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/VolcanicCrystallinePillars'
RECIPE_ID = 'mattekar-volcanic-crystalline-pillars-v1'
CONTRACT = 'WorldArtSetupMeshV1'
SETUPS = {
    'short': 0x02000D66,
    'medium': 0x02000D67,
    'tall': 0x02000D68,
    'obelisk': 0x020003C1,
    'obelisk-tip': 0x02001790,
    'obelisk-side-half': 0x02001799,
    'obelisk-side-full': 0x0200179A,
}
# Both setups use the upright part frame. 0x020015CE is also a server-spawned creature.
OBELISK_ALIASES = (0x02000B2C, 0x020015CE)


def mesh_path(size):
    name = 'volcanic_glass_' + size.replace('-', '_')
    return f'{ASSET_ROOT}/{name}.{name}'


def _lineage_hash(recipe, path, role):
    """A record's stable authoring lineage (ADR 0028): its recipe, contract, runtime path and role. The
    exact payload bytes stay pinned in the provenance file, so a re-export does not re-key its Base record."""
    return hashlib.sha256('\0'.join((recipe, CONTRACT, path, role)).encode('ascii')).digest()


def validate_source(source=SOURCE):
    """Check the exact import inputs before asset creation or catalog publication."""
    records = {}
    for size in SETUPS:
        asset = 'volcanic-glass-' + size
        record = json.loads((source / (asset + '.provenance.json')).read_bytes())
        if (record['asset_id'] != asset or record['status'] != 'integrated'
                or record['provenance'] != 'ProjectAuthored'
                or record['spdx_license'] != 'MIT' or not record['authors']
                or record['integration']['generated_collision'] != 'None'):
            raise ValueError('Invalid crystalline pillar provenance: ' + asset)
        for entry in (record['promotion'], record['export'], record['preview_import'],
                      *record['textures'].values()):
            path = source / Path(entry['relative_path']).name
            if hashlib.sha256(path.read_bytes()).hexdigest() != entry['sha256']:
                raise ValueError('Crystalline pillar payload hash mismatch: ' + path.name)
        records[size] = record
    return records


def build_specs(source=SOURCE):
    records, bundles = [], []
    validated = validate_source(source)

    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))

    routes = [(size, setup, '') for size, setup in SETUPS.items()]
    routes.extend(('obelisk', setup, f'-{setup:08x}') for setup in OBELISK_ALIASES)
    for size, setup, alias_suffix in routes:
        asset = validated[size]['asset_id'] + alias_suffix
        path = mesh_path(size)
        bundle_key = project(asset)
        record = catalog.RecordSpec(
            payload_key=project(asset + '-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(setup)),
            family=catalog.PresentationFamily.WORLD_ART,
            rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh', paths=(path,),
            bundle_key=bundle_key,
            source_hash=_lineage_hash(RECIPE_ID, path, 'source-v1'),
            authoring_hash=_lineage_hash(RECIPE_ID, path, 'authoring-v1'),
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
