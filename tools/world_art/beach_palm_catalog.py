"""Public white-barked beach palm payloads (Form A + Form B) and native Setup/direct-GfxObj routes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/WorldArt/BeachPalm'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/BeachPalm'
MESH_PATH = ASSET_ROOT + '/SM_BeachPalm.SM_BeachPalm'
MESH_PATH_B = ASSET_ROOT + '/SM_BeachPalm_B.SM_BeachPalm_B'
RECIPE = 'mattekar-white-barked-palm-v4'
IDENTITIES = {0x020004B1, 0x01000D37}
FORMS = (
    ('beach-palm', MESH_PATH, None),
    ('beach-palm-v1', MESH_PATH_B, 1),
)
LOD_TRIANGLE_BUDGETS = (15520, 7872, 4376, 1324, 544)
LFS_POINTER = b'version https://git-lfs.github.com/spec/v1\n'


def _content_sha256(path: Path) -> str:
    """SHA-256 of committed bytes, transparently reading LFS pointer oids on CI without downloads."""
    data = path.read_bytes()
    if data.startswith(LFS_POINTER):
        for line in data.decode('ascii').splitlines():
            if line.startswith('oid sha256:'):
                return line[len('oid sha256:'):]
        raise ValueError(f'{path.name} is an LFS pointer without a sha256 oid')
    return hashlib.sha256(data).hexdigest()


def _validate_form(source: Path, stem: str):
    lod0_path = source / f'{stem}.provenance.json'
    lod0 = json.loads(lod0_path.read_bytes())
    if (lod0.get('schema') != 'mattekar.art-asset.v1'
            or lod0.get('spdx_license') != 'MIT'
            or lod0.get('provenance') != 'ProjectAuthored'
            or lod0.get('integration', {}).get('generated_collision') != 'None'
            or {int(v, 16) for v in lod0.get('native_identities', [])} != IDENTITIES):
        raise ValueError(f'Invalid palm provenance identity/license/routes: {stem}')
    screens = lod0.get('lod', {}).get('screen_sizes', [])
    if (len(screens) != 5
            or any(not math.isfinite(v) or not 0 < v <= 1 for v in screens)
            or any(a <= b for a, b in zip(screens, screens[1:]))):
        raise ValueError(f'Invalid palm LOD screen sizes: {stem}')
    previous = LOD_TRIANGLE_BUDGETS[0] + 1
    lods = []
    for lv in range(5):
        name = stem if lv == 0 else f'{stem}-lod{lv}'
        prov = json.loads((source / f'{name}.provenance.json').read_bytes())
        glb = source / f'{name}.glb'
        if not glb.is_file():
            raise ValueError(f'Missing palm GLB: {name}.glb')
        if _content_sha256(glb) != prov.get('export', {}).get('sha256'):
            raise ValueError(f'Palm GLB hash mismatch: {name}.glb')
        tris = int(prov.get('geometry', {}).get('triangles', 0))
        budget = LOD_TRIANGLE_BUDGETS[lv]
        if not 0 < tris < previous or tris > budget:
            raise ValueError(f'Invalid palm topology/budget: {name} tris={tris} budget={budget}')
        previous = tris
        lods.append({'name': name, 'triangles': tris, 'provenance': prov})
    return {
        'stem': stem,
        'native_identities': lod0['native_identities'],
        'screen_sizes': screens,
        'lods': lods,
        'provenance': lod0,
    }


def validate_source(source=SOURCE):
    source = Path(source)
    forms = {stem: _validate_form(source, stem) for stem, _, _ in FORMS}
    primary = forms['beach-palm']
    return {
        'native_identities': primary['native_identities'],
        'screen_sizes': primary['screen_sizes'],
        'lods': primary['lods'],
        'forms': forms,
    }


def _lineage_hash(stem: str, mesh_path: str, tag: str) -> bytes:
    return hashlib.sha256(f'{RECIPE}:{stem}:{mesh_path}:{tag}'.encode('ascii')).digest()


def build_specs(source=SOURCE):
    data = validate_source(source)

    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))

    records, bundles = [], []
    for stem, mesh_path, variant in FORMS:
        qualifiers = (
            (catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, variant),)
            if variant is not None else ()
        )
        source_hash = _lineage_hash(stem, mesh_path, 'source-v4')
        authoring_hash = _lineage_hash(stem, mesh_path, 'authoring-v4')
        for identity in data['native_identities']:
            model = int(identity, 16)
            kind = catalog.AssetKind.GFX_OBJ if model >> 24 == 1 else catalog.AssetKind.SETUP
            slug_suffix = '' if variant is None else f'-v{variant}'
            bundle_key = project(f'palm-for-{identity.lower()}{slug_suffix}')
            record = catalog.RecordSpec(
                payload_key=project(f'white-barked-palm-payload{slug_suffix}'),
                target_key=catalog.AssetKey(
                    catalog.Namespace.AC_PORTAL, kind,
                    catalog.AssetIdentity.did32(model), qualifiers=qualifiers),
                family=catalog.PresentationFamily.WORLD_ART,
                rendition=catalog.Rendition.REMASTERED,
                expected_class='/Script/Engine.StaticMesh',
                paths=(mesh_path,),
                bundle_key=bundle_key,
                source_hash=source_hash,
                authoring_hash=authoring_hash,
                recipe_id=RECIPE,
                recipe_revision=4,
                provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
                license_id='MIT',
                relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
                provides_contract='WorldArtSetupMeshV1',
                provides_contract_revision=1,
            )
            records.append(record)
            bundles.append(catalog.BundleSpec(
                key=record.bundle_key,
                rendition=record.rendition,
                family_mask=1 << int(record.family),
                members=(catalog.BundleMemberSpec(record.core_id()),),
                recipe_id=RECIPE,
                recipe_revision=4,
            ))
    return tuple(records), tuple(bundles)
