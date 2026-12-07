"""Accepted six-bladed brown palm: one complete native Setup route."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/Rendition/WorldArt/CornerBroadleafPalm'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/BeachPalm/CornerBroadleafPalm'
MESH_PATH = ASSET_ROOT + '/SM_CornerBroadleafPalm.SM_CornerBroadleafPalm'
MATERIAL_PATH = ASSET_ROOT + '/M_CornerBroadleafPalm'
IDENTITY = 0x02000219


def validate_source(source=SOURCE):
    source = Path(source)
    metadata = json.loads((source / 'payload.json').read_bytes())
    if (metadata.get('schema') != 'mattekar.corner-palm-payload.v1'
            or metadata.get('spdx_license') != 'MIT' or metadata.get('provenance') != 'ProjectAuthored'
            or metadata.get('native_identity') != '02000219' or metadata.get('generated_collision') != 'None'
            or metadata.get('coordinate_system') != 'UE-local-centimetres-clockwise'
            or set(metadata.get('files', {})) != {'palm.mesh.json', 'palm.hlsl'}):
        raise ValueError('Invalid corner palm payload identity/license/files')
    for name, digest in metadata['files'].items():
        if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Corner palm payload hash mismatch: ' + name)
    data = json.loads((source / 'palm.mesh.json').read_bytes())
    if (data.get('schema') != 'mattekar.corner-broadleaf-palm.v1'
            or data.get('native_identity') != '02000219' or data.get('spdx_license') != 'MIT'
            or data.get('provenance') != 'ProjectAuthored' or len(data.get('lods', [])) != 4):
        raise ValueError('Invalid corner palm geometry identity/license/LODs')
    screens = data.get('screen_sizes', [])
    if (len(screens) != 4 or any(not math.isfinite(v) or not 0 < v <= 1 for v in screens)
            or any(a <= b for a, b in zip(screens, screens[1:]))):
        raise ValueError('Invalid corner palm screen sizes')
    previous = 10001
    for geometry in data['lods']:
        points, indices = geometry['vertices'], geometry['triangles']
        if (not points or not indices or len(indices) % 3 or not 0 < len(indices) // 3 < previous
                or len(points) > 10000 or any(type(i) != int or not 0 <= i < len(points) for i in indices)):
            raise ValueError('Invalid corner palm topology/budget')
        previous = len(indices) // 3
        for name, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
            if len(geometry[name]) != len(points) or any(
                    len(row) != width or any(not math.isfinite(v) for v in row) for row in geometry[name]):
                raise ValueError('Invalid corner palm vertex channel')
        for point, colour, uv in zip(points, geometry['colors'], geometry['uvs']):
            if any(not 0 <= value <= 1 for value in colour):
                raise ValueError('Invalid corner palm colour/flexibility')
            if uv[0] < 2 and (colour[3] != 0 or math.hypot(*point[:2]) >= 50 or point[2] > 350):
                raise ValueError('Corner palm wood escaped native collision')
        if min(p[2] for p in points) >= -10:
            raise ValueError('Corner palm roots must be buried')
    if previous >= 800:
        raise ValueError('Corner palm distant budget')
    return data


def build_specs():
    validate_source()
    digest = hashlib.sha256((SOURCE / 'payload.json').read_bytes()).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    record = catalog.RecordSpec(
        payload_key=project('corner-broadleaf-palm-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                    catalog.AssetIdentity.did32(IDENTITY)),
        family=catalog.PresentationFamily.WORLD_ART, rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.StaticMesh', paths=(MESH_PATH,),
        bundle_key=project('corner-broadleaf-palm-for-02000219'), source_hash=digest, authoring_hash=digest,
        recipe_id='mattekar-corner-broadleaf-palm-v1', recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1', provides_contract_revision=1)
    bundle = catalog.BundleSpec(key=record.bundle_key, rendition=record.rendition,
                                family_mask=1 << int(record.family),
                                members=(catalog.BundleMemberSpec(record.core_id()),),
                                recipe_id=record.recipe_id, recipe_revision=1)
    return (record,), (bundle,)
