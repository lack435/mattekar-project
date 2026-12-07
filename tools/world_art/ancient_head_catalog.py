"""Accepted Sanctuary upright and tilted heads: native routes and four source LODs."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/WorldArt/AncientHeads'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AncientHeads'
MESH_PATH = ASSET_ROOT + '/SM_UprightHead.SM_UprightHead'
MATERIAL_PATH = ASSET_ROOT + '/M_Stone'
STONE_TEXTURE = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone'
IDENTITY = 0x020003B1
TILTED_IDENTITY = 0x020003B2
TILTED_MESH_PATH = ASSET_ROOT + '/SM_TiltedHead.SM_TiltedHead'
TILTED_MATERIAL_PATH = ASSET_ROOT + '/M_TiltedStone'


def variants():
    return {
        IDENTITY: dict(source=SOURCE, geometry='upright.mesh.json', label='upright',
                       mesh=MESH_PATH, material=MATERIAL_PATH),
        TILTED_IDENTITY: dict(source=SOURCE / 'Tilted', geometry='tilted.mesh.json', label='tilted',
                              mesh=TILTED_MESH_PATH, material=TILTED_MATERIAL_PATH),
    }


def validate_source(source=SOURCE, identity=IDENTITY):
    source = Path(source)
    spec = variants()[identity]
    native_identity = f'{identity:08X}'
    metadata = json.loads((source / 'payload.json').read_bytes())
    if (metadata.get('schema') != 'mattekar.sanctuary-ancient-head-payload.v1'
            or metadata.get('native_identity') != native_identity
            or metadata.get('spdx_license') != 'MIT' or metadata.get('provenance') != 'ProjectAuthored'
            or metadata.get('coordinate_system') != 'UE-local-centimetres-clockwise'
            or metadata.get('generated_collision') != 'None'
            or metadata.get('material_texture') != STONE_TEXTURE
            or set(metadata.get('files', {})) != {spec['geometry'], 'stone.hlsl'}):
        raise ValueError('Invalid ancient head payload identity/license/files')
    for name, digest in metadata['files'].items():
        if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Ancient head payload hash mismatch: ' + name)
    data = json.loads((source / spec['geometry']).read_bytes())
    if (data.get('schema') != 'mattekar.sanctuary-ancient-head.v1'
            or data.get('native_identity') != native_identity
            or data.get('provenance') != 'ProjectAuthored' or data.get('spdx_license') != 'MIT'
            or len(data.get('lods', [])) != 4):
        raise ValueError('Invalid ancient head geometry identity/license/LODs')
    screens = data.get('screen_sizes', [])
    if (len(screens) != 4 or screens[0] != 1
            or any(not math.isfinite(v) or not 0 < v <= 1 for v in screens)
            or any(a <= b for a, b in zip(screens, screens[1:]))):
        raise ValueError('Invalid ancient head screen sizes')
    previous = 100001
    for geometry in data['lods']:
        points, indices = geometry['vertices'], geometry['triangles']
        if (not points or not indices or len(indices) % 3 or len(points) > 100000
                or not 0 < len(indices) // 3 < previous
                or any(type(i) is not int or not 0 <= i < len(points) for i in indices)):
            raise ValueError('Invalid ancient head topology/budget')
        previous = len(indices) // 3
        for name, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
            if len(geometry[name]) != len(points) or any(
                    len(row) != width or any(not math.isfinite(v) for v in row)
                    for row in geometry[name]):
                raise ValueError('Invalid ancient head vertex channel: ' + name)
        if any(not 0 <= v <= 1 for color in geometry['colors'] for v in color):
            raise ValueError('Invalid ancient head cavity mask')
    if previous > 5000:
        raise ValueError('Ancient head distant LOD exceeds budget')
    return data


def build_specs():
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    records, bundles = [], []
    for identity, spec in variants().items():
        validate_source(spec['source'], identity)
        # Preserve identity across LF/CRLF text checkouts and local exports.
        digest = hashlib.sha256((spec['source'] / 'payload.json').read_text(encoding='ascii').encode('ascii')).digest()
        record = catalog.RecordSpec(
            payload_key=project(f"sanctuary-{spec['label']}-ancient-head-payload"),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(identity)),
            family=catalog.PresentationFamily.WORLD_ART, rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh', paths=(spec['mesh'],),
            bundle_key=project(f'sanctuary-ancient-head-for-{identity:08x}'), source_hash=digest,
            authoring_hash=digest, recipe_id='mattekar-sanctuary-ancient-head-v1', recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1', provides_contract_revision=1)
        bundle = catalog.BundleSpec(key=record.bundle_key, rendition=record.rendition,
                               family_mask=1 << int(record.family),
                               members=(catalog.BundleMemberSpec(record.core_id()),),
                               recipe_id=record.recipe_id, recipe_revision=1)
        records.append(record)
        bundles.append(bundle)
    return tuple(records), tuple(bundles)
