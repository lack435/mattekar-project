"""Project-authored drag marks and their Remastered per-icon providers."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/UI/DropMarks'
ASSET_ROOT = '/Game/Mattekar/UI/DropMarks'
RECIPE_ID = 'remastered-drop-marks'
# Raise only when the recipe or the provider contract changes; a repaint moves provenance.json's
# authored_revision, which stays out of Base identity (ADR 0028).
RECIPE_REVISION = 1


def _lineage_hash(path, kind):
    """A mark's stable authoring lineage (ADR 0028); its exact bytes stay pinned in provenance.json."""
    return hashlib.sha256('\0'.join((RECIPE_ID, 'InterfaceArtIconV1', path, kind)).encode('ascii')).digest()


def validate_source(source=SOURCE):
    manifest = json.loads((source / 'provenance.json').read_bytes())
    if (manifest['asset_id'] != 'remastered-drop-marks'
            or manifest['provenance'] != 'ProjectAuthored'
            or manifest['spdx_license'] != 'MIT' or not manifest['authors']):
        raise ValueError('Invalid drag-mark provenance')
    for mark in manifest['textures']:
        path = source / mark['file']
        if hashlib.sha256(path.read_bytes()).hexdigest() != mark['sha256']:
            raise ValueError('Drag-mark payload hash mismatch: ' + path.name)
    return manifest


def texture_path(name):
    name = 'T_Drop_' + name.replace('-', '_')
    return f'{ASSET_ROOT}/{name}.{name}'


def build_specs(source=SOURCE):
    manifest = validate_source(source)
    records, bundles = [], []
    for mark in manifest['textures']:
        def project(slug):
            return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.ICON,
                                    catalog.AssetIdentity.project_slug(slug))
        slug = 'remastered-drop-' + mark['name']
        bundle_key = project(slug)
        path = texture_path(mark['name'])
        record = catalog.RecordSpec(
            payload_key=project(slug + '-payload'),
            target_key=catalog.AssetKey(
                catalog.Namespace.AC_PORTAL, catalog.AssetKind.ICON,
                catalog.AssetIdentity.did32(int(mark['did'], 16)),
                (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, 'item'),)),
            family=catalog.PresentationFamily.INTERFACE_ART,
            rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.Texture2D', paths=(path,),
            bundle_key=bundle_key,
            source_hash=_lineage_hash(path, 'source-v1'),
            authoring_hash=_lineage_hash(path, 'authoring-v1'),
            recipe_id=RECIPE_ID, recipe_revision=RECIPE_REVISION,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='InterfaceArtIconV1', provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(
            key=bundle_key, rendition=record.rendition,
            family_mask=1 << int(record.family),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=record.recipe_id, recipe_revision=record.recipe_revision))
    return tuple(records), tuple(bundles)
