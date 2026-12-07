"""The Wai Jhou entrance sign owns one World Art setup, including its distant views."""
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.world_art.academy_banner_catalog import content_hash

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/WorldArt/Signs/WaiJhou'
ASSET = 'wai-jhou-shaped'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Signs/WaiJhou'
MESH = f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}.{ASSET}'
SETUP = 0x02000F44


def validated_digest():
    record = json.loads((SOURCE / 'provenance.json').read_bytes())
    digest = content_hash(SOURCE / (ASSET + '.glb'))
    if (record['asset'] != ASSET or record['target_setup'] != f'0x{SETUP:08X}'
            or record['status'] != 'accepted' or record['provenance'] != 'ProjectAuthored'
            or record['spdx_license'] != 'MIT' or record['sha256'] != digest):
        raise ValueError('Wai Jhou sign source differs from its accepted payload')
    return bytes.fromhex(digest)


def build_specs():
    digest = validated_digest()
    def project(name):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(name))
    record = catalog.RecordSpec(
        payload_key=project('wai-jhou-sign-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                    catalog.AssetIdentity.did32(SETUP)),
        family=catalog.PresentationFamily.WORLD_ART, rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh', paths=(MESH,), bundle_key=project('wai-jhou-sign'),
        source_hash=digest, authoring_hash=digest, recipe_id='wai-jhou-entrance-sign', recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1', provides_contract_revision=1)
    bundle = catalog.BundleSpec(key=record.bundle_key, rendition=record.rendition,
                                family_mask=1 << int(record.family),
                                members=(catalog.BundleMemberSpec(record.core_id()),),
                                recipe_id=record.recipe_id, recipe_revision=record.recipe_revision)
    return (record,), (bundle,)
