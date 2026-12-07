"""Validated public sandstone payload and thirteen permanent World Art routes."""
import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/DesertSandstone'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/DesertSandstone'
RECIPE = 'mattekar-desert-sandstone-family-v1'
IDENTITIES = {0x020003E2,0x020005CA,0x020005CC,0x020005CE,0x020005CF,0x0200068B,
              0x020006C8,0x020006C9,0x020006CB,0x020006D0,0x020006D1,0x01000F9F,0x01000FA0}


def validate_cluster_grounding(geometry):
    """Check each disconnected rock; aggregate bounds can conceal floating lobes."""
    points,indices = geometry['vertices'],geometry['triangles']
    parents = list(range(len(points)))
    def find(index):
        while parents[index]!=index:
            parents[index] = parents[parents[index]]
            index = parents[index]
        return index
    for a,b,c in zip(indices[::3],indices[1::3],indices[2::3]):
        parents[find(b)] = find(a)
        parents[find(c)] = find(a)
    groups = {}
    for index in set(indices):
        groups.setdefault(find(index),[]).append(points[index][2])
    if len(groups)!=3:
        raise ValueError('Sandstone cluster must retain three separate rocks')
    ranges = sorted((min(values),max(values)) for values in groups.values())
    if any(low>=0 or high<=0 for low,high in ranges):
        raise ValueError('Floating sandstone cluster rock: '+str(ranges))
    return ranges


def validate_source(source=SOURCE):
    payload = json.loads((source/'payload.json').read_bytes())
    if (payload['schema']!='mattekar.desert-sandstone.v1' or payload['provenance']!='ProjectAuthored'
            or payload['spdx_license']!='MIT' or payload['generated_collision']!='None'
            or payload['coordinate_system']!='UE-local-centimetres-clockwise'
            or {int(value,16) for value in payload['routes']}!=IDENTITIES
            or len(payload['assets'])!=11
            or set(payload['routes'].values())!=set(payload['assets'])):
        raise ValueError('Invalid sandstone payload identity/license/routes')
    expected = {spec['file'] for spec in payload['assets'].values()} | {
        'sandstone.hlsl','sandstone-base.png','sandstone-surface.png'}
    if set(payload['files'])!=expected:
        raise ValueError('Incomplete sandstone payload')
    for name,digest in payload['files'].items():
        path = (source/name).resolve()
        if not path.is_relative_to(source.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Sandstone payload hash mismatch: '+name)
    for asset,spec in payload['assets'].items():
        counts = spec['triangles']
        if (not spec['file']==asset+'.mesh.json' or len(counts)!=4
                or not all(0<count<=30000 for count in counts)
                or any(a<b for a,b in zip(counts,counts[1:]))
                or len(spec['screen_sizes'])!=4
                or not all(a>b>0 for a,b in zip(spec['screen_sizes'],spec['screen_sizes'][1:]))):
            raise ValueError('Invalid sandstone LOD specification: '+asset)
    if payload['variation']!=dict(algorithm='blake2s-32-low16',instance_data_index=2,primitive_data_index=7):
        raise ValueError('Invalid sandstone placement variation binding')
    return payload


def mesh_path(asset):
    return f'{ASSET_ROOT}/{asset}/StaticMeshes/{asset}.{asset}'


def build_specs():
    payload = validate_source()
    records,bundles = [],[]
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    for identity,asset in payload['routes'].items():
        model = int(identity,16)
        kind = catalog.AssetKind.GFX_OBJ if model>>24==1 else catalog.AssetKind.SETUP
        path = mesh_path(asset)
        contract = 'WorldArtSetupMeshV1'
        def lineage(role):
            return hashlib.sha256('\0'.join((RECIPE,contract,path,identity,role)).encode('ascii')).digest()
        record = catalog.RecordSpec(payload_key=project(asset+'-payload'),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(model)),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(path,),bundle_key=project('sandstone-for-'+identity.lower()),
            source_hash=lineage('source-v1'),authoring_hash=lineage('authoring-v1'),
            recipe_id=RECIPE,recipe_revision=1,provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
            license_id='MIT',relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract=contract,provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
