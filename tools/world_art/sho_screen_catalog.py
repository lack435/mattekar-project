"""The accepted painted screen, routed by its exact native GfxObj identity."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Sho/FoldingScreen'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/Sho/FoldingScreen'
MESH_PATH = ASSET_ROOT+'/SM_FoldingScreen.SM_FoldingScreen'
MATERIAL_PATH = ASSET_ROOT+'/M_FoldingScreen'
TEXTURE_PATH = ASSET_ROOT+'/T_Painting'
IDENTITY = 0x01000A69


def validate_source(source=SOURCE):
    source = Path(source)
    payload = json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema') != 'mattekar.sho-screen.v1'
            or payload.get('native_identity') != '01000A69'
            or payload.get('spdx_license') != 'MIT' or payload.get('provenance') != 'ProjectAuthored'
            or payload.get('generated_collision') != 'None'
            or payload.get('coordinate_system') != 'UE-local-centimetres-clockwise'
            or set(payload.get('files', {})) != {'screen.mesh.json', 'screen.hlsl', 'painting.png'}):
        raise ValueError('Invalid screen identity/license/files')
    for name, digest in payload['files'].items():
        if hashlib.sha256((source/name).read_bytes()).hexdigest() != digest:
            raise ValueError('Screen payload hash mismatch: '+name)
    data = json.loads((source/'screen.mesh.json').read_bytes())
    screens = data.get('screen_sizes', [])
    levels = data.get('lods', [])
    if (data.get('source_id') != '01000A69' or len(levels) != 3
            or screens != payload.get('screen_sizes') or len(screens) != 3 or screens[0] != 1
            or not all(math.isfinite(v) and 0 < v <= 1 for v in screens)
            or any(a <= b for a, b in zip(screens, screens[1:]))):
        raise ValueError('Invalid screen geometry identity/LODs')
    previous = 5001
    for level, expected in zip(levels, payload.get('triangles', []), strict=True):
        vertices, indices = level['vertices'], level['triangles']
        if (not vertices or not indices or len(vertices) > 10000 or len(indices) != expected*3
                or not 0 < expected < previous
                or any(type(i) != int or not 0 <= i < len(vertices) for i in indices)):
            raise ValueError('Invalid screen topology/budget')
        previous = expected
        for name, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
            if len(level[name]) != len(vertices) or any(len(row) != width or
                    any(not math.isfinite(v) for v in row) for row in level[name]):
                raise ValueError('Invalid screen vertex channel: '+name)
        if any(abs(x) > 152.5 or not -5 <= y <= 30 or not 0 <= z <= 200.01 for x,y,z in vertices):
            raise ValueError('Screen escaped its native envelope')
        if any(row not in ([0,0,0,1], [1,0,0,1], [0,1,0,1]) for row in level['colors']):
            raise ValueError('Invalid screen material channels')
    return payload, data


def build_specs():
    payload, _ = validate_source(SOURCE)
    # JSON formatting and checkout line endings do not change the asset identity.
    digest = hashlib.sha256(json.dumps(payload,sort_keys=True,separators=(',',':')).encode('ascii')).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    record = catalog.RecordSpec(payload_key=project('sho-folding-screen-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.GFX_OBJ,
                                   catalog.AssetIdentity.did32(IDENTITY)),
        family=catalog.PresentationFamily.WORLD_ART, rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh', paths=(MESH_PATH,),
        bundle_key=project('sho-folding-screen-for-01000a69'), source_hash=digest, authoring_hash=digest,
        recipe_id='mattekar-sho-folding-screen-v1', recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1', provides_contract_revision=1)
    bundle = catalog.BundleSpec(key=record.bundle_key, rendition=record.rendition,
        family_mask=1 << int(record.family), members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=record.recipe_id, recipe_revision=record.recipe_revision)
    return (record,), (bundle,)
