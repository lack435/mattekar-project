"""Accepted hanging hide for the native Academy banner setup."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

ASSET = 'academy-hanging-banner'
SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/AcademyBanner'
ROOT = '/Game/Mattekar/Rendition/WorldArt/AcademyBanner'
MESH = ROOT+'/'+ASSET+'/StaticMeshes/'+ASSET


def content_hash(path):
    data = path.read_bytes()
    if data.startswith(b'version https://git-lfs.github.com/spec/v1\n'):
        for line in data.decode('ascii').splitlines():
            if line.startswith('oid sha256:'):
                return line.removeprefix('oid sha256:')
        raise ValueError('Banner LFS pointer has no content hash')
    return hashlib.sha256(data).hexdigest()


def validate_source(source=SOURCE):
    source = Path(source)
    for level in range(4):
        name = ASSET+('-lod'+str(level) if level else '')
        record = json.loads((source/(name+'.provenance.json')).read_bytes())
        if (record['status'] != 'accepted' or record['target_setups'] != ['0x02000186']
                or record['provenance'] != 'ProjectAuthored' or record['spdx_license'] != 'MIT'):
            raise ValueError('Expected accepted authored banner provenance')
        items = [record['export'],record['promotion'],record['material_recipe'],*record['textures'].values()]
        for item in items:
            path = source/item['relative_path']
            if path.parent != source or content_hash(path) != item['sha256']:
                raise ValueError('Banner payload hash/path mismatch: '+path.name)
    return json.loads((source/(ASSET+'.provenance.json')).read_bytes())


def build_specs():
    record = validate_source()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,catalog.AssetIdentity.project_slug(slug))
    digest = hashlib.sha256(('mattekar-academy-hanging-banner-v3\0'+MESH).encode('ascii')).digest()
    spec = catalog.RecordSpec(payload_key=project(ASSET+'-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(0x02000186)),
        family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh',paths=(MESH+'.'+ASSET,),bundle_key=project(ASSET),
        source_hash=digest,authoring_hash=digest,recipe_id='mattekar-academy-hanging-banner-v3',
        recipe_revision=record['authored_revision'],provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
        license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
    bundle = catalog.BundleSpec(key=spec.bundle_key,rendition=spec.rendition,family_mask=1<<int(spec.family),
        members=(catalog.BundleMemberSpec(spec.core_id()),),recipe_id=spec.recipe_id,recipe_revision=spec.recipe_revision)
    return (spec,),(bundle,)
