"""Validated authored menhir payload and four permanent native family routes."""
import hashlib
import json
import math
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/AncientMenhirs'
ASSET_ROOT = '/Game/Mattekar/Rendition/WorldArt/AncientMenhirs'
RECIPE = 'mattekar-ancient-menhirs-v4'
ROUTES = {'02000374':'SM_Tall','02000375':'SM_Sloped',
          '0200071C':'SM_SlopedHalf','0200071E':'SM_TallSmall'}
FORMS = {'SM_Tall':('tall',1),'SM_Sloped':('sloped',1),
         'SM_SlopedHalf':('sloped',.5),'SM_TallSmall':('tall',.35)}


def validate_source(source=SOURCE):
    source = Path(source).resolve()
    payload = json.loads((source/'payload.json').read_bytes())
    if (payload.get('schema')!='mattekar.ancient-menhirs.v1'
            or payload.get('provenance')!='ProjectAuthored' or payload.get('spdx_license')!='MIT'
            or payload.get('generated_collision')!='None'
            or payload.get('coordinate_system')!='UE-local-centimetres-clockwise'
            or payload.get('routes')!=ROUTES or set(payload.get('assets',{}))!=set(FORMS)):
        raise ValueError('Invalid menhir identity/license/routes')
    expected = {asset+'.mesh.json' for asset in FORMS}|{'stone.hlsl'}
    if set(payload.get('files',{}))!=expected:
        raise ValueError('Incomplete menhir payload')
    for name,digest in payload['files'].items():
        path = (source/name).resolve()
        if not path.is_relative_to(source) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Menhir payload hash mismatch: '+name)
    meshes = {}
    for asset,spec in payload['assets'].items():
        screens = spec['screen_sizes']
        if (spec['file']!=asset+'.mesh.json' or (spec['shape'],spec['scale'])!=FORMS[asset]
                or len(screens)!=4 or any(not math.isfinite(v) or not 0<v<=1 for v in screens)
                or any(a<=b for a,b in zip(screens,screens[1:]))):
            raise ValueError('Invalid menhir form/LOD specification: '+asset)
        levels = json.loads((source/spec['file']).read_bytes())['lods']
        meshes[asset] = levels
        if len(levels)!=4 or len(spec['triangles'])!=4:
            raise ValueError('Expected four menhir LODs')
        previous = 20001
        for level,geometry in enumerate(levels):
            points,indices = geometry['vertices'],geometry['triangles']
            count = len(indices)//3
            if (not points or len(points)>12000 or len(indices)%3 or not 0<count<previous
                    or count!=spec['triangles'][level]
                    or any(type(i)!=int or not 0<=i<len(points) for i in indices)):
                raise ValueError('Invalid menhir topology/budget')
            previous = count
            for channel,width in (('vertices',3),('colors',4),('uvs',2)):
                if (len(geometry[channel])!=len(points) or any(len(p)!=width or
                        any(not math.isfinite(v) for v in p) for p in geometry[channel])):
                    raise ValueError('Invalid menhir vertex channel '+channel)
            if not min(p[2] for p in points)<0<max(p[2] for p in points):
                raise ValueError('Menhir must cross its native ground plane')
        if previous>700:
            raise ValueError('Menhir distant LOD exceeds budget')
    for alias,parent,scale in (('SM_SlopedHalf','SM_Sloped',.5),('SM_TallSmall','SM_Tall',.35)):
        for smaller,full in zip(meshes[alias],meshes[parent]):
            if (smaller['triangles']!=full['triangles'] or len(smaller['vertices'])!=len(full['vertices'])
                    or any(abs(a-b*scale)>0.00002 for small,large in
                           zip(smaller['vertices'],full['vertices']) for a,b in zip(small,large))):
                raise ValueError('Menhir alias does not match its native scale: '+alias)
    return payload


def mesh_path(asset):
    return f'{ASSET_ROOT}/{asset}.{asset}'


def build_specs():
    payload = validate_source()
    digest = hashlib.sha256((SOURCE/'payload.json').read_bytes()).digest()
    def project(slug):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR,catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(slug))
    records,bundles = [],[]
    for identity,asset in payload['routes'].items():
        record = catalog.RecordSpec(payload_key=project('ancient-menhir-'+asset.lower().replace('_','-')),
            target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL,catalog.AssetKind.SETUP,
                                       catalog.AssetIdentity.did32(int(identity,16))),
            family=catalog.PresentationFamily.WORLD_ART,rendition=catalog.Rendition.REMASTERED,
            expected_class='/Script/Engine.StaticMesh',paths=(mesh_path(asset),),
            bundle_key=project('ancient-menhir-for-'+identity.lower()),
            source_hash=digest,authoring_hash=digest,recipe_id=RECIPE,recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,license_id='MIT',
            relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
            provides_contract='WorldArtSetupMeshV1',provides_contract_revision=1)
        records.append(record)
        bundles.append(catalog.BundleSpec(key=record.bundle_key,rendition=record.rendition,
            family_mask=1<<int(record.family),members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id=RECIPE,recipe_revision=1))
    return tuple(records),tuple(bundles)
